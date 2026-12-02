"""Run the GitHub tab's protocol code of the Anduril belly on the host.

It builds the GraphQL requests and reads GitHub's replies with fake data. Like
test_web_search_format, it needs a C++23 compiler and the cJSON development headers
(MCP_CJSON_CFLAGS / MCP_CJSON_LIBS override where they are) and is skipped without them.
"""

import json
import os
import shlex
import shutil
import subprocess
import tempfile
import textwrap
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

DRIVER = r'''
#include <cstdio>
#include <string>
#include <vector>
#include "narsil/github_protocol.h"

using namespace github;

static const char* CiName(Ci ci)
{
    switch (ci) {
        case Ci::kSuccess: return "success";
        case Ci::kFailure: return "failure";
        case Ci::kPending: return "pending";
        case Ci::kUnknown: return "unknown";
        default: return "none";
    }
}

static void Print(const char* name, const std::string& value)
{
    std::printf("%s=%s\n", name, value.c_str());
}

static std::string Pr(const PullRequest& pr)
{
    return pr.repo + "#" + std::to_string(pr.number) + "|" + pr.id + "|" + pr.title + "|" +
           pr.author + "|" + (pr.draft ? "draft" : "ready") + "|" + CiName(pr.ci) + "|" +
           pr.mergeable + "|" + pr.review_decision + "|" + pr.head_oid;
}

static void ShowList(const char* name, int status, const char* body)
{
    auto list = ParseList(status, body);
    if (!list) {
        Print(name, "error:" + list.error());
        return;
    }
    std::string out = std::to_string(list->size());
    for (const auto& pr : *list) out += " ; " + Pr(pr);
    Print(name, out);
}

static const char* kList = R"({"data":{"search":{"nodes":[
 {"id":"PR_1","number":19,"title":"feat: GitHub tab\non the belly","isDraft":false,"headRefOid":"abc19",
  "author":{"login":"davshn"},"repository":{"nameWithOwner":"davshn/anduril-bot"},
  "mergeable":"MERGEABLE","reviewDecision":null,
  "commits":{"nodes":[{"commit":{"statusCheckRollup":{"state":"SUCCESS"}}}]}},
 {"id":"PR_2","number":7,"title":"chore: bump","isDraft":true,
  "author":{"login":"dependabot"},"repository":{"nameWithOwner":"davshn/narsil-boss"},
  "mergeable":"CONFLICTING","reviewDecision":"REVIEW_REQUIRED",
  "commits":{"nodes":[{"commit":{"statusCheckRollup":{"state":"FAILURE"}}}]}},
 {"id":"PR_3","number":3,"title":"docs","isDraft":false,"author":null,
  "repository":{"nameWithOwner":"davshn/notes"},"mergeable":"UNKNOWN",
  "commits":{"nodes":[{"commit":{"statusCheckRollup":null}}]}},
 {"id":"PR_4","number":4,"title":"running","isDraft":false,"author":{"login":"davshn"},
  "repository":{"nameWithOwner":"davshn/x"},"mergeable":"MERGEABLE",
  "commits":{"nodes":[{"commit":{"statusCheckRollup":{"state":"PENDING"}}}]}},
 {}
]}}})";

static const char* kPartialList = R"({"data":{"search":{"nodes":[
 {"id":"PR_9","number":9,"title":"refused checks","isDraft":false,"headRefOid":"abc9",
  "author":{"login":"davshn"},"repository":{"nameWithOwner":"davshn/anduril-bot"},
  "mergeable":"MERGEABLE","commits":{"nodes":[{"commit":{"statusCheckRollup":null}}]}}
]}},"errors":[{"type":"FORBIDDEN","path":["search","nodes",0,"commits"],
 "message":"Resource not accessible by personal access token"}]})";

static const char* kRuns = R"({"total_count":4,"workflow_runs":[
 {"name":"Narsil belly","status":"completed","conclusion":"failure"},
 {"name":"Narsil belly","status":"completed","conclusion":"success"},
 {"name":"Narsil head","status":"in_progress","conclusion":null},
 {"name":"Lint","status":"completed","conclusion":"skipped"}
]})";

static std::string Checks(const std::vector<Check>& checks)
{
    std::string out;
    for (const auto& c : checks) out += c.name + ":" + CiName(c.state) + ";";
    return out;
}

static const char* kDetail = R"({"data":{"repository":{"pullRequest":{
 "id":"PR_1","number":19,"title":"feat: tab","isDraft":false,"headRefOid":"abc19","author":{"login":"dependabot"},
 "repository":{"nameWithOwner":"davshn/anduril-bot"},"mergeable":"MERGEABLE",
 "reviewDecision":"APPROVED","mergeStateStatus":"BLOCKED",
 "commits":{"nodes":[{"commit":{"statusCheckRollup":{"state":"PENDING"},"status":{"contexts":[
  {"context":"ci/legacy","state":"PENDING"},{"context":"deploy","state":"SUCCESS"},
  {"context":"lint","state":"ERROR"}
 ]}}}]},
 "reviews":{"nodes":[{"author":{"login":"ana"},"state":"APPROVED","body":""},
  {"author":{"login":"luis"},"state":"CHANGES_REQUESTED","body":"Falta\nun test"}]},
 "comments":{"nodes":[{"author":{"login":"a"},"body":"uno"},{"author":{"login":"b"},"body":"dos"},
  {"author":{"login":"c"},"body":"tres"},{"author":{"login":"d"},"body":"cuatro"}]}
}}}})";

int main()
{
    Print("viewer_request", ViewerRequest());
    Print("list_request", ListRequest("davshn"));
    Print("detail_request", DetailRequest("davshn/anduril-bot", 19));
    Print("merge_request", MergeRequest("PR_1", "abc19"));
    Print("approve_request", ReviewRequest("PR_1", ReviewEvent::kApprove));
    Print("changes_request", ReviewRequest("PR_1", ReviewEvent::kRequestChanges));

    auto viewer = ParseViewer(200, R"({"data":{"viewer":{"login":"davshn"}}})");
    Print("viewer", viewer ? *viewer : "error:" + viewer.error());
    auto no_login = ParseViewer(200, R"({"data":{"viewer":{}}})");
    Print("viewer_missing", no_login ? *no_login : "error:" + no_login.error());

    ShowList("list", 200, kList);
    ShowList("list_401", 401, R"({"message":"Bad credentials"})");
    ShowList("list_403", 403, "");
    ShowList("list_500", 500, "");
    ShowList("list_graphql_error", 200,
             R"({"errors":[{"message":"Resource not accessible\nby integration"}]})");
    ShowList("list_not_json", 200, "<html>");
    ShowList("list_no_nodes", 200, R"({"data":{"search":{}}})");
    ShowList("list_empty", 200, R"({"data":{"search":{"nodes":[]}}})");
    ShowList("list_partial", 200, kPartialList);
    ShowList("list_errors_without_data", 200,
             R"({"data":null,"errors":[{"message":"Resource not accessible by personal access token"}]})");

    Print("actions_url", ActionsRunsUrl("davshn/anduril-bot", "abc19"));
    auto runs = ParseActionsRuns(200, kRuns);
    Print("actions_runs", runs ? Checks(*runs) : "error:" + runs.error());
    Print("actions_summary", runs ? CiName(Summarize(*runs)) : "error");
    auto no_runs = ParseActionsRuns(200, R"({"total_count":0,"workflow_runs":[]})");
    Print("actions_none", no_runs ? std::string(CiName(Summarize(*no_runs))) : "error");
    auto forbidden = ParseActionsRuns(403, "");
    Print("actions_403", forbidden ? "ok" : "error:" + forbidden.error());
    auto garbage = ParseActionsRuns(200, "<html>");
    Print("actions_not_json", garbage ? "ok" : "error:" + garbage.error());
    Print("summary_green", CiName(Summarize({{"a", Ci::kSuccess}, {"b", Ci::kSuccess}})));
    Print("summary_running", CiName(Summarize({{"a", Ci::kSuccess}, {"b", Ci::kPending}})));
    Print("summary_red", CiName(Summarize({{"a", Ci::kPending}, {"b", Ci::kFailure}})));

    auto detail = ParseDetail(200, kDetail);
    if (detail) {
        Print("detail_pr", Pr(detail->pr));
        Print("detail_merge_state", detail->merge_state);
        Print("detail_checks", Checks(detail->checks));
        std::string comments;
        for (const auto& c : detail->comments) comments += c.author + ":" + c.text + ";";
        Print("detail_comments", comments);
    } else {
        Print("detail_pr", "error:" + detail.error());
    }
    auto partial_detail = ParseDetail(200, R"({"data":{"repository":{"pullRequest":{
 "id":"PR_9","number":9,"title":"t","headRefOid":"abc9","repository":{"nameWithOwner":"davshn/x"},
 "commits":null}}},"errors":[{"message":"Resource not accessible by personal access token"}]})");
    Print("detail_partial", partial_detail ? Pr(partial_detail->pr) : "error:" + partial_detail.error());
    auto missing = ParseDetail(200, R"({"data":{"repository":{"pullRequest":null}}})");
    Print("detail_missing", missing ? "ok" : "error:" + missing.error());

    std::string long_body = "{\"data\":{\"repository\":{\"pullRequest\":{\"id\":\"X\",\"number\":1,"
                            "\"comments\":{\"nodes\":[{\"author\":{\"login\":\"z\"},\"body\":\"";
    for (int i = 0; i < 150; i++) long_body += "ñ";
    long_body += "\"}]}}}}}";
    auto long_detail = ParseDetail(200, long_body);
    Print("long_comment_bytes",
          long_detail ? std::to_string(long_detail->comments.at(0).text.size()) : "error");

    auto merged = ParseMutation(200, R"({"data":{"mergePullRequest":{"pullRequest":{"merged":true}}}})");
    Print("mutation_ok", merged ? "ok" : "error:" + merged.error());
    auto blocked = ParseMutation(200,
        R"({"data":{"mergePullRequest":null},"errors":[{"message":"Pull request is not mergeable"}]})");
    Print("mutation_error", blocked ? "ok" : "error:" + blocked.error());
    auto nothing = ParseMutation(200, R"({"data":{"mergePullRequest":null}})");
    Print("mutation_null_payload", nothing ? "ok" : "error:" + nothing.error());

    PullRequest pr;
    pr.mergeable = "MERGEABLE";
    Print("can_merge_no_head", CanMerge(pr) ? "1" : "0");
    pr.head_oid = "abc19";
    Print("can_merge", CanMerge(pr) ? "1" : "0");
    PullRequest same = pr;
    Print("same_pr", same == pr ? "1" : "0");
    same.ci = Ci::kFailure;
    Print("changed_ci", same == pr ? "1" : "0");
    pr.draft = true;
    Print("can_merge_draft", CanMerge(pr) ? "1" : "0");
    pr.draft = false;
    pr.mergeable = "CONFLICTING";
    Print("can_merge_conflict", CanMerge(pr) ? "1" : "0");
    pr.mergeable = "UNKNOWN";
    Print("can_merge_unknown", CanMerge(pr) ? "1" : "0");
    pr.author = "DavShn";
    Print("can_review_own", CanReview(pr, "davshn") ? "1" : "0");
    pr.author = "dependabot";
    Print("can_review_other", CanReview(pr, "davshn") ? "1" : "0");
    pr.author = "";
    Print("can_review_unknown_author", CanReview(pr, "davshn") ? "1" : "0");

    Print("voice_none", VoiceSummary({}));
    PullRequest one;
    one.repo = "davshn/anduril-bot";
    one.number = 19;
    one.title = "feat: GitHub tab";
    one.ci = Ci::kSuccess;
    Print("voice_one", VoiceSummary({one}));
    std::vector<PullRequest> seven(7, one);
    seven[1].ci = Ci::kFailure;
    seven[2].ci = Ci::kPending;
    seven[3].ci = Ci::kUnknown;
    seven[3].draft = true;
    Print("voice_seven", VoiceSummary(seven));

    // Token-shaped strings are built at run time so that no secret scanner mistakes
    // these fake tokens for real ones.
    Print("token_classic", ValidToken(std::string("ghp") + "_" + std::string(36, 'a')) ? "1" : "0");
    Print("token_fine_grained",
          ValidToken(std::string("github") + "_pat_" + std::string(22, 'B') + "_" +
                     std::string(59, 'c'))
              ? "1" : "0");
    Print("token_short", ValidToken("ghp_123") ? "1" : "0");
    Print("token_space", ValidToken("ghp_0123456789abcdef 0123456789") ? "1" : "0");
    Print("token_newline", ValidToken("ghp_0123456789abcdef0123456789\n") ? "1" : "0");
    Print("token_too_long", ValidToken(std::string(256, 'a')) ? "1" : "0");
    return 0;
}
'''

