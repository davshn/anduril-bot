#ifndef NARSIL_BELLY_TABS_H_
#define NARSIL_BELLY_TABS_H_

#include <lvgl.h>

// Tabs on the belly's screen: a rail on the left in landscape, a bar at the bottom in
// portrait, with one icon per tab, Anduril's face as the logo at its start and the voice
// state at its end. What the display built before (the face, chat and status bars) moves
// to a page that stays hidden: the display keeps drawing to it, and the face shows on the
// head instead. The first tab added is home. Talking to Anduril never changes the tab: the
// conversation shows on the strip above every tab.
//
// Every function here must run with the LVGL lock held (DisplayLockGuard), as display
// setup and LVGL event callbacks do. Tabs never set the theme's font: they inherit the
// screen's, which the display rebinds when the assets replace the theme font and free the
// old one.

// The rail takes the palette of the tab on screen.
struct BellyTabPalette {
    lv_color_t rail;
    lv_color_t selected;
    lv_color_t border;
    lv_color_t icon;  // tints A8 icons; full-color icons keep their colors
};

// Called with false when the tab is hidden and true when it is shown.
using BellyTabShown = void (*)(bool shown);

// Moves the screen's current children to the hidden page and adds the rail.
void BellyTabsSetup(lv_obj_t* screen, const lv_image_dsc_t* logo);

// Adds a tab and returns its page, sized to the area beside the rail. The first one is
// shown; later ones stay hidden until selected. Returns nullptr before BellyTabsSetup or
// when the rail is full.
lv_obj_t* BellyTabsAdd(const lv_image_dsc_t* icon, const BellyTabPalette& palette,
                       BellyTabShown on_shown);

void BellyTabsSelect(int index);

#endif  // NARSIL_BELLY_TABS_H_
