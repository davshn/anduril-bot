#ifndef NARSIL_BELLY_TABS_H_
#define NARSIL_BELLY_TABS_H_

#include <lvgl.h>

// A tab bar at the bottom of the belly's screen. Tab 0 holds everything the display
// built before (the face, chat and status bars), so it can be replaced or dropped
// without touching the display code. More tabs are added with BellyTabsAdd. The belly
// goes back to tab 0 when the device starts listening or speaking.
//
// Every function here must run with the LVGL lock held (DisplayLockGuard), as display
// setup and LVGL event callbacks do.

// Colors only: tabs never set a font. They inherit the screen's, which the display rebinds
// when the assets replace the theme font and free the old one; a font set here would be
// left pointing at freed memory.
struct BellyTabStyle {
    lv_color_t background;
    lv_color_t text;
    lv_color_t selected;
    lv_color_t border;
};

// Called with false when the tab is hidden and true when it is shown.
using BellyTabShown = void (*)(bool shown);

// Moves the screen's current children into tab 0, titled `main_title`, and adds the bar.
void BellyTabsSetup(lv_obj_t* screen, const char* main_title, const BellyTabStyle& style);

// Adds a tab and returns its page, sized to the area above the bar and hidden until
// selected. Returns nullptr before BellyTabsSetup or when the bar is full.
lv_obj_t* BellyTabsAdd(const char* title, BellyTabShown on_shown);

void BellyTabsSelect(int index);

#endif  // NARSIL_BELLY_TABS_H_