PROBE = r'''
#include <expected>
#include "cJSON.h"
int main() { std::expected<int, int> value = 1; cJSON_Delete(cJSON_CreateObject()); return *value - 1; }
'''

EXPECTED = {
    "viewer": "davshn",
    "viewer_missing": "error:No entendí la respuesta de GitHub.",
    "list": "4 ; davshn/anduril-bot#19|PR_1|feat: GitHub tab on the belly|davshn|ready|success|MERGEABLE||abc19"
    " ; davshn/narsil-boss#7|PR_2|chore: bump|dependabot|draft|failure|CONFLICTING|REVIEW_REQUIRED|"
    " ; davshn/notes#3|PR_3|docs||ready|none|UNKNOWN||"
    " ; davshn/x#4|PR_4|running|davshn|ready|pending|MERGEABLE||",
    "list_401": "error:GitHub no aceptó el token: revisa que sea válido.",
    "list_403": "error:GitHub rechazó la petición: faltan permisos o se pasó el límite de uso.",
    "list_500": "error:GitHub respondió con el error 500.",
    "list_graphql_error": "error:GitHub dijo: Resource not accessible by integration",
    "list_not_json": "error:No entendí la respuesta de GitHub.",
    "list_no_nodes": "error:No entendí la respuesta de GitHub.",
    "list_empty": "0",
    "list_partial": "1 ; davshn/anduril-bot#9|PR_9|refused checks|davshn|ready|unknown|MERGEABLE||abc9",
    "list_errors_without_data": "error:GitHub dijo: Resource not accessible by personal access token",
    "actions_url": "https://api.github.com/repos/davshn/anduril-bot/actions/runs?per_page=10&head_sha=abc19",
    "actions_runs": "Narsil belly:failure;Narsil head:pending;Lint:success;",
    "actions_summary": "failure",
    "actions_none": "none",
    "actions_403": "error:GitHub rechazó la petición: faltan permisos o se pasó el límite de uso.",
    "actions_not_json": "error:No entendí la respuesta de GitHub.",
    "summary_green": "success",
    "summary_running": "pending",
    "summary_red": "failure",
    "detail_partial": "davshn/x#9|PR_9|t||ready|unknown|||abc9",
    "detail_pr": "davshn/anduril-bot#19|PR_1|feat: tab|dependabot|ready|pending|MERGEABLE|APPROVED|abc19",
    "detail_merge_state": "BLOCKED",
    "detail_checks": "ci/legacy:pending;deploy:success;lint:failure;",
    "detail_comments": "luis:pidió cambios: Falta un test;a:uno;b:dos;c:tres;d:cuatro;",
    "detail_missing": "error:GitHub no encontró ese PR.",
    "long_comment_bytes": str(280 + 3),
    "mutation_ok": "ok",
    "mutation_error": "error:GitHub dijo: Pull request is not mergeable",
    "mutation_null_payload": "error:GitHub no hizo el cambio.",
    "can_merge_no_head": "0",
    "can_merge": "1",
    "same_pr": "1",
    "changed_ci": "0",
    "can_merge_draft": "0",
    "can_merge_conflict": "0",
    "can_merge_unknown": "0",
    "can_review_own": "0",
    "can_review_other": "1",
    "can_review_unknown_author": "0",
    "voice_none": "No tienes PRs abiertos.",
    "voice_one": 'Tienes 1 PR abierto: #19 en anduril-bot, "feat: GitHub tab", CI en verde.',
    "voice_seven": 'Tienes 7 PRs abiertos: #19 en anduril-bot, "feat: GitHub tab", CI en verde; '
    '#19 en anduril-bot, "feat: GitHub tab", CI en rojo; '
    '#19 en anduril-bot, "feat: GitHub tab", CI corriendo; '
    '#19 en anduril-bot, "feat: GitHub tab", CI sin datos, borrador; '
    '#19 en anduril-bot, "feat: GitHub tab", CI en verde; y 2 más.',
    "token_classic": "1",
    "token_fine_grained": "1",
    "token_short": "0",
    "token_space": "0",
    "token_newline": "0",
    "token_too_long": "0",
}

