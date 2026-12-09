#include "narsil/calendar_view.h"

#include <algorithm>
#include <cstdio>

namespace calendar_view {

namespace {

constexpr int64_t kDay = 24 * 60 * 60;

const char* const kWeekdays[] = {"lunes",   "martes", "miércoles", "jueves",
                                 "viernes", "sábado", "domingo"};
const char* const kMonths[] = {"enero",      "febrero", "marzo",     "abril",
                               "mayo",       "junio",   "julio",     "agosto",
                               "septiembre", "octubre", "noviembre", "diciembre"};

int64_t FloorDiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

int64_t DaysFromCivil(int64_t year, int month, int day) {
    year -= month <= 2;
    int64_t era = (year >= 0 ? year : year - 399) / 400;
    int64_t year_of_era = year - era * 400;
    int64_t day_of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int64_t day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

Date CivilFromDays(int64_t days) {
    days += 719468;
    int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    int64_t day_of_era = days - era * 146097;
    int64_t year_of_era =
        (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    int64_t day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    int64_t shifted_month = (5 * day_of_year + 2) / 153;
    Date date;
    date.day = static_cast<int>(day_of_year - (153 * shifted_month + 2) / 5 + 1);
    date.month = static_cast<int>(shifted_month < 10 ? shifted_month + 3 : shifted_month - 9);
    date.year = static_cast<int>(year_of_era + era * 400 + (date.month <= 2));
    return date;
}

bool Overlaps(const ical::Event& event, int64_t from, int64_t to) {
    if (event.end <= event.start) {
        return event.start >= from && event.start < to;
    }
    return event.start < to && event.end > from;
}

std::string Clock(int64_t belly_seconds) {
    int64_t of_day = belly_seconds - FloorDiv(belly_seconds, kDay) * kDay;
    char text[8];
    std::snprintf(text, sizeof(text), "%02d:%02d", static_cast<int>(of_day / 3600),
                  static_cast<int>(of_day / 60 % 60));
    return text;
}

}  // namespace

bool operator==(const Date& a, const Date& b) {
    return a.year == b.year && a.month == b.month && a.day == b.day;
}

Date DateOf(int64_t belly_seconds) { return CivilFromDays(FloorDiv(belly_seconds, kDay)); }

int64_t StartOf(const Date& date) { return DaysFromCivil(date.year, date.month, date.day) * kDay; }

Date AddDays(const Date& date, int days) {
    return CivilFromDays(DaysFromCivil(date.year, date.month, date.day) + days);
}

int Weekday(const Date& date) {
    int64_t days = DaysFromCivil(date.year, date.month, date.day);
    // Day 0 of the Unix epoch was a Thursday.
    return static_cast<int>(((days + 3) % 7 + 7) % 7);
}

std::array<uint8_t, kGridDays> GridMarks(int64_t from, const std::vector<Item>& items) {
    std::array<uint8_t, kGridDays> marks{};
    int64_t to = from + kGridDays * kDay;
    for (const auto& item : items) {
        const ical::Event& event = item.event;
        if (item.calendar < 0 || item.calendar >= 8 || !Overlaps(event, from, to)) {
            continue;
        }
        int64_t first = FloorDiv(std::max(event.start, from) - from, kDay);
        int64_t last = first;
        if (event.end > event.start) {
            last = FloorDiv(std::min(event.end, to) - from - 1, kDay);
        }
        for (int64_t day = first; day <= last && day < kGridDays; day++) {
            marks[day] |= static_cast<uint8_t>(1u << item.calendar);
        }
    }
    return marks;
}

std::vector<Item> OnDay(const Date& date, const std::vector<Item>& items) {
    int64_t from = StartOf(date);
    std::vector<Item> day;
    for (const auto& item : items) {
        if (Overlaps(item.event, from, from + kDay)) {
            day.push_back(item);
        }
    }
    std::stable_sort(day.begin(), day.end(), [](const Item& a, const Item& b) {
        if (a.event.all_day != b.event.all_day) {
            return a.event.all_day;
        }
        if (a.event.start != b.event.start) {
            return a.event.start < b.event.start;
        }
        return a.calendar < b.calendar;
    });
    return day;
}

std::string DayTitle(const Date& date) {
    return std::string(kWeekdays[Weekday(date)]) + " " + std::to_string(date.day) + " de " +
           kMonths[(date.month + 11) % 12];
}

std::string MonthTitle(int year, int month) {
    std::string name = kMonths[(month + 11) % 12];
    name[0] = static_cast<char>(name[0] - 'a' + 'A');
    return name + " " + std::to_string(year);
}

std::string TimeOnDay(const Item& item, const Date& date) {
    const ical::Event& event = item.event;
    int64_t from = StartOf(date);
    int64_t to = from + kDay;
    if (event.all_day || (event.start <= from && event.end >= to)) {
        return "Todo el día";
    }
    if (event.end <= event.start) {
        return Clock(event.start);
    }
    if (event.start < from) {
        return "hasta " + Clock(event.end);
    }
    if (event.end > to) {
        return "desde " + Clock(event.start);
    }
    return Clock(event.start) + " - " + Clock(event.end);
}

}  // namespace calendar_view
