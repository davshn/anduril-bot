#ifndef NARSIL_GITHUB_CLIENT_H_
#define NARSIL_GITHUB_CLIENT_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "narsil/github_protocol.h"

// The belly's GitHub client. One task talks to GitHub; the screen and the voice tool
// read snapshots of its last results and queue requests, so neither ever waits on
// the network. The token lives in NVS, stored over the USB console with
// "GHTOKEN <token>" (scripts/provision-github-token.ps1); it is never logged.
namespace github_tab {

enum class Phase { kNoToken, kLoading, kReady, kError };

struct Snapshot {
    Phase phase = Phase::kNoToken;
    std::string message;
    std::string notice;
    std::string login;
    std::vector<github::PullRequest> prs;
    uint32_t version = 0;
};

struct DetailSnapshot {
    bool open = false;
    bool loading = false;
    bool busy = false;
    std::string message;
    std::optional<github::Detail> detail;
    uint32_t version = 0;
};

// Registers the voice tool, starts the console reader and the client task.
void StartGitHub();

Snapshot GetSnapshot();
DetailSnapshot GetDetail();

void SetScreenVisible(bool visible);
void RequestRefresh();
void OpenDetail(const std::string& repo, int number);
void CloseDetail();
// Act on `pr`, the pull request the owner confirmed. Only the touchscreen calls these,
// after a confirmation; they do nothing unless the open detail still shows `pr`.
void RequestMerge(const github::PullRequest& pr);
void RequestReview(const github::PullRequest& pr, github::ReviewEvent event);

}  // namespace github_tab

#endif  // NARSIL_GITHUB_CLIENT_H_
