#include "narsil/ical.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace ical {

namespace {

constexpr int64_t kDay = 24 * 60 * 60;
// A longer unfolded line keeps only its start, such as a long DESCRIPTION.
constexpr size_t kMaxLine = 2048;
// How many periods a rule may walk through from where the window starts.
constexpr int kMaxPeriods = 5000;

// Howard Hinnant's days_from_civil: days since 1970-01-01.
int64_t DaysFromCivil(int64_t year, int month, int day) {
    int64_t y = year - (month <= 2 ? 1 : 0);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t mp = month > 2 ? month - 3 : month + 9;
    int64_t doy = (153 * mp + 2) / 5 + day - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// Howard Hinnant's civil_from_days.
void CivilFromDays(int64_t days, int64_t* year, int* month, int* day) {
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp < 10 ? mp + 3 : mp - 9;
    *year = yoe + era * 400 + (m <= 2 ? 1 : 0);
    *month = static_cast<int>(m);
    *day = static_cast<int>(d);
}

int64_t FloorDiv(int64_t a, int64_t b) { return a >= 0 ? a / b : (a - b + 1) / b; }

// 0 is Sunday; day 0 (1970-01-01) was a Thursday.
int Weekday(int64_t days) { return static_cast<int>(((days % 7) + 7 + 4) % 7); }

int DaysInMonth(int64_t year, int month) {
    return static_cast<int>(
        DaysFromCivil(month == 12 ? year + 1 : year, month == 12 ? 1 : month + 1, 1) -
        DaysFromCivil(year, month, 1));
}

// The day of weekday `weekday` number `nth` of the month, counting from its end when
// `nth` is negative; -1 when the month has no such day.
int64_t NthWeekday(int64_t year, int month, int nth, int weekday) {
    int64_t first = DaysFromCivil(year, month, 1);
    int64_t last = first + DaysInMonth(year, month) - 1;
    int64_t day = nth > 0 ? first + (weekday - Weekday(first) + 7) % 7 + (nth - 1) * 7
                          : last - (Weekday(last) - weekday + 7) % 7 - (-nth - 1) * 7;
    return day >= first && day <= last ? day : -1;
}

std::string Upper(std::string text) {
    for (char& c : text)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

bool Digits(const std::string& text, size_t at, size_t count, int* value) {
    if (at + count > text.size())
        return false;
    int result = 0;
    for (size_t i = at; i < at + count; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(text[i])))
            return false;
        result = result * 10 + (text[i] - '0');
    }
    *value = result;
    return true;
}

// "20261208" or "20261208T150000", with a final "Z" for UTC.
Reader::Time ParseTime(const std::string& value, const std::string& zone) {
    Reader::Time time;
    int year = 0, month = 0, day = 0;
    if (!Digits(value, 0, 4, &year) || !Digits(value, 4, 2, &month) || !Digits(value, 6, 2, &day) ||
        month < 1 || month > 12 || day < 1 || day > DaysInMonth(year, month)) {
        return time;
    }
    int64_t days = DaysFromCivil(year, month, day);
    if (value.size() == 8) {
        time.ok = true;
        time.date_only = true;
        time.wall = days * kDay;
        return time;
    }
    int hour = 0, minute = 0, second = 0;
    if (value.size() < 15 || value[8] != 'T' || !Digits(value, 9, 2, &hour) ||
        !Digits(value, 11, 2, &minute) || !Digits(value, 13, 2, &second) || hour > 23 ||
        minute > 59 || second > 60) {
        return time;
    }
    time.ok = true;
    time.utc = value.size() > 15 && value[15] == 'Z';
    time.wall = days * kDay + hour * 3600 + minute * 60 + second;
    time.zone = time.utc ? "" : zone;
    return time;
}

// "-0500" or "+0530" as seconds.
bool ParseOffset(const std::string& value, int* seconds) {
    int hours = 0, minutes = 0;
    if (value.size() < 5 || (value[0] != '+' && value[0] != '-') || !Digits(value, 1, 2, &hours) ||
        !Digits(value, 3, 2, &minutes)) {
        return false;
    }
    *seconds = (value[0] == '-' ? -1 : 1) * (hours * 3600 + minutes * 60);
    return true;
}

// "P1D", "PT1H30M" or "P1W" as seconds; -1 when it is not one.
int64_t ParseDuration(const std::string& value) {
    size_t at = 0;
    int sign = 1;
    if (at < value.size() && (value[at] == '+' || value[at] == '-'))
        sign = value[at++] == '-' ? -1 : 1;
    if (at >= value.size() || value[at++] != 'P')
        return -1;
    int64_t total = 0;
    int64_t number = 0;
    bool digits = false;
    for (; at < value.size(); ++at) {
        char c = value[at];
        if (std::isdigit(static_cast<unsigned char>(c))) {
            number = number * 10 + (c - '0');
            digits = true;
            continue;
        }
        if (c == 'T')
            continue;
        if (!digits)
            return -1;
        int64_t unit = c == 'W'   ? 7 * kDay
                       : c == 'D' ? kDay
                       : c == 'H' ? 3600
                       : c == 'M' ? 60
                       : c == 'S' ? 1
                                  : 0;
        if (unit == 0)
            return -1;
        total += number * unit;
        number = 0;
        digits = false;
    }
    return digits ? -1 : sign * total;
}

// "\," "\;" "\\" and "\n" back to their characters; a line break becomes a space.
std::string Unescape(const std::string& value) {
    std::string text;
    text.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            char next = value[++i];
            text += next == 'n' || next == 'N' ? ' ' : next;
        } else {
            text += value[i];
        }
    }
    return text;
}

