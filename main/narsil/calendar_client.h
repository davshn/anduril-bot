#ifndef NARSIL_CALENDAR_CLIENT_H_
#define NARSIL_CALENDAR_CLIENT_H_

#include <cstdint>
#include <string>
#include <vector>

#include "narsil/calendar_feeds.h"
#include "narsil/ical.h"

// The belly's calendar client. One task downloads the owner's calendars (see
// narsil/calendar_feeds.h) for the month on screen; the tab and the voice read
// snapshots of its last results and queue requests, so neither waits on the network.
namespace calendar_tab {

// The belly's offset from UTC. Colombia keeps UTC-5 all year.
constexpr int kLocalOffsetMinutes = -300;

enum class Phase { kNoCalendars, kIdle, kLoading, kReady };

struct Source {
    std::string name;  // Empty for an unused slot.
    uint32_t color = 0;
    bool loaded = false;
    std::string error;  // Spanish, when its last download failed.
};

struct Entry {
    ical::Event event;
    int calendar = 0;  // Index into Snapshot::calendars.
};

struct Snapshot {
    Phase phase = Phase::kNoCalendars;
    int year = 0;
    int month = 0;
    int64_t from = 0;
    int64_t to = 0;
    std::vector<Source> calendars;
    std::vector<Entry> events;  // By start, of the month's window.
    uint32_t version = 0;
};

// Loads the calendars, registers the console commands and starts the client task.
void StartCalendar();

Snapshot GetSnapshot();

void SetScreenVisible(bool visible);
// Downloads the window of `month` of `year`, unless it is already loaded.
void ShowMonth(int year, int month);
// Downloads the shown month again.
void RequestRefresh();

}  // namespace calendar_tab

#endif  // NARSIL_CALENDAR_CLIENT_H_
