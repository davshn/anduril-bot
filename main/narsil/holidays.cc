#include "narsil/holidays.h"

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace holidays {

namespace {

enum class Rule {
    kFixed,       // Keeps its date.
    kNextMonday,  // Moves to the next Monday unless it is one.
    kEaster,      // Easter Sunday plus `offset` days.
};

struct Entry {
    Rule rule;
    int month;  // For kFixed and kNextMonday.
    int day;    // For kFixed and kNextMonday; for kEaster, the offset from Easter Sunday.
    const char* name;
};

// In the order of their usual dates, so two holidays on one day keep this order.
// The Easter offsets already land on Monday: Ascensión (Thursday, +39), Corpus
// Christi (Thursday, +60) and Sagrado Corazón (Friday, +68) move to the Monday after.
constexpr Entry kEntries[] = {
    {Rule::kFixed, 1, 1, "Año Nuevo"},
    {Rule::kNextMonday, 1, 6, "Día de los Reyes Magos"},
    {Rule::kNextMonday, 3, 19, "Día de San José"},
    {Rule::kEaster, 0, -3, "Jueves Santo"},
    {Rule::kEaster, 0, -2, "Viernes Santo"},
    {Rule::kFixed, 5, 1, "Día del Trabajo"},
    {Rule::kEaster, 0, 43, "Ascensión del Señor"},
    {Rule::kEaster, 0, 64, "Corpus Christi"},
    {Rule::kEaster, 0, 71, "Sagrado Corazón de Jesús"},
    {Rule::kNextMonday, 6, 29, "San Pedro y San Pablo"},
    {Rule::kFixed, 7, 20, "Día de la Independencia"},
    {Rule::kFixed, 8, 7, "Batalla de Boyacá"},
    {Rule::kNextMonday, 8, 15, "Asunción de la Virgen"},
    {Rule::kNextMonday, 10, 12, "Día de la Raza"},
    {Rule::kNextMonday, 11, 1, "Todos los Santos"},
    {Rule::kNextMonday, 11, 11, "Independencia de Cartagena"},
    {Rule::kFixed, 12, 8, "Inmaculada Concepción"},
    {Rule::kFixed, 12, 25, "Navidad"},
};

// Howard Hinnant's days_from_civil: days since 1970-01-01.
int64_t DaysFromCivil(int year, int month, int day) {
    int64_t y = year - (month <= 2 ? 1 : 0);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t mp = month > 2 ? month - 3 : month + 9;
    int64_t doy = (153 * mp + 2) / 5 + day - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

// Howard Hinnant's civil_from_days.
void CivilFromDays(int64_t days, int* year, int* month, int* day) {
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp < 10 ? mp + 3 : mp - 9;
    *year = static_cast<int>(yoe + era * 400 + (m <= 2 ? 1 : 0));
    *month = static_cast<int>(m);
    *day = static_cast<int>(d);
}

// 0 is Sunday, 1 Monday; day 0 (1970-01-01) was a Thursday.
int Weekday(int64_t days) { return static_cast<int>(((days % 7) + 7 + 4) % 7); }

int64_t NextMonday(int64_t days) { return days + (8 - Weekday(days)) % 7; }

}  // namespace

// The anonymous Gregorian algorithm (Meeus/Jones/Butcher).
void Easter(int year, int* month, int* day) {
    int a = year % 19;
    int b = year / 100;
    int c = year % 100;
    int d = b / 4;
    int e = b % 4;
    int f = (b + 8) / 25;
    int g = (b - f + 1) / 3;
    int h = (19 * a + b - d - g + 15) % 30;
    int i = c / 4;
    int k = c % 4;
    int l = (32 + 2 * e + 2 * i - h - k) % 7;
    int m = (a + 11 * h + 22 * l) / 451;
    *month = (h + l - 7 * m + 114) / 31;
    *day = (h + l - 7 * m + 114) % 31 + 1;
}

std::vector<Holiday> ForYear(int year) {
    std::vector<Holiday> list;
    if (year < kFirstYear || year > kLastYear) {
        return list;
    }
    int easter_month = 0;
    int easter_day = 0;
    Easter(year, &easter_month, &easter_day);
    const int64_t easter = DaysFromCivil(year, easter_month, easter_day);

    list.reserve(std::size(kEntries));
    for (const Entry& entry : kEntries) {
        int64_t days = 0;
        switch (entry.rule) {
            case Rule::kFixed:
                days = DaysFromCivil(year, entry.month, entry.day);
                break;
            case Rule::kNextMonday:
                days = NextMonday(DaysFromCivil(year, entry.month, entry.day));
                break;
            case Rule::kEaster:
                days = easter + entry.day;
                break;
        }
        Holiday holiday;
        int holiday_year = 0;
        CivilFromDays(days, &holiday_year, &holiday.month, &holiday.day);
        holiday.name = entry.name;
        list.push_back(holiday);
    }
    std::stable_sort(list.begin(), list.end(), [](const Holiday& a, const Holiday& b) {
        return a.month != b.month ? a.month < b.month : a.day < b.day;
    });
    return list;
}

std::vector<const char*> On(int year, int month, int day) {
    std::vector<const char*> names;
    for (const Holiday& holiday : ForYear(year)) {
        if (holiday.month == month && holiday.day == day) {
            names.push_back(holiday.name);
        }
    }
    return names;
}

}  // namespace holidays