REQUESTS = (
    "viewer_request",
    "list_request",
    "detail_request",
    "merge_request",
    "approve_request",
    "changes_request",
)


class GitHubProtocolTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        if not compiler or shutil.which(compiler[0]) is None:
            raise unittest.SkipTest("requires a host C++23 compiler")
        cjson_flags = shlex.split(os.environ.get("MCP_CJSON_CFLAGS", "-I/usr/include/cjson"))
        libs = shlex.split(os.environ.get("MCP_CJSON_LIBS", "-lcjson"))
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "probe.cc").write_text(textwrap.dedent(PROBE))
            probe = subprocess.run(
                compiler + ["-std=c++23", *cjson_flags, str(tmp_path / "probe.cc"), *libs,
                            "-o", str(tmp_path / "probe")],
                capture_output=True, text=True)
            if probe.returncode != 0:
                reason = "requires C++23 and cJSON development headers: " + probe.stderr
                # CI sets this so the tests fail instead of silently skipping.
                if os.environ.get("NARSIL_REQUIRE_HOST_CJSON") == "1":
                    raise AssertionError(reason)
                raise unittest.SkipTest(reason)
            (tmp_path / "driver.cc").write_text(DRIVER, encoding="utf-8")
            subprocess.run(
                compiler + ["-std=c++23", "-Wall", "-Wextra", "-Werror", *cjson_flags,
                            "-I", str(REPO_ROOT / "main"), str(tmp_path / "driver.cc"),
                            str(REPO_ROOT / "main" / "narsil" / "github_protocol.cc"), *libs,
                            "-o", str(tmp_path / "driver")],
                check=True)
            run = subprocess.run([str(tmp_path / "driver")], check=True, capture_output=True,
                                 encoding="utf-8")
        cls.results = dict(line.split("=", 1) for line in run.stdout.splitlines())

    def test_replies_are_parsed_into_pull_requests_checks_and_comments(self):
        results = {k: v for k, v in self.results.items() if k not in REQUESTS}
        self.assertEqual(results, EXPECTED)

    def test_requests_are_graphql_with_variables(self):
        bodies = {name: json.loads(self.results[name]) for name in REQUESTS}
        self.assertEqual(bodies["viewer_request"], {"query": "query{viewer{login}}"})
        self.assertEqual(
            bodies["list_request"]["variables"],
            {"q": "is:pr is:open archived:false sort:updated-desc user:davshn", "n": 20},
        )
        self.assertIn("search(query:$q,type:ISSUE,first:$n)", bodies["list_request"]["query"])
        self.assertIn("statusCheckRollup{state}", bodies["list_request"]["query"])
        self.assertEqual(bodies["detail_request"]["variables"],
                         {"owner": "davshn", "name": "anduril-bot", "number": 19})
        self.assertIn("mergeStateStatus", bodies["detail_request"]["query"])
        # Fine-grained tokens cannot read check runs; asking for them fails the reply.
        self.assertNotIn("CheckRun", bodies["detail_request"]["query"])
        self.assertNotIn("contexts(", bodies["detail_request"]["query"])
        self.assertIn("status{contexts{context state}}", bodies["detail_request"]["query"])
        self.assertIn("headRefOid", bodies["detail_request"]["query"])
        self.assertEqual(bodies["merge_request"]["variables"], {"id": "PR_1", "head": "abc19"})
        self.assertIn("expectedHeadOid:$head", bodies["merge_request"]["query"])
        self.assertIn("mergeMethod:MERGE", bodies["merge_request"]["query"])
        self.assertIn("headRefOid", bodies["list_request"]["query"])
        self.assertEqual(bodies["approve_request"]["variables"]["event"], "APPROVE")
        self.assertEqual(bodies["changes_request"]["variables"]["event"], "REQUEST_CHANGES")
        self.assertTrue(bodies["changes_request"]["variables"]["body"])


if __name__ == "__main__":
    unittest.main()
