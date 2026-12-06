#ifndef NARSIL_ICAL_H_
#define NARSIL_ICAL_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

// Reads a calendar in iCalendar format (RFC 5545), such as a Google Calendar's secret
// iCal address, without ESP-IDF. That file holds the calendar's whole history, so the
// reader takes it in chunks as it downloads and keeps only the events of one window.
//
// Every time is the belly's clock: seconds that count the local wall time as if it were
// UTC (see narsil/alarm_schedule.h). The reader turns UTC times and times of a
// VTIMEZONE it has read into that clock with the belly's offset from UTC.
namespace ical {

constexpr size_t kMaxEvents = 200;

struct Event {
    // Belly clock seconds; `end` is exclusive. An all-day event starts at 00:00 of its
    // first day and ends at 00:00 of the day after its last.
    int64_t start = 0;
    int64_t end = 0;
    bool all_day = false;
    std::string summary;
};

struct Result {
    // False when the text was not a calendar, such as an HTML error page.
    bool ok = false;
    // The events that overlap the window, by start, at most kMaxEvents.
    std::vector<Event> events;
};

class Reader {
public:
    // Keeps the events that overlap [from, to), in belly clock seconds.
    // `local_offset_minutes` is the belly's offset from UTC, -300 in Colombia.
    Reader(int64_t from, int64_t to, int local_offset_minutes);

    void Feed(const char* data, size_t size);
    Result Finish();

    // A VTIMEZONE observance: from `start` on, the zone is `offset` seconds from UTC.
    // With `month`, it starts again every year on weekday `weekday` number `nth` of it.
    struct Observance {
        int64_t start = 0;
        int offset = 0;
        int month = 0;
        int nth = 0;
        int weekday = 0;
    };

    // A VEVENT's date or time as written: a day, or a wall time that is UTC, of a
    // VTIMEZONE (`zone`) or floating.
    struct Time {
        bool ok = false;
        bool date_only = false;
        bool utc = false;
        int64_t wall = 0;
        std::string zone;
    };

private:
    struct Instance {
        Event event;
        std::string key;  // UID and start, to drop an instance a RECURRENCE-ID changed.
    };

    struct Pending {
        std::string uid;
        std::string summary;
        std::string status;
        std::string rrule;
        Time start;
        Time end;
        Time recurrence_id;
        int64_t duration = -1;
        std::vector<Time> exdates;
    };

    void ProcessLine(const std::string& line);
    void EndEvent();
    void Expand(const Pending& event, int64_t length);
    void Keep(const std::string& uid, int64_t start, int64_t end, bool all_day,
              const std::string& summary);
    int64_t ToBelly(const Time& time) const;
    int ZoneOffset(const std::string& zone, int64_t wall) const;

    int64_t from_;
    int64_t to_;
    int64_t local_offset_;
    bool calendar_ = false;
    bool line_start_ = true;
    std::string line_;
    std::vector<std::string> components_;
    int skip_depth_ = 0;

    std::string zone_id_;
    std::vector<Observance> zone_rules_;
    Observance observance_;
    std::string observance_rrule_;
    std::map<std::string, std::vector<Observance>> zones_;

    Pending pending_;
    std::vector<Instance> instances_;
    std::set<std::string> changed_;
};

}  // namespace ical

#endif  // NARSIL_ICAL_H_