std::vector<std::string> Split(const std::string& text, char separator) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(separator, start);
        if (end == std::string::npos)
            end = text.size();
        parts.push_back(text.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

int WeekdayCode(const std::string& code) {
    static const char* const kCodes[] = {"SU", "MO", "TU", "WE", "TH", "FR", "SA"};
    for (int i = 0; i < 7; ++i) {
        if (code == kCodes[i])
            return i;
    }
    return -1;
}

struct ByDay {
    int nth = 0;  // 0 is every one of that weekday.
    int weekday = 0;
};

bool ParseByDay(const std::string& item, ByDay* by_day) {
    if (item.size() < 2)
        return false;
    by_day->weekday = WeekdayCode(item.substr(item.size() - 2));
    by_day->nth = item.size() > 2 ? std::atoi(item.substr(0, item.size() - 2).c_str()) : 0;
    return by_day->weekday >= 0 && by_day->nth >= -5 && by_day->nth <= 5;
}

enum class Freq { kNone, kDaily, kWeekly, kMonthly, kYearly };

struct Recur {
    Freq freq = Freq::kNone;
    int interval = 1;
    int count = 0;
    std::string until;
    std::vector<ByDay> by_day;
    std::vector<int> by_month_day;
    std::vector<int> by_month;
};

Recur ParseRecur(const std::string& rule) {
    Recur recur;
    for (const std::string& part : Split(rule, ';')) {
        size_t equals = part.find('=');
        if (equals == std::string::npos)
            continue;
        std::string name = Upper(part.substr(0, equals));
        std::string value = part.substr(equals + 1);
        if (name == "FREQ") {
            value = Upper(value);
            recur.freq = value == "DAILY"     ? Freq::kDaily
                         : value == "WEEKLY"  ? Freq::kWeekly
                         : value == "MONTHLY" ? Freq::kMonthly
                         : value == "YEARLY"  ? Freq::kYearly
                                              : Freq::kNone;
        } else if (name == "INTERVAL") {
            recur.interval = std::max(1, std::atoi(value.c_str()));
        } else if (name == "COUNT") {
            recur.count = std::max(0, std::atoi(value.c_str()));
        } else if (name == "UNTIL") {
            recur.until = value;
        } else if (name == "BYDAY") {
            for (const std::string& item : Split(Upper(value), ',')) {
                ByDay by_day;
                if (ParseByDay(item, &by_day))
                    recur.by_day.push_back(by_day);
            }
        } else if (name == "BYMONTHDAY") {
            for (const std::string& item : Split(value, ',')) {
                int day = std::atoi(item.c_str());
                if (day != 0 && day >= -31 && day <= 31)
                    recur.by_month_day.push_back(day);
            }
        } else if (name == "BYMONTH") {
            for (const std::string& item : Split(value, ',')) {
                int month = std::atoi(item.c_str());
                if (month >= 1 && month <= 12)
                    recur.by_month.push_back(month);
            }
        }
    }
    return recur;
}

// The days of one month that match the rule, or the start's day when it names none.
void MonthDays(const Recur& recur, int64_t year, int month, int start_day,
               std::vector<int64_t>* days) {
    int length = DaysInMonth(year, month);
    int64_t first = DaysFromCivil(year, month, 1);
    if (!recur.by_day.empty()) {
        for (const ByDay& by_day : recur.by_day) {
            if (by_day.nth != 0) {
                int64_t day = NthWeekday(year, month, by_day.nth, by_day.weekday);
                if (day >= 0)
                    days->push_back(day);
                continue;
            }
            for (int64_t day = NthWeekday(year, month, 1, by_day.weekday); day < first + length;
                 day += 7) {
                days->push_back(day);
            }
        }
    } else if (!recur.by_month_day.empty()) {
        for (int month_day : recur.by_month_day) {
            int day = month_day > 0 ? month_day : length + month_day + 1;
            if (day >= 1 && day <= length)
                days->push_back(first + day - 1);
        }
    } else if (start_day <= length) {
        days->push_back(first + start_day - 1);
    }
}

}  // namespace

