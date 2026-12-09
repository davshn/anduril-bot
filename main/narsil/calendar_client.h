#ifndef NARSIL_CALENDAR_CLIENT_H_
#define NARSIL_CALENDAR_CLIENT_H_

#include <cstdint>
#include <string>
#include <vector>

#include "narsil/calendar_feeds.h"
#include "narsil/calendar_view.h"

// The belly's calendar client. One task downloads the owner's calendars (see
// narsil/calendar_feeds.h) for the month on screen and, once the clock is set, for the
// days around today, which the voice tool self.calendar.get_day answers from. The tab
// and the voice read copies of its last results and queue requests, so neither waits
// on the network.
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

// Its `calendar` is an index into Snapshot::calendars.
using Entry = calendar_view::Item;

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
// The version of the current snapshot, without copying it.
uint32_t GetSnapshotVersion();

void SetScreenVisible(bool visible);
// Downloads the window of `month` of `year`, unless it is already loaded.
void ShowMonth(int year, int month);
// Downloads the shown month again.
void RequestRefresh();

// The events of `date` from the last downloads, in calendar_view::OnDay order, and the
// calendars. False when that day was not downloaded from every calendar.
bool EventsOn(const calendar_view::Date& date, std::vector<Entry>* items,
              std::vector<Source>* sources);

}  // namespace calendar_tab

#endif  // NARSIL_CALENDAR_CLIENT_H_
