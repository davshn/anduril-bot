#include "narsil/github_client.h"

#include <driver/uart.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <utility>

#include "board.h"
#include "mcp_server.h"
#include "narsil/narsil_network.h"
#include "settings.h"
#include "web_search_format.h"

#define TAG "GitHub"

namespace github_tab {

namespace {

constexpr const char* kSettingsNamespace = "github";
constexpr const char* kTokenKey = "token";
constexpr int kHttpId = 5;
constexpr int kHttpTimeoutMs = 10000;
constexpr size_t kMaxReplyBytes = 128 * 1024;
constexpr TickType_t kVisiblePoll = pdMS_TO_TICKS(60 * 1000);
constexpr TickType_t kHiddenPoll = pdMS_TO_TICKS(5 * 60 * 1000);
constexpr TickType_t kMinRefreshGap = pdMS_TO_TICKS(15 * 1000);
constexpr size_t kMaxJobs = 8;
constexpr uart_port_t kConsoleUart = UART_NUM_0;
constexpr size_t kConsoleLine = 300;
constexpr TickType_t kNoticeLife = pdMS_TO_TICKS(60 * 1000);
constexpr uint32_t kClientStack = 12 * 1024;
constexpr size_t kMaxCiLookups = 10;
constexpr size_t kMaxCachedCi = 64;

enum class JobKind { kRefresh, kDetail, kMerge, kReview };

struct Job {
    JobKind kind = JobKind::kRefresh;
    std::string repo;
    int number = 0;
    github::ReviewEvent event = github::ReviewEvent::kApprove;
    // The detail request a detail reply belongs to, or the pull request the owner
    // confirmed for a merge or review.
    uint32_t request = 0;
    std::string pr_id;
    std::string head_oid;
};

std::mutex mutex;
std::string token;
Snapshot snapshot;
DetailSnapshot detail;
// Bumped each time a detail is opened or closed, so a late reply for another pull
// request never lands in the one on screen.
uint32_t detail_request = 0;
// Bumped when the token changes, so replies made with the old one are dropped.
uint32_t token_generation = 0;
TickType_t notice_tick = 0;
// Final CI states found through Actions runs, by head commit. Only the client task uses it.
std::map<std::string, github::Ci> ci_cache;
std::deque<Job> jobs;
bool screen_visible = false;
TickType_t last_refresh = 0;
TaskHandle_t task = nullptr;

void Touch(Snapshot& s) { s.version++; }
void Touch(DetailSnapshot& d) { d.version++; }

bool Enqueue(Job job) {
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (jobs.size() >= kMaxJobs) {
            return false;
        }
        jobs.push_back(std::move(job));
    }
    if (task != nullptr) {
        xTaskNotifyGive(task);
    }
    return true;
}

// A detail or action that will not run must not leave the view waiting forever.
void SettleDetail(const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex);
    if (detail.open && (detail.loading || detail.busy)) {
        detail.loading = false;
        detail.busy = false;
        detail.message = message;
        Touch(detail);
    }
}

void SetNotice(const std::string& notice) {
    snapshot.notice = notice;
    notice_tick = xTaskGetTickCount();
    Touch(snapshot);
}

std::deque<Job> TakeJobs() {
    std::lock_guard<std::mutex> lock(mutex);
    std::deque<Job> taken;
    taken.swap(jobs);
    return taken;
}

std::string CurrentToken() {
    std::lock_guard<std::mutex> lock(mutex);
    return token;
}