Reader::Reader(int64_t from, int64_t to, int local_offset_minutes)
    : from_(from), to_(to), local_offset_(static_cast<int64_t>(local_offset_minutes) * 60) {}

void Reader::Feed(const char* data, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        char c = data[i];
        if (c == '\r')
            continue;
        if (c == '\n') {
            line_start_ = true;
            continue;
        }
        if (line_start_) {
            line_start_ = false;
            if (c == ' ' || c == '\t')
                continue;  // A folded line goes on.
            if (!line_.empty())
                ProcessLine(line_);
            line_.clear();
        }
        if (line_.size() < kMaxLine)
            line_ += c;
    }
}

Result Reader::Finish() {
    if (!line_.empty())
        ProcessLine(line_);
    line_.clear();

    Result result;
    result.ok = calendar_;
    for (Instance& instance : instances_) {
        if (changed_.count(instance.key) == 0)
            result.events.push_back(std::move(instance.event));
    }
    instances_.clear();
    std::stable_sort(result.events.begin(), result.events.end(),
                     [](const Event& a, const Event& b) {
                         return a.start != b.start ? a.start < b.start : a.summary < b.summary;
                     });
    if (result.events.size() > kMaxEvents)
        result.events.resize(kMaxEvents);
    return result;
}

void Reader::ProcessLine(const std::string& line) {
    // NAME;PARAM=VALUE;PARAM="a:b":VALUE. The value starts at the first colon outside quotes.
    size_t colon = std::string::npos;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '"')
            quoted = !quoted;
        if (line[i] == ':' && !quoted) {
            colon = i;
            break;
        }
    }
    if (colon == std::string::npos)
        return;
    std::vector<std::string> head = Split(line.substr(0, colon), ';');
    std::string name = Upper(head[0]);
    std::string value = line.substr(colon + 1);
    std::string zone;
    for (size_t i = 1; i < head.size(); ++i) {
        if (Upper(head[i].substr(0, 5)) == "TZID=") {
            zone = head[i].substr(5);
            if (zone.size() >= 2 && zone.front() == '"' && zone.back() == '"') {
                zone = zone.substr(1, zone.size() - 2);
            }
        }
    }

    const std::string inside = components_.empty() ? "" : components_.back();
    if (name == "BEGIN") {
        std::string component = Upper(value);
        if (skip_depth_ > 0) {
            ++skip_depth_;
        } else if (component == "VCALENDAR" && inside.empty()) {
            calendar_ = true;
            components_.push_back(component);
        } else if ((component == "VEVENT" || component == "VTIMEZONE") && inside == "VCALENDAR") {
            components_.push_back(component);
            pending_ = Pending();
            zone_id_.clear();
            zone_rules_.clear();
        } else if ((component == "STANDARD" || component == "DAYLIGHT") && inside == "VTIMEZONE") {
            components_.push_back(component);
            observance_ = Observance();
            observance_rrule_.clear();
        } else {
            skip_depth_ = 1;  // VALARM and the like: their properties are not the event's.
        }
        return;
    }
    if (name == "END") {
        if (skip_depth_ > 0) {
            --skip_depth_;
            return;
        }
        if (inside.empty())
            return;
        if (inside == "VEVENT") {
            EndEvent();
        } else if (inside == "VTIMEZONE") {
            if (!zone_id_.empty())
                zones_[zone_id_] = zone_rules_;
        } else if (inside == "STANDARD" || inside == "DAYLIGHT") {
            Recur recur = ParseRecur(observance_rrule_);
            if (recur.freq == Freq::kYearly && recur.by_month.size() == 1 &&
                recur.by_day.size() == 1) {
                observance_.month = recur.by_month[0];
                observance_.nth = recur.by_day[0].nth;
                observance_.weekday = recur.by_day[0].weekday;
            }
            zone_rules_.push_back(observance_);
        }
        components_.pop_back();
        return;
    }
    if (skip_depth_ > 0)
        return;

    if (inside == "VEVENT") {
        if (name == "UID") {
            pending_.uid = value;
        } else if (name == "SUMMARY") {
            pending_.summary = Unescape(value);
        } else if (name == "STATUS") {
            pending_.status = Upper(value);
        } else if (name == "RRULE") {
            pending_.rrule = value;
        } else if (name == "DTSTART") {
            pending_.start = ParseTime(value, zone);
        } else if (name == "DTEND") {
            pending_.end = ParseTime(value, zone);
        } else if (name == "DURATION") {
            pending_.duration = ParseDuration(value);
        } else if (name == "RECURRENCE-ID") {
            pending_.recurrence_id = ParseTime(value, zone);
        } else if (name == "EXDATE") {
            for (const std::string& item : Split(value, ',')) {
                Time time = ParseTime(item, zone);
                if (time.ok)
                    pending_.exdates.push_back(time);
            }
        }
    } else if (inside == "VTIMEZONE") {
        if (name == "TZID")
            zone_id_ = value;
    } else if (inside == "STANDARD" || inside == "DAYLIGHT") {
        if (name == "DTSTART") {
            Time time = ParseTime(value, "");
            if (time.ok)
                observance_.start = time.wall;
        } else if (name == "TZOFFSETTO") {
            ParseOffset(value, &observance_.offset);
        } else if (name == "RRULE") {
            observance_rrule_ = value;
        }
    }
}

