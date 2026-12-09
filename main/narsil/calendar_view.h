#ifndef NARSIL_CALENDAR_VIEW_H_
#define NARSIL_CALENDAR_VIEW_H_

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "narsil/ical.h"

// What the calendar tab and the voice show of the downloaded events, without ESP-IDF: the
// days of a month's six-week grid, which calendars have something on each one, a day's
// events in order, and their Spanish wording. Every time is the belly's clock (see
// narsil/alarm_schedule.h).
namespace calendar_view {

constexpr int kGridDays = 42;

struct Date {
    int year = 0;
    int month = 0;
    int day = 0;
};

bool operator==(const Date& a, const Date& b);

// An event of one of the owner's calendars.
struct Item {
    ical::Event event;
    int calendar = 0;
};

Date DateOf(int64_t belly_seconds);
// 00:00 of `date`.
int64_t StartOf(const Date& date);
Date AddDays(const Date& date, int days);
// 0 is Monday.
int Weekday(const Date& date);

// For each day of the grid that starts at `from` (see calendar_feeds::MonthWindow), one bit
// per calendar (1 << calendar) that has an event on it.
std::array<uint8_t, kGridDays> GridMarks(int64_t from, const std::vector<Item>& items);

// The items on `date`: all-day ones first, then by start, then by calendar.
std::vector<Item> OnDay(const Date& date, const std::vector<Item>& items);

// "lunes 8 de diciembre"
std::string DayTitle(const Date& date);
// "Diciembre 2026"
std::string MonthTitle(int year, int month);
// The part of `item` on `date`: "Todo el día", "09:00 - 10:30", "10:00" for an instant,
// "desde 22:00" or "hasta 08:00".
std::string TimeOnDay(const Item& item, const Date& date);

}  // namespace calendar_view

#endif  // NARSIL_CALENDAR_VIEW_H_