// One call to GitHub: the HTTP status and body, or a Spanish error. A body means a
// GraphQL POST; without one it is a REST GET of `url`.
std::expected<std::pair<int, std::string>, std::string> Call(const std::string& url,
                                                             const std::string& body) {
    std::string bearer = CurrentToken();
    if (bearer.empty()) {
        return std::unexpected(std::string("Falta el token de GitHub."));
    }
    auto network = Board::GetInstance().GetNetwork();
    auto http = network ? network->CreateHttp(kHttpId) : nullptr;
    if (!http) {
        return std::unexpected(std::string("Sin red."));
    }
    http->SetTimeout(kHttpTimeoutMs);
    http->SetHeader("Authorization", "Bearer " + bearer);
    http->SetHeader("User-Agent", "anduril-belly");
    http->SetHeader("Accept", "application/vnd.github+json");
    http->SetHeader("X-GitHub-Api-Version", "2022-11-28");
    if (!body.empty()) {
        http->SetHeader("Content-Type", "application/json");
        http->SetContent(std::string(body));
    }
    if (auto opened = http->Open(body.empty() ? "GET" : "POST", url); !opened) {
        return std::unexpected(std::string("No pude conectar con GitHub."));
    }
    auto status = http->GetStatusCode();
    if (!status) {
        http->Close();
        return std::unexpected(std::string("GitHub no respondió."));
    }
    auto reply = ReadBounded(*http, kMaxReplyBytes);
    http->Close();
    if (!reply) {
        return std::unexpected(std::string("La respuesta de GitHub fue demasiado grande."));
    }
    return std::make_pair(*status, std::move(*reply));
}

std::expected<std::pair<int, std::string>, std::string> Post(const std::string& body) {
    return Call(github::kGraphqlUrl, body);
}

// The workflow runs of a commit, as checks.
std::expected<std::vector<github::Check>, std::string> ActionsChecks(const std::string& repo,
                                                                     const std::string& head) {
    auto reply = Call(github::ActionsRunsUrl(repo, head), "");
    if (!reply) {
        return std::unexpected(reply.error());
    }
    return github::ParseActionsRuns(reply->first, reply->second);
}

// Fills in the CI that GraphQL would not give, from the Actions runs of each head commit.
void FillUnknownCi(std::vector<github::PullRequest>& prs) {
    size_t lookups = 0;
    for (github::PullRequest& pr : prs) {
        if (pr.ci != github::Ci::kUnknown || pr.head_oid.empty()) {
            continue;
        }
        if (auto cached = ci_cache.find(pr.head_oid); cached != ci_cache.end()) {
            pr.ci = cached->second;
            continue;
        }
        if (lookups++ == kMaxCiLookups) {
            break;
        }
        auto checks = ActionsChecks(pr.repo, pr.head_oid);
        if (!checks) {
            continue;
        }
        pr.ci = github::Summarize(*checks);
        if (pr.ci == github::Ci::kSuccess || pr.ci == github::Ci::kFailure) {
            if (ci_cache.size() >= kMaxCachedCi) {
                ci_cache.clear();
            }
            ci_cache[pr.head_oid] = pr.ci;
        }
    }
}

bool EnsureLogin(uint32_t generation) {
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!snapshot.login.empty()) {
            return true;
        }
    }
    auto reply = Post(github::ViewerRequest());
    auto login = reply ? github::ParseViewer(reply->first, reply->second)
                       : std::expected<std::string, std::string>(std::unexpected(reply.error()));
    std::lock_guard<std::mutex> lock(mutex);
    if (generation != token_generation) {
        return false;
    }
    if (!login) {
        snapshot.phase = Phase::kError;
        snapshot.message = login.error();
        Touch(snapshot);
        ESP_LOGW(TAG, "Login failed: %s", login.error().c_str());
        return false;
    }
    snapshot.login = *login;
    return true;
}