int Reader::ZoneOffset(const std::string& zone, int64_t wall) const {
    auto found = zones_.find(zone);
    if (found == zones_.end() || found->second.empty())
        return 0;
    int64_t year = 0;
    int month = 0, day = 0;
    CivilFromDays(FloorDiv(wall, kDay), &year, &month, &day);

    // The observance that began last, at or before `wall`.
    const Observance* current = nullptr;
    int64_t current_onset = 0;
    const Observance* earliest = &found->second.front();
    for (const Observance& rule : found->second) {
        if (rule.start < earliest->start)
            earliest = &rule;
        int64_t time_of_day = rule.start - FloorDiv(rule.start, kDay) * kDay;
        for (int64_t onset_year = year - 1; onset_year <= year; ++onset_year) {
            int64_t onset = rule.start;
            if (rule.month != 0) {
                int64_t onset_day = NthWeekday(onset_year, rule.month, rule.nth, rule.weekday);
                if (onset_day < 0)
                    continue;
                onset = onset_day * kDay + time_of_day;
                if (onset < rule.start)
                    continue;
            }
            if (onset <= wall && (current == nullptr || onset > current_onset)) {
                current = &rule;
                current_onset = onset;
            }
        }
    }
    return (current != nullptr ? current : earliest)->offset;
}

int64_t Reader::ToBelly(const Time& time) const {
    if (time.date_only)
        return time.wall;
    if (time.utc)
        return time.wall + local_offset_;
    if (!time.zone.empty() && zones_.count(time.zone) != 0) {
        return time.wall - ZoneOffset(time.zone, time.wall) + local_offset_;
    }
    return time.wall;  // Floating, or a zone the file did not describe: the belly's time.
}

void Reader::EndEvent() {
    Pending event = std::move(pending_);
    pending_ = Pending();
    if (!event.start.ok)
        return;
    bool cancelled = event.status == "CANCELLED";
    if (event.recurrence_id.ok) {
        changed_.insert(event.uid + "@" + std::to_string(ToBelly(event.recurrence_id)));
        event.rrule.clear();  // A changed instance is a single event.
    }
    if (cancelled)
        return;

    int64_t start = ToBelly(event.start);
    int64_t length = 0;
    if (event.end.ok) {
        length = std::max<int64_t>(0, ToBelly(event.end) - start);
    } else if (event.duration >= 0) {
        length = event.duration;
    } else if (event.start.date_only) {
        length = kDay;
    }

    if (ParseRecur(event.rrule).freq == Freq::kNone) {
        Keep(event.recurrence_id.ok ? std::string() : event.uid, start, start + length,
             event.start.date_only, event.summary);
        return;
    }
    Expand(event, length);
}

