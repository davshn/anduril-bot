#ifndef NARSIL_CALENDAR_VOICE_H_
#define NARSIL_CALENDAR_VOICE_H_

#include <string>
#include <vector>

#include "narsil/calendar_view.h"

// What Anduril says about a day of the calendar, without ESP-IDF: the day the owner named, read
// on the belly's clock so the model never works out dates, and the answer with its holidays and
// events.
namespace calendar_voice {

// Reads the day as the owner said it, in Spanish, with or without accents: "" or "hoy",
// "mañana", "pasado mañana", "ayer", "anteayer", a weekday ("el lunes" is the next one, today
// included; "el próximo lunes" skips today), "el 8" (the next 8th), "8 de diciembre" (the next
// one, or "8 de diciembre de 2027"), or "2026-12-08". A time of day after it ("en la tarde",
// "por la mañana", "a las 3") is ignored. False when it is none of those, or when a weekday
// does not match the date it comes with ("el martes 14" when the 14th is a Monday).
bool ParseDay(const std::string& text, const calendar_view::Date& today, calendar_view::Date* date);

// "martes 8 de diciembre de 2026. Es festivo: Inmaculada Concepción. Tienes 2 eventos: ..."
// `items` are the downloaded events (any days); `names` are the calendars' names by index.
// Without a named calendar, it says that none is connected; without `events_known`, it says
// only the holidays and that the events are not downloaded. It never calls an unchecked day
// free.
std::string DayAnswer(const calendar_view::Date& date,
                      const std::vector<calendar_view::Item>& items,
                      const std::vector<std::string>& names, bool events_known);

}  // namespace calendar_voice

#endif  // NARSIL_CALENDAR_VOICE_H_
