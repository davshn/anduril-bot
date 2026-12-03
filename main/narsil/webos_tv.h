#ifndef NARSIL_WEBOS_TV_H_
#define NARSIL_WEBOS_TV_H_

#include <cstdint>
#include <string>

// Registers the TV MCP tools and starts the task that pairs with and controls
// the owner's LG webOS TV on the home network.
void StartWebOsTv();

// A command for the TV, as self.tv.control takes it. `job` identifies the queued work, 0 when
// the command was refused at once; `error` then says why, in English.
struct TvCommandResult {
    uint32_t job = 0;
    std::string error;
};

// Checks and queues a command for the TV task, the same path self.tv.control takes. Safe from
// any task: it only locks and queues.
TvCommandResult WebOsTvControl(const std::string& action, const std::string& value, int level);

// kUnknown: the job ended long enough ago that later jobs replaced its outcome.
enum class TvJobState { kPending, kDone, kFailed, kUnknown };

// The state of a job WebOsTvControl queued; `error` gets the reason when it failed.
TvJobState WebOsTvJobState(uint32_t job, std::string* error);

// The TV as the belly last saw it. `volume` is -1 when unknown. `reads` counts the times the TV
// answered a state read, so a caller can wait for a read newer than the one it saw.
struct TvSnapshot {
    bool paired = false;
    bool reachable = false;
    std::string power;
    int volume = -1;
    bool muted = false;
    uint32_t reads = 0;
};

TvSnapshot WebOsTvSnapshot();

// Asks the TV task to read the TV's state again, at most once every 30 seconds.
void WebOsTvRefresh();

#endif  // NARSIL_WEBOS_TV_H_