void Reader::Expand(const Pending& event, int64_t length) {
    Recur recur = ParseRecur(event.rrule);
    const int64_t first = event.start.wall;
    const int64_t first_day = FloorDiv(first, kDay);
    const int64_t time_of_day = first - first_day * kDay;
    int64_t first_year = 0;
    int first_month = 0, first_month_day = 0;
    CivilFromDays(first_day, &first_year, &first_month, &first_month_day);
    const int first_weekday = Weekday(first_day);
    const int64_t week0 = first_day - (first_weekday + 6) % 7;  // Weeks start on Monday.

    bool has_until = false;
    int64_t until = 0;
    if (!recur.until.empty()) {
        Time time = ParseTime(recur.until, event.start.zone);
        if (time.ok) {
            has_until = true;
            until = time.date_only ? time.wall + kDay - 1 : ToBelly(time);
        }
    }

    std::set<int64_t> excluded;
    for (const Time& time : event.exdates)
        excluded.insert(ToBelly(time));

    // Without COUNT, the walk may start shortly before the window instead of at the
    // first occurrence. One period of margin covers the zone offsets.
    int64_t period = 0;
    if (recur.count == 0) {
        int64_t window_day = FloorDiv(from_ - length, kDay) - 2;
        int64_t skip = 0;
        switch (recur.freq) {
            case Freq::kDaily:
                skip = FloorDiv(window_day - first_day, recur.interval);
                break;
            case Freq::kWeekly:
                skip = FloorDiv(window_day - week0, 7LL * recur.interval);
                break;
            case Freq::kMonthly:
            case Freq::kYearly: {
                int64_t year = 0;
                int month = 0, day = 0;
                CivilFromDays(window_day, &year, &month, &day);
                int64_t months = (year - first_year) * 12 + (month - first_month);
                skip =
                    FloorDiv(recur.freq == Freq::kMonthly ? months : months / 12, recur.interval);
                break;
            }
            case Freq::kNone:
                break;
        }
        period = std::max<int64_t>(0, skip - 1);
    }

    int generated = 0;
    std::vector<int64_t> days;
    for (int walked = 0; walked < kMaxPeriods; ++walked, ++period) {
        days.clear();
        switch (recur.freq) {
            case Freq::kDaily: {
                int64_t day = first_day + period * recur.interval;
                bool allowed = recur.by_day.empty();
                for (const ByDay& by_day : recur.by_day)
                    allowed = allowed || by_day.weekday == Weekday(day);
                if (allowed)
                    days.push_back(day);
                break;
            }
            case Freq::kWeekly: {
                int64_t week = week0 + period * 7 * recur.interval;
                if (recur.by_day.empty()) {
                    days.push_back(week + (first_weekday + 6) % 7);
                }
                for (const ByDay& by_day : recur.by_day)
                    days.push_back(week + (by_day.weekday + 6) % 7);
                break;
            }
            case Freq::kMonthly: {
                int64_t index = first_year * 12 + (first_month - 1) + period * recur.interval;
                MonthDays(recur, FloorDiv(index, 12),
                          static_cast<int>(index - FloorDiv(index, 12) * 12) + 1, first_month_day,
                          &days);
                break;
            }
            case Freq::kYearly: {
                int64_t year = first_year + period * recur.interval;
                std::vector<int> months =
                    recur.by_month.empty() ? std::vector<int>{first_month} : recur.by_month;
                for (int month : months)
                    MonthDays(recur, year, month, first_month_day, &days);
                break;
            }
            case Freq::kNone:
                return;
        }
        std::sort(days.begin(), days.end());
        days.erase(std::unique(days.begin(), days.end()), days.end());

        bool past_window = true;
        for (int64_t day : days) {
            int64_t wall = day * kDay + time_of_day;
            if (wall < first)
                continue;
            Time time = event.start;
            time.wall = wall;
            int64_t start = ToBelly(time);
            if (has_until && start > until)
                return;
            if (start >= to_)
                continue;
            past_window = false;
            ++generated;
            if (excluded.count(start) == 0) {
                Keep(event.uid, start, start + length, event.start.date_only, event.summary);
            }
            if (recur.count != 0 && generated >= recur.count)
                return;
        }
        // Periods only move forward: once every day of one is past the window, stop.
        if (past_window && !days.empty() && days.front() * kDay + time_of_day >= first)
            return;
    }
}

void Reader::Keep(const std::string& uid, int64_t start, int64_t end, bool all_day,
                  const std::string& summary) {
    bool overlaps = start < to_ && (end > from_ || (end == start && start >= from_));
    if (!overlaps)
        return;
    Instance instance;
    instance.event.start = start;
    instance.event.end = end;
    instance.event.all_day = all_day;
    instance.event.summary = summary;
    instance.key = uid.empty() ? std::string() : uid + "@" + std::to_string(start);
    instances_.push_back(std::move(instance));

    // Keep the earliest ones when a window holds too many, so memory stays bounded.
    if (instances_.size() > 2 * kMaxEvents) {
        std::stable_sort(
            instances_.begin(), instances_.end(),
            [](const Instance& a, const Instance& b) { return a.event.start < b.event.start; });
        instances_.resize(kMaxEvents);
    }
}

}  // namespace ical