void RunRefresh() {
    uint32_t generation;
    {
        std::lock_guard<std::mutex> lock(mutex);
        last_refresh = xTaskGetTickCount();
        generation = token_generation;
    }
    if (!EnsureLogin(generation)) {
        return;
    }
    std::string login;
    {
        std::lock_guard<std::mutex> lock(mutex);
        login = snapshot.login;
        if (snapshot.phase != Phase::kReady) {
            snapshot.phase = Phase::kLoading;
            Touch(snapshot);
        }
    }
    auto reply = Post(github::ListRequest(login));
    auto prs = reply ? github::ParseList(reply->first, reply->second)
                     : std::expected<std::vector<github::PullRequest>, std::string>(
                           std::unexpected(reply.error()));
    if (prs) {
        FillUnknownCi(*prs);
    }
    std::lock_guard<std::mutex> lock(mutex);
    if (generation != token_generation) {
        return;
    }
    bool changed = false;
    if (!snapshot.notice.empty() && xTaskGetTickCount() - notice_tick > kNoticeLife) {
        snapshot.notice.clear();
        changed = true;
    }
    if (!prs) {
        changed = changed || snapshot.phase != Phase::kError || snapshot.message != prs.error();
        snapshot.phase = Phase::kError;
        snapshot.message = prs.error();
        ESP_LOGW(TAG, "Refresh failed: %s", prs.error().c_str());
    } else {
        changed = changed || snapshot.phase != Phase::kReady || snapshot.prs != *prs;
        snapshot.phase = Phase::kReady;
        snapshot.message.clear();
        snapshot.prs = std::move(*prs);
        ESP_LOGI(TAG, "%u open pull request(s)", static_cast<unsigned>(snapshot.prs.size()));
    }
    // Redraw only on a change, so the list keeps its scroll and any touch in progress.
    if (changed) {
        Touch(snapshot);
    }
}

void RunDetail(const Job& job) {
    auto reply = Post(github::DetailRequest(job.repo, job.number));
    auto parsed = reply
                      ? github::ParseDetail(reply->first, reply->second)
                      : std::expected<github::Detail, std::string>(std::unexpected(reply.error()));
    if (parsed && !parsed->pr.head_oid.empty()) {
        auto runs = ActionsChecks(parsed->pr.repo, parsed->pr.head_oid);
        if (runs) {
            for (github::Check& check : *runs) {
                if (parsed->checks.size() < github::kMaxChecks) {
                    parsed->checks.push_back(std::move(check));
                }
            }
        }
        github::Ci summary = github::Summarize(parsed->checks);
        if (parsed->pr.ci == github::Ci::kUnknown || summary != github::Ci::kNone) {
            parsed->pr.ci = runs || summary != github::Ci::kNone ? summary : github::Ci::kUnknown;
        }
    }
    std::lock_guard<std::mutex> lock(mutex);
    if (!detail.open || job.request != detail_request) {
        return;
    }
    detail.loading = false;
    detail.busy = false;
    if (parsed) {
        detail.detail = std::move(*parsed);
    } else {
        detail.message = parsed.error();
    }
    Touch(detail);
}

// Acts on exactly the pull request the owner confirmed (job.pr_id), whatever the
// screen shows by the time the job runs.
void RunAction(const Job& job) {
    const std::string& repo = job.repo;
    const int number = job.number;
    std::string label = "#" + std::to_string(number) + " en " + repo;
    std::string body = job.kind == JobKind::kMerge ? github::MergeRequest(job.pr_id, job.head_oid)
                                                   : github::ReviewRequest(job.pr_id, job.event);
    auto reply = Post(body);
    auto done = reply ? github::ParseMutation(reply->first, reply->second)
                      : std::expected<void, std::string>(std::unexpected(reply.error()));
    // Updates the detail view only while it still shows the pull request acted on.
    auto shows_this_pr = [&]() {
        return detail.open && detail.detail && detail.detail->pr.id == job.pr_id;
    };
    if (!done) {
        ESP_LOGW(TAG, "Action on %s failed: %s", label.c_str(), done.error().c_str());
        std::lock_guard<std::mutex> lock(mutex);
        if (shows_this_pr()) {
            detail.busy = false;
            detail.message = done.error();
            Touch(detail);
        } else {
            SetNotice("No se pudo con " + label + ": " + done.error());
        }
        return;
    }
    if (job.kind == JobKind::kMerge) {
        ESP_LOGI(TAG, "Merged %s", label.c_str());
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (shows_this_pr()) {
                detail_request++;
                detail = DetailSnapshot{false, false, false, "", std::nullopt, detail.version + 1};
            }
            SetNotice("Merge hecho: " + label + ".");
        }
        RunRefresh();
        return;
    }
    ESP_LOGI(TAG, "Reviewed %s", label.c_str());
    uint32_t request = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!shows_this_pr()) {
            return;
        }
        detail.message =
            job.event == github::ReviewEvent::kApprove ? "Aprobado." : "Cambios pedidos.";
        Touch(detail);
        request = detail_request;
    }
    Job again{JobKind::kDetail, repo, number};
    again.request = request;
    RunDetail(again);
}

