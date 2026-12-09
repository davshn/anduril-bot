#ifndef NARSIL_CALENDAR_FEEDS_H_
#define NARSIL_CALENDAR_FEEDS_H_

#include <cstddef>
#include <cstdint>
#include <string>

// The belly's calendars, without ESP-IDF: up to three Google calendars, each read from
// its secret iCal address, with a name and a color for the calendar tab. They are set
// over the USB console (scripts/provision-calendars.ps1) with
//
//   CALENDAR <1-3> <#RRGGBB> <https address> <name>   stores a calendar in a slot
//   CALENDAR <1-3> -                                  erases a slot
//   CALENDAR ?                                        lists the slots, never the addresses
//
// The address is a secret: whoever has it reads the calendar, so it is never printed.
namespace calendar_feeds {

constexpr int kMaxCalendars = 3;
constexpr size_t kMaxUrl = 512;
constexpr size_t kMaxName = 32;

struct Calendar {
    std::string name;
    uint32_t color = 0;  // 0xRRGGBB
    std::string url;
};

enum class CommandKind { kNone, kQuery, kErase, kSet, kInvalid };

struct Command {
    CommandKind kind = CommandKind::kNone;
    int slot = 0;  // 1 to kMaxCalendars, for kErase and kSet
    Calendar calendar;
    std::string error;  // Why a CALENDAR line was refused, for kInvalid
};

// Reads one console line. A line that is not a CALENDAR command is kNone.
Command ParseCommand(const std::string& line);

// An https address of at most kMaxUrl printable characters: a plain host, then a path.
bool ValidUrl(const std::string& url);

// "#RRGGBB", in either case.
bool ParseColor(const std::string& text, uint32_t* color);

// A name of 1 to kMaxName bytes with no control characters.
bool ValidName(const std::string& name);

// The days the tab shows for a month: six weeks from the Monday on or before its first
// day, as [from, to) in belly clock seconds (see narsil/alarm_schedule.h).
void MonthWindow(int year, int month, int64_t* from, int64_t* to);

}  // namespace calendar_feeds

#endif  // NARSIL_CALENDAR_FEEDS_H_
