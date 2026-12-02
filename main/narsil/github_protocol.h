#ifndef NARSIL_GITHUB_PROTOCOL_H_
#define NARSIL_GITHUB_PROTOCOL_H_

#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace github {

constexpr const char* kGraphqlUrl = "https://api.github.com/graphql";
constexpr size_t kMaxPullRequests = 20;
constexpr size_t kMaxChecks = 20;
constexpr size_t kMaxComments = 5;
constexpr size_t kMaxCommentChars = 280;

// kNone: the commit has no CI. kUnknown: GitHub would not say (see ActionsRunsUrl).
enum class Ci { kNone, kUnknown, kPending, kSuccess, kFailure };

struct PullRequest {
    std::string id;
    std::string repo;
    int number = 0;
    std::string title;
    std::string author;
    bool draft = false;
    Ci ci = Ci::kNone;
    std::string mergeable;
    std::string head_oid;
    std::string review_decision;
};

struct Check {
    std::string name;
    Ci state = Ci::kNone;
};

struct Comment {
    std::string author;
    std::string text;
};

struct Detail {
    PullRequest pr;
    std::string merge_state;
    std::vector<Check> checks;
    std::vector<Comment> comments;
};

enum class ReviewEvent { kApprove, kRequestChanges };

// GraphQL request bodies ({"query": ..., "variables": ...}).
std::string ViewerRequest();
std::string ListRequest(std::string_view login);
std::string DetailRequest(std::string_view repo, int number);
// Merges only if the branch still ends at `head_oid`, the commit the owner saw.
std::string MergeRequest(std::string_view pull_request_id, std::string_view head_oid);
std::string ReviewRequest(std::string_view pull_request_id, ReviewEvent event);

// Fine-grained tokens cannot read check runs (GitHub gives the Checks permission only to
// GitHub Apps), so the GraphQL check-run nodes are refused. The CI of GitHub Actions is
// read instead from the workflow runs of the head commit (REST, "Actions: Read").
std::string ActionsRunsUrl(std::string_view repo, std::string_view head_sha);
std::expected<std::vector<Check>, std::string> ParseActionsRuns(int status, std::string_view body);
// One state for a set of checks: any failure, else any still running, else green.
Ci Summarize(const std::vector<Check>& checks);

// Each parser takes the HTTP status and body of a GraphQL reply. Errors are short
// Spanish sentences, never the token or the raw body. The list and the detail accept
// partial replies: a refused field leaves its value unknown instead of failing all.
std::expected<std::string, std::string> ParseViewer(int status, std::string_view body);
std::expected<std::vector<PullRequest>, std::string> ParseList(int status, std::string_view body);
std::expected<Detail, std::string> ParseDetail(int status, std::string_view body);
std::expected<void, std::string> ParseMutation(int status, std::string_view body);

// Whether the screen may offer to merge: open, not a draft, no conflicts.
bool CanMerge(const PullRequest& pr);

bool operator==(const PullRequest& a, const PullRequest& b);
// GitHub refuses reviews from a pull request's own author.
bool CanReview(const PullRequest& pr, std::string_view viewer_login);

// What Anduril says for "¿cómo van mis PRs?".
std::string VoiceSummary(const std::vector<PullRequest>& prs);

// A token as GitHub issues them: 20-255 characters of letters, digits and "_".
bool ValidToken(std::string_view token);

}  // namespace github

#endif  // NARSIL_GITHUB_PROTOCOL_H_
