#ifndef NARSIL_ALARM_SCHEDULE_H_
#define NARSIL_ALARM_SCHEDULE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The belly's alarms, without ESP-IDF. Every time is the belly's clock: seconds that
// count the local wall time as if it were UTC, because main/ota.cc adds the server's
// time zone offset to the UTC timestamp and the belly has no TZ. So days, hours and
// weekdays come from plain arithmetic, never from a time zone database.
namespace alarms {

constexpr size_t kMaxAlarms = 8;
constexpr size_t kMaxRequest = 160;
constexpr int64_t kLateGraceSeconds = 10 * 60;

enum class Repeat { kOnce, kDaily, kWeekdays, kWeekends };

struct Alarm {
    int id = 0;
    int hour = 0;
    int minute = 0;
    Repeat repeat = Repeat::kOnce;
    // The next moment it fires, in belly clock seconds.
    int64_t next = 0;
    // Turn the TV on and wait for it before sending the request.
    bool tv = false;
    // The owner's words for what to do, sent to the server when it fires.
    std::string request;
};

// What the model passes to self.alarm.set: either hour and minute or in_minutes.
struct SetRequest {
    int hour = -1;
    int minute = 0;
    int in_minutes = 0;
    // "am", "pm" or "". With "" an hour of 1-12 takes the next of its morning and evening.
    std::string period;
    // "", "hoy"/"today", "mañana"/"tomorrow" or a weekday ("lunes", "monday"...).
    std::string day;
    // "", "once", "daily", "weekdays" or "weekends".
    std::string repeat;
    std::string request;
    bool tv = false;
};

struct AddResult {
    std::string error;
    std::string text;
};

bool ClockKnown(int64_t now);
bool ParseRepeat(const std::string& name, Repeat* repeat);
const char* RepeatName(Repeat repeat);

// Resolves `request` against `now` and appends the alarm to `list`. The answer, in
// Spanish, says when it fires and the belly's time; the error leaves `list` unchanged.
AddResult Add(std::vector<Alarm>& list, const SetRequest& request, int64_t now);

// Removes alarm `id`, or every alarm with `id` 0, and answers in Spanish.
std::string Cancel(std::vector<Alarm>& list, int id);

enum class DueAction { kWait, kFire, kSkip };

struct Due {
    DueAction action = DueAction::kWait;
    // The alarm's next moment after this check; 0 removes it.
    int64_t next = 0;
};

// kFire when `now` reached the alarm and it is at most kLateGraceSeconds late; kSkip
// when it is later than that, such as after the belly was off.
Due CheckDue(const Alarm& alarm, int64_t now);

// What the belly names as the source of a fired request. The server takes text that was not
// heard only with it, and writes "Alarma: " before the request for the model.
inline constexpr char kFireSource[] = "alarm";

// The belly's time and date, then every alarm by its next moment.
std::string ListText(const std::vector<Alarm>& list, int64_t now);

// The alarm that fires first, or nullptr.
const Alarm* Next(const std::vector<Alarm>& list);

// A short line for the touchscreen, such as "Mañana 07:00 · prende la luz".
std::string ShortLabel(const Alarm& alarm, int64_t now);

// One line per alarm, for NVS. Parse skips damaged lines.
std::string Serialize(const std::vector<Alarm>& list);
std::vector<Alarm> Parse(const std::string& text);

}  // namespace alarms

#endif  // NARSIL_ALARM_SCHEDULE_H_
