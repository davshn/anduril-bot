#ifndef NARSIL_ALARM_CHIP_H_
#define NARSIL_ALARM_CHIP_H_

#include <lvgl.h>

// A button in the conversation strip with the next alarm, hidden when there is none. A tap
// shows the alarm and offers to cancel it. Runs with the LVGL lock held.
void AlarmChipCreate(lv_obj_t* strip);

#endif  // NARSIL_ALARM_CHIP_H_
