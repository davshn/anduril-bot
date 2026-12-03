#include "screen_sleep.h"

#include <esp_log.h>
#include <lvgl.h>

#include <atomic>

#include "application.h"
#include "backlight.h"
#include "display/display.h"
#include "power_save_timer.h"
#ifdef CONFIG_NARSIL_HEAD_LINK
#include "head_link.h"
#endif

#define TAG "ScreenSleep"

namespace {

PowerSaveTimer* timer = nullptr;
Display* display = nullptr;
Backlight* backlight = nullptr;
std::atomic<bool> dark{false};
// A clear object over the whole screen, its last child, while it is dark: it takes the touch that
// lights the screen and goes away once the finger lifts, so that touch presses nothing under it.
// Display lock only.
lv_obj_t* catcher = nullptr;

void OnCatcherEvent(lv_event_t* event) {
    const lv_event_code_t code = lv_event_get_code(event);
    if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && !dark.load() &&
        catcher != nullptr) {
        lv_obj_delete_async(catcher);
        catcher = nullptr;
    }
}

void OnTouch(lv_event_t*) { ScreenSleepWakeUp(); }

// Main task only.
void Apply(bool to_dark) {
    if (to_dark == dark.load()) {
        return;
    }
    dark.store(to_dark);
    ESP_LOGI(TAG, "Screens %s", to_dark ? "off" : "on");
    if (to_dark) {
        backlight->SetBrightness(0);
    }
    {
        DisplayLockGuard lock(display);
        lv_display_t* lv_display = lv_display_get_default();
        if (to_dark) {
            if (catcher == nullptr) {
                lv_obj_t* screen = lv_screen_active();
                catcher = lv_obj_create(screen);
                lv_obj_remove_style_all(catcher);
                lv_obj_add_flag(catcher, LV_OBJ_FLAG_FLOATING);
                lv_obj_set_pos(catcher, -lv_obj_get_style_pad_left(screen, LV_PART_MAIN),
                               -lv_obj_get_style_pad_top(screen, LV_PART_MAIN));
                lv_obj_set_size(catcher, lv_display_get_horizontal_resolution(lv_display),
                                lv_display_get_vertical_resolution(lv_display));
                lv_obj_add_flag(catcher, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(catcher, OnCatcherEvent, LV_EVENT_ALL, nullptr);
            }
            lv_obj_move_foreground(catcher);
            lv_display_enable_invalidation(lv_display, false);
        } else {
            lv_display_enable_invalidation(lv_display, true);
            lv_obj_invalidate(lv_screen_active());
            if (catcher != nullptr && !lv_obj_has_state(catcher, LV_STATE_PRESSED)) {
                lv_obj_delete(catcher);
                catcher = nullptr;
            }
        }
    }
    if (!to_dark) {
        backlight->RestoreBrightness();
    }
#ifdef CONFIG_NARSIL_HEAD_LINK
    HeadLinkSetScreen(!to_dark);
#endif
}

}  // namespace

void StartScreenSleep(Display* screen, Backlight* light) {
    if (timer != nullptr || screen == nullptr || light == nullptr) {
        return;
    }
    display = screen;
    backlight = light;
    {
        DisplayLockGuard lock(display);
        for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr;
             indev = lv_indev_get_next(indev)) {
            if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
                lv_indev_add_event_cb(indev, OnTouch, LV_EVENT_PRESSED, nullptr);
            }
        }
    }
#ifdef CONFIG_NARSIL_HEAD_LINK
    HeadLinkOnWake([] { ScreenSleepWakeUp(); });
#endif
    timer = new PowerSaveTimer(-1, CONFIG_NARSIL_SCREEN_SLEEP_MINUTES * 60);
    timer->OnEnterSleepMode([] { Application::GetInstance().Schedule([] { Apply(true); }); });
    timer->OnExitSleepMode([] { Application::GetInstance().Schedule([] { Apply(false); }); });
    timer->SetEnabled(true);
}

void ScreenSleepWakeUp() {
    Application::GetInstance().Schedule([] {
        if (timer == nullptr) {
            return;
        }
        timer->WakeUp();
        // The timer enters sleep mode before its callback queues Apply(true), so a wake in between
        // finds it awake while the screens still go dark: light them here too.
        Apply(false);
    });
}