void ClientTask(void*) {
    NarsilWaitForNetwork();
    Enqueue(Job{JobKind::kRefresh});
    while (true) {
        TickType_t wait;
        {
            std::lock_guard<std::mutex> lock(mutex);
            wait = screen_visible ? kVisiblePoll : kHiddenPoll;
        }
        bool notified = ulTaskNotifyTake(pdTRUE, wait) > 0;
        bool no_token = CurrentToken().empty();
        if (no_token || !NarsilNetworkReady()) {
            if (!TakeJobs().empty()) {
                SettleDetail(no_token ? "Falta el token de GitHub." : "Sin conexión a internet.");
            }
            continue;
        }
        std::deque<Job> pending = TakeJobs();
        if (!notified && pending.empty()) {
            pending.push_back(Job{JobKind::kRefresh});
        }
        bool refreshed = false;
        for (const Job& job : pending) {
            switch (job.kind) {
                case JobKind::kRefresh:
                    if (!refreshed) {
                        RunRefresh();
                        refreshed = true;
                    }
                    break;
                case JobKind::kDetail:
                    RunDetail(job);
                    break;
                case JobKind::kMerge:
                case JobKind::kReview:
                    RunAction(job);
                    break;
            }
        }
    }
}

void StoreToken(const std::string& value) {
    {
        Settings settings(kSettingsNamespace, true);
        if (value.empty()) {
            settings.EraseKey(kTokenKey);
        } else {
            settings.SetString(kTokenKey, value);
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        token = value;
        token_generation++;
        uint32_t version = snapshot.version;
        snapshot = Snapshot{};
        snapshot.phase = value.empty() ? Phase::kNoToken : Phase::kLoading;
        snapshot.version = version + 1;
    }
    if (!value.empty()) {
        Enqueue(Job{JobKind::kRefresh});
    }
}

void HandleConsoleLine(const std::string& line) {
    if (line == "GHTOKEN ?") {
        std::printf("github token %s\n", CurrentToken().empty() ? "missing" : "present");
        return;
    }
    if (line == "GHTOKEN -") {
        StoreToken("");
        std::printf("github token erased\n");
        return;
    }
    if (line.rfind("GHTOKEN ", 0) != 0) {
        return;
    }
    std::string value = line.substr(8);
    if (!github::ValidToken(value)) {
        std::printf("github token rejected: not a GitHub token\n");
        return;
    }
    StoreToken(value);
    std::printf("github token saved\n");
}

void ConsoleTask(void*) {
    std::string line;
    bool overflow = false;
    while (true) {
        uint8_t c;
        if (uart_read_bytes(kConsoleUart, &c, 1, portMAX_DELAY) != 1 || c == '\r') {
            continue;
        }
        if (c != '\n') {
            if (line.size() < kConsoleLine) {
                line.push_back(static_cast<char>(c));
            } else {
                overflow = true;
            }
            continue;
        }
        if (!overflow) {
            HandleConsoleLine(line);
        }
        line.clear();
        overflow = false;
    }
}

ToolResult GetStatusTool(const PropertyList&) {
    ESP_LOGI(TAG, "Tool self.github.get_status");
    Snapshot s = GetSnapshot();
    if (s.phase == Phase::kNoToken) {
        return std::string(
            "No tengo el token de GitHub: hay que cargarlo una vez por USB en la panza.");
    }
    RequestRefresh();
    if (s.phase == Phase::kError && s.prs.empty()) {
        return s.message;
    }
    if (s.phase == Phase::kLoading && s.prs.empty()) {
        return std::string("Estoy consultando GitHub; pregúntame de nuevo en unos segundos.");
    }
    return github::VoiceSummary(s.prs);
}

}  // namespace

