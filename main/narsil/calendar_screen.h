#ifndef NARSIL_CALENDAR_SCREEN_H_
#define NARSIL_CALENDAR_SCREEN_H_

#include <lvgl.h>

// The calendar tab, in the home screen's card style below the conversation strip: the month as
// six weeks from Monday, with Colombia's holidays in red, today ringed and a dot of each calendar
// that has something on a day; touching a day lists its holidays and events beside the month.
// It draws the calendar client's snapshots and queues month requests; it never waits on the
// network. Both functions run with the LVGL lock held.
void CalendarScreenCreate(lv_obj_t* page);
void CalendarScreenShown(bool shown);

#endif  // NARSIL_CALENDAR_SCREEN_H_
