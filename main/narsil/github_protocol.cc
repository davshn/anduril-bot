#include "narsil/github_protocol.h"

#include <cJSON.h>

#include <algorithm>
#include <cctype>
#include <memory>

namespace github {

namespace {

constexpr size_t kMaxErrorChars = 160;
constexpr size_t kMaxVoicePrs = 5;
constexpr size_t kMaxVoiceTitleChars = 60;

struct JsonDeleter {
    void operator()(cJSON* json) const { cJSON_Delete(json); }
};
using Json = std::unique_ptr<cJSON, JsonDeleter>;

constexpr const char* kPullRequestFields =
    "id number title isDraft headRefOid author{login} repository{nameWithOwner} mergeable "
    "reviewDecision "
    "commits(last:1){nodes{commit{statusCheckRollup{state}}}}";

std::string Request(const std::string& query, cJSON* variables) {
    Json root(cJSON_CreateObject());
    cJSON_AddStringToObject(root.get(), "query", query.c_str());
    if (variables != nullptr) {
        cJSON_AddItemToObject(root.get(), "variables", variables);
    }
    char* text = cJSON_PrintUnformatted(root.get());
    std::string out = text ? text : "";
    cJSON_free(text);
    return out;
}

// Cuts `text` to at most `max` bytes without splitting a UTF-8 character.
std::string Truncate(std::string_view text, size_t max) {
    if (text.size() <= max) {
        return std::string(text);
    }
    size_t cut = max;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
        cut--;
    }
    return std::string(text.substr(0, cut)) + "...";
}

std::string OneLine(std::string_view text) {
    std::string out;
    for (char c : text) {
        if (c == '\r') {
            continue;
        }
        if (c == '\n' || c == '\t') {
            if (!out.empty() && out.back() != ' ') {
                out.push_back(' ');
            }
            continue;
        }
        out.push_back(c);
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

const cJSON* Path(const cJSON* node, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        if (!cJSON_IsObject(node)) {
            return nullptr;
        }
        node = cJSON_GetObjectItemCaseSensitive(node, key);
    }
    return node;
}

std::string String(const cJSON* node, std::initializer_list<const char*> keys) {
    const cJSON* item = Path(node, keys);
    return cJSON_IsString(item) && item->valuestring ? item->valuestring : "";
}

Ci CiFromRollup(std::string_view state) {
    if (state == "SUCCESS")
        return Ci::kSuccess;
    if (state == "FAILURE" || state == "ERROR")
        return Ci::kFailure;
    if (state == "PENDING" || state == "EXPECTED")
        return Ci::kPending;
    return Ci::kNone;
}

// A workflow run as the REST API spells it: status and conclusion in lower case.
Ci CiFromRun(std::string_view status, std::string_view conclusion) {
    if (status != "completed")
        return Ci::kPending;
    if (conclusion == "success" || conclusion == "neutral" || conclusion == "skipped") {
        return Ci::kSuccess;
    }
    return Ci::kFailure;
}

const cJSON* LastCommit(const cJSON* pr) {
    const cJSON* nodes = Path(pr, {"commits", "nodes"});
    return cJSON_IsArray(nodes) ? cJSON_GetArrayItem(nodes, cJSON_GetArraySize(nodes) - 1)
                                : nullptr;
}

PullRequest ParsePullRequest(const cJSON* node) {
    PullRequest pr;
    pr.id = String(node, {"id"});
    const cJSON* number = Path(node, {"number"});
    pr.number = cJSON_IsNumber(number) ? number->valueint : 0;
    pr.title = OneLine(String(node, {"title"}));
    pr.author = String(node, {"author", "login"});
    pr.draft = cJSON_IsTrue(Path(node, {"isDraft"}));
    pr.repo = String(node, {"repository", "nameWithOwner"});
    pr.mergeable = String(node, {"mergeable"});
    pr.head_oid = String(node, {"headRefOid"});
    pr.review_decision = String(node, {"reviewDecision"});
    pr.ci = CiFromRollup(String(LastCommit(node), {"commit", "statusCheckRollup", "state"}));
    return pr;
}

// A refused field leaves the CI unknown rather than "no CI".
void MarkUnknownCi(PullRequest& pr, bool partial) {
    if (partial && pr.ci == Ci::kNone) {
        pr.ci = Ci::kUnknown;
    }
}

std::string HttpError(int status) {
    if (status == 401) {
        return "GitHub no aceptó el token: revisa que sea válido.";
    }
    if (status == 403 || status == 429) {
        return "GitHub rechazó la petición: faltan permisos o se pasó el límite de uso.";
    }
    return "GitHub respondió con el error " + std::to_string(status) + ".";
}

// The `data` object of a GraphQL reply, or a Spanish error. With `partial`, a reply that
// carries data and errors is accepted and *partial is set; otherwise errors fail it.
std::expected<Json, std::string> Data(int status, std::string_view body, bool* partial = nullptr) {
    if (status == 401) {
        return std::unexpected(std::string("GitHub no aceptó el token: revisa que sea válido."));
    }
    if (status == 403 || status == 429) {
        return std::unexpected(
            std::string("GitHub rechazó la petición: faltan permisos o se pasó el límite de uso."));
    }
    if (status != 200) {
        return std::unexpected("GitHub respondió con el error " + std::to_string(status) + ".");
    }
    Json root(cJSON_ParseWithLength(body.data(), body.size()));
    if (!root) {
        return std::unexpected(std::string("No entendí la respuesta de GitHub."));
    }
    const cJSON* errors = cJSON_GetObjectItemCaseSensitive(root.get(), "errors");
    bool has_errors = cJSON_IsArray(errors) && cJSON_GetArraySize(errors) > 0;
    bool has_data = cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(root.get(), "data"));
    if (has_errors && (partial == nullptr || !has_data)) {
        std::string message = String(cJSON_GetArrayItem(errors, 0), {"message"});
        return std::unexpected("GitHub dijo: " + Truncate(OneLine(message), kMaxErrorChars));
    }
    if (!has_data) {
        return std::unexpected(std::string("No entendí la respuesta de GitHub."));
    }
    if (partial != nullptr) {
        *partial = has_errors;
    }
    return root;
}

const char* CiWords(Ci ci) {
    switch (ci) {
        case Ci::kSuccess:
            return "CI en verde";
        case Ci::kFailure:
            return "CI en rojo";
        case Ci::kPending:
            return "CI corriendo";
        case Ci::kUnknown:
            return "CI sin datos";
        default:
            return "sin CI";
    }
}

std::string ShortRepo(std::string_view repo) {
    size_t slash = repo.find('/');
    return std::string(slash == std::string_view::npos ? repo : repo.substr(slash + 1));
}

bool SameLogin(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

}  // namespace

std::string ViewerRequest() { return Request("query{viewer{login}}", nullptr); }

std::string ListRequest(std::string_view login) {
    cJSON* variables = cJSON_CreateObject();
    std::string search =
        "is:pr is:open archived:false sort:updated-desc user:" + std::string(login);
    cJSON_AddStringToObject(variables, "q", search.c_str());
    cJSON_AddNumberToObject(variables, "n", static_cast<double>(kMaxPullRequests));
    return Request(std::string("query($q:String!,$n:Int!){search(query:$q,type:ISSUE,first:$n){"
                               "nodes{...on PullRequest{") +
                       kPullRequestFields + "}}}}",
                   variables);
}

std::string DetailRequest(std::string_view repo, int number) {
    size_t slash = repo.find('/');
    std::string owner(repo.substr(0, slash == std::string_view::npos ? 0 : slash));
    std::string name(slash == std::string_view::npos ? repo : repo.substr(slash + 1));
    cJSON* variables = cJSON_CreateObject();
    cJSON_AddStringToObject(variables, "owner", owner.c_str());
    cJSON_AddStringToObject(variables, "name", name.c_str());
    cJSON_AddNumberToObject(variables, "number", number);
    return Request(
        std::string("query($owner:String!,$name:String!,$number:Int!){repository(owner:$owner,"
                    "name:$name){pullRequest(number:$number){") +
            kPullRequestFields +
            " mergeStateStatus commits(last:1){nodes{commit{status{contexts{context state}}}}} "
            "comments(last:5){nodes{author{login} body}} reviews(last:5){nodes{author{login} state "
            "body}}}}}",
        variables);
}

std::string MergeRequest(std::string_view pull_request_id, std::string_view head_oid) {
    cJSON* variables = cJSON_CreateObject();
    cJSON_AddStringToObject(variables, "id", std::string(pull_request_id).c_str());
    cJSON_AddStringToObject(variables, "head", std::string(head_oid).c_str());
    return Request(
        "mutation($id:ID!,$head:GitObjectID!){mergePullRequest(input:{pullRequestId:$id,"
        "expectedHeadOid:$head,mergeMethod:MERGE}){pullRequest{merged}}}",
        variables);
}

std::string ReviewRequest(std::string_view pull_request_id, ReviewEvent event) {
    cJSON* variables = cJSON_CreateObject();
    cJSON_AddStringToObject(variables, "id", std::string(pull_request_id).c_str());
    cJSON_AddStringToObject(variables, "event",
                            event == ReviewEvent::kApprove ? "APPROVE" : "REQUEST_CHANGES");
    cJSON_AddStringToObject(variables, "body",
                            event == ReviewEvent::kApprove
                                ? "Aprobado desde la pantalla de Andúril."
                                : "Cambios pedidos desde la pantalla de Andúril.");
    return Request(
        "mutation($id:ID!,$event:PullRequestReviewEvent!,$body:String!){addPullRequestReview("
        "input:{pullRequestId:$id,event:$event,body:$body}){pullRequestReview{state}}}",
        variables);
}

std::string ActionsRunsUrl(std::string_view repo, std::string_view head_sha) {
    return "https://api.github.com/repos/" + std::string(repo) +
           "/actions/runs?per_page=10&head_sha=" + std::string(head_sha);
}

std::expected<std::vector<Check>, std::string> ParseActionsRuns(int status, std::string_view body) {
    if (status != 200) {
        return std::unexpected(HttpError(status));
    }
    Json root(cJSON_ParseWithLength(body.data(), body.size()));
    const cJSON* runs =
        root ? cJSON_GetObjectItemCaseSensitive(root.get(), "workflow_runs") : nullptr;
    if (!cJSON_IsArray(runs)) {
        return std::unexpected(std::string("No entendí la respuesta de GitHub."));
    }
    // Newest first: keep the latest run of each workflow, as a re-run replaces a failure.
    std::vector<Check> checks;
    const cJSON* run = nullptr;
    cJSON_ArrayForEach (run, runs) {
        std::string name = String(run, {"name"});
        bool seen = false;
        for (const Check& check : checks) {
            seen = seen || check.name == name;
        }
        if (seen || checks.size() == kMaxChecks) {
            continue;
        }
        checks.push_back({name, CiFromRun(String(run, {"status"}), String(run, {"conclusion"}))});
    }
    return checks;
}

Ci Summarize(const std::vector<Check>& checks) {
    if (checks.empty()) {
        return Ci::kNone;
    }
    bool pending = false;
    for (const Check& check : checks) {
        if (check.state == Ci::kFailure) {
            return Ci::kFailure;
        }
        pending = pending || check.state == Ci::kPending || check.state == Ci::kUnknown;
    }
    return pending ? Ci::kPending : Ci::kSuccess;
}

std::expected<std::string, std::string> ParseViewer(int status, std::string_view body) {
    auto root = Data(status, body);
    if (!root) {
        return std::unexpected(root.error());
    }
    std::string login = String(root->get(), {"data", "viewer", "login"});
    if (login.empty()) {
        return std::unexpected(std::string("No entendí la respuesta de GitHub."));
    }
    return login;
}

std::expected<std::vector<PullRequest>, std::string> ParseList(int status, std::string_view body) {
    bool partial = false;
    auto root = Data(status, body, &partial);
    if (!root) {
        return std::unexpected(root.error());
    }
    const cJSON* nodes = Path(root->get(), {"data", "search", "nodes"});
    if (!cJSON_IsArray(nodes)) {
        return std::unexpected(std::string("No entendí la respuesta de GitHub."));
    }
    std::vector<PullRequest> prs;
    const cJSON* node = nullptr;
    cJSON_ArrayForEach (node, nodes) {
        if (prs.size() == kMaxPullRequests) {
            break;
        }
        PullRequest pr = ParsePullRequest(node);
        MarkUnknownCi(pr, partial);
        if (!pr.id.empty() && pr.number > 0) {
            prs.push_back(std::move(pr));
        }
    }
    return prs;
}

std::expected<Detail, std::string> ParseDetail(int status, std::string_view body) {
    bool partial = false;
    auto root = Data(status, body, &partial);
    if (!root) {
        return std::unexpected(root.error());
    }
    const cJSON* node = Path(root->get(), {"data", "repository", "pullRequest"});
    if (!cJSON_IsObject(node)) {
        return std::unexpected(std::string("GitHub no encontró ese PR."));
    }
    Detail detail;
    detail.pr = ParsePullRequest(node);
    MarkUnknownCi(detail.pr, partial);
    detail.merge_state = String(node, {"mergeStateStatus"});
    // Commit statuses only; workflow runs come from ParseActionsRuns.
    const cJSON* item = nullptr;
    cJSON_ArrayForEach (item, Path(LastCommit(node), {"commit", "status", "contexts"})) {
        if (detail.checks.size() == kMaxChecks) {
            break;
        }
        detail.checks.push_back({String(item, {"context"}), CiFromRollup(String(item, {"state"}))});
    }
    cJSON_ArrayForEach (item, Path(node, {"reviews", "nodes"})) {
        std::string state = String(item, {"state"});
        std::string verb = state == "APPROVED"            ? "aprobó"
                           : state == "CHANGES_REQUESTED" ? "pidió cambios"
                                                          : "revisó";
        std::string text = OneLine(String(item, {"body"}));
        detail.comments.push_back(
            {String(item, {"author", "login"}),
             Truncate(text.empty() ? verb : verb + ": " + text, kMaxCommentChars)});
    }
    cJSON_ArrayForEach (item, Path(node, {"comments", "nodes"})) {
        detail.comments.push_back({String(item, {"author", "login"}),
                                   Truncate(OneLine(String(item, {"body"})), kMaxCommentChars)});
    }
    if (detail.comments.size() > kMaxComments) {
        detail.comments.erase(detail.comments.begin(),
                              detail.comments.end() - static_cast<long>(kMaxComments));
    }
    return detail;
}

std::expected<void, std::string> ParseMutation(int status, std::string_view body) {
    auto root = Data(status, body);
    if (!root) {
        return std::unexpected(root.error());
    }
    // {"data":{"mergePullRequest":{...}}}: a null payload means nothing was done.
    const cJSON* payload = cJSON_GetObjectItemCaseSensitive(root->get(), "data")->child;
    if (!cJSON_IsObject(payload)) {
        return std::unexpected(std::string("GitHub no hizo el cambio."));
    }
    return {};
}

bool CanMerge(const PullRequest& pr) {
    return !pr.draft && pr.mergeable == "MERGEABLE" && !pr.head_oid.empty();
}

bool operator==(const PullRequest& a, const PullRequest& b) {
    return a.id == b.id && a.repo == b.repo && a.number == b.number && a.title == b.title &&
           a.author == b.author && a.draft == b.draft && a.ci == b.ci &&
           a.mergeable == b.mergeable && a.head_oid == b.head_oid &&
           a.review_decision == b.review_decision;
}

bool CanReview(const PullRequest& pr, std::string_view viewer_login) {
    return !pr.author.empty() && !SameLogin(pr.author, viewer_login);
}

std::string VoiceSummary(const std::vector<PullRequest>& prs) {
    if (prs.empty()) {
        return "No tienes PRs abiertos.";
    }
    std::string out = prs.size() == 1 ? "Tienes 1 PR abierto: "
                                      : "Tienes " + std::to_string(prs.size()) + " PRs abiertos: ";
    for (size_t i = 0; i < prs.size() && i < kMaxVoicePrs; i++) {
        const PullRequest& pr = prs[i];
        if (i > 0) {
            out += "; ";
        }
        out += "#" + std::to_string(pr.number) + " en " + ShortRepo(pr.repo) + ", \"" +
               Truncate(pr.title, kMaxVoiceTitleChars) + "\", " + CiWords(pr.ci);
        if (pr.draft) {
            out += ", borrador";
        }
    }
    if (prs.size() > kMaxVoicePrs) {
        out += "; y " + std::to_string(prs.size() - kMaxVoicePrs) + " más";
    }
    return out + ".";
}

bool ValidToken(std::string_view token) {
    if (token.size() < 20 || token.size() > 255) {
        return false;
    }
    return std::all_of(token.begin(), token.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
    });
}

}  // namespace github
