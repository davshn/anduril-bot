#ifndef NARSIL_ALARMS_H_
#define NARSIL_ALARMS_H_

#include <cstdint>
#include <string>

// Loads the alarms from NVS, offers self.alarm.set, self.alarm.list and self.alarm.cancel,
// and starts the task that fires them on the belly's clock.
void StartAlarms();

struct AlarmPreview {
    // 0 when there is no alarm.
    int id = 0;
    // Such as "Mañana 07:00 · prende la luz".
    std::string label;
};

// The alarm that fires first.
AlarmPreview AlarmsNext();

// Cancels alarm `id` and answers in Spanish.
std::string AlarmsCancel(int id);

#endif  // NARSIL_ALARMS_H_