Snapshot GetSnapshot() {
    std::lock_guard<std::mutex> lock(mutex);
    return snapshot;
}

DetailSnapshot GetDetail() {
    std::lock_guard<std::mutex> lock(mutex);
    return detail;
}

void SetScreenVisible(bool visible) {
    bool refresh = false;
    {
        std::lock_guard<std::mutex> lock(mutex);
        refresh = visible && !screen_visible && xTaskGetTickCount() - last_refresh > kMinRefreshGap;
        screen_visible = visible;
    }
    if (refresh) {
        Enqueue(Job{JobKind::kRefresh});
    } else if (task != nullptr) {
        xTaskNotifyGive(task);
    }
}

void RequestRefresh() {
    bool stale;
    {
        std::lock_guard<std::mutex> lock(mutex);
        stale = xTaskGetTickCount() - last_refresh > kMinRefreshGap;
    }
    if (stale) {
        Enqueue(Job{JobKind::kRefresh});
    }
}

void OpenDetail(const std::string& repo, int number) {
    Job job{JobKind::kDetail, repo, number};
    {
        std::lock_guard<std::mutex> lock(mutex);
        job.request = ++detail_request;
        detail = DetailSnapshot{true, true, false, "", std::nullopt, detail.version + 1};
    }
    if (!Enqueue(std::move(job))) {
        SettleDetail("Hay muchas peticiones en curso; inténtalo en un momento.");
    }
}

void CloseDetail() {
    std::lock_guard<std::mutex> lock(mutex);
    detail_request++;
    detail = DetailSnapshot{false, false, false, "", std::nullopt, detail.version + 1};
}

namespace {

// Queues `kind` for `pr` only while the detail on screen is that same pull request.
void RequestAction(JobKind kind, const github::PullRequest& pr, github::ReviewEvent event,
                   const char* message) {
    Job job{kind, pr.repo, pr.number, event};
    job.pr_id = pr.id;
    job.head_oid = pr.head_oid;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (pr.id.empty() || !detail.open || !detail.detail || detail.busy ||
            detail.detail->pr.id != pr.id) {
            return;
        }
        detail.busy = true;
        detail.message = message;
        Touch(detail);
    }
    if (!Enqueue(std::move(job))) {
        SettleDetail("Hay muchas peticiones en curso; inténtalo en un momento.");
    }
}

}  // namespace

void RequestMerge(const github::PullRequest& pr) {
    RequestAction(JobKind::kMerge, pr, github::ReviewEvent::kApprove, "Haciendo merge...");
}

void RequestReview(const github::PullRequest& pr, github::ReviewEvent event) {
    RequestAction(JobKind::kReview, pr, event, "Enviando revisión...");
}

void StartGitHub() {
    {
        Settings settings(kSettingsNamespace, false);
        std::string stored = settings.GetString(kTokenKey);
        std::lock_guard<std::mutex> lock(mutex);
        token = github::ValidToken(stored) ? stored : "";
        snapshot.phase = token.empty() ? Phase::kNoToken : Phase::kLoading;
        snapshot.version = 1;
    }
    ESP_LOGI(TAG, "GitHub token %s", CurrentToken().empty() ? "missing" : "loaded");

    if (uart_driver_install(kConsoleUart, 512, 0, 0, nullptr, 0) == ESP_OK) {
        xTaskCreate(ConsoleTask, "github_console", 4096, nullptr, 2, nullptr);
    } else {
        ESP_LOGW(TAG, "USB console input unavailable: the token cannot be set");
    }
    xTaskCreate(ClientTask, "github", kClientStack, nullptr, 2, &task);

    McpServer::GetInstance().AddTool(
        "self.github.get_status",
        "The owner's open GitHub pull requests and their CI: repository, number, title and "
        "whether CI is green, red or running. Use it for \"¿cómo van mis PRs?\" or \"¿pasó el "
        "CI?\". Read only: it never merges or reviews; that is done only on the belly's "
        "touchscreen GitHub tab, so never offer to merge by voice. Summarize it briefly.",
        PropertyList(), GetStatusTool);
}

}  // namespace github_tab
