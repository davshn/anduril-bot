#ifndef NARSIL_SCREEN_SLEEP_H_
#define NARSIL_SCREEN_SLEEP_H_

class Backlight;
class Display;

// Turns the belly's screen dark after CONFIG_NARSIL_SCREEN_SLEEP_MINUTES without use: no touch, no
// conversation, no sound. The head goes dark with it unless it shows lyrics. A touch, the wake
// word, a spoken notification or the head's BOOT button lights both again, and the touch that
// lights the screen reaches no button. LVGL stops redrawing while dark but keeps reading the
// touch. Call once, after the display and its touch are set up.
void StartScreenSleep(Display* display, Backlight* backlight);

// Lights the screens and restarts the countdown. Safe to call from any task.
void ScreenSleepWakeUp();

#endif  // NARSIL_SCREEN_SLEEP_H_
