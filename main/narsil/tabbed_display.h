#ifndef NARSIL_TABBED_DISPLAY_H_
#define NARSIL_TABBED_DISPLAY_H_

#include "narsil/anduril_palette.h"
#include "narsil/belly_tab_icons.h"
#include "narsil/belly_tabs.h"
#include "narsil/conversation_strip.h"
#include "narsil/github_screen.h"
#include "narsil/home_screen.h"
#ifdef CONFIG_NARSIL_CALENDAR
#include "narsil/calendar_screen.h"
#endif

// A display whose screen is split into tabs, in the dark palette of anduril-proxy: home with
// the room light, the TV and YouTube controls, then GitHub, then the calendar. The face, chat
// and status bars the display builds stay hidden (the face shows on the head); the
// conversation's last line and the voice state reach the strip above every tab. With
// CONFIG_NARSIL_BELLY_LANDSCAPE the whole UI is rotated to landscape.
template <typename BaseDisplay>
class TabbedDisplay : public BaseDisplay {
public:
    using BaseDisplay::BaseDisplay;

    void SetupUI() override {
        if (this->IsSetupUICalled()) {
            return;
        }
#ifdef CONFIG_NARSIL_BELLY_LANDSCAPE
        {
            DisplayLockGuard lock(this);
            // Software rotation: the port rotates each flush and LVGL rotates the touch
            // points, so the touch driver keeps its native orientation.
#ifdef CONFIG_NARSIL_BELLY_ROTATION_270
            lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_270);
#else
            lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_90);
#endif
        }
#endif
        BaseDisplay::SetupUI();

        namespace dark = anduril_palette::dark;
        BellyTabPalette palette{lv_color_hex(dark::kSurface1), lv_color_hex(dark::kSelected),
                                lv_color_hex(dark::kLine), lv_color_hex(dark::kText0)};
        DisplayLockGuard lock(this);
        BellyTabsSetup(lv_screen_active(), &belly_icon_anduril);
        lv_obj_t* home = BellyTabsAdd(&belly_icon_home, palette, HomeScreenShown);
        HomeScreenCreate(home);
        GitHubScreenCreate(BellyTabsAdd(&belly_icon_github, palette, GitHubScreenShown));
#ifdef CONFIG_NARSIL_CALENDAR
        CalendarScreenCreate(BellyTabsAdd(&belly_icon_calendar, palette, CalendarScreenShown));
#endif
        if (home != nullptr) {
            // Created after the pages, so it draws over every tab.
            lv_obj_update_layout(home);
            ConversationStripCreate(lv_screen_active(), lv_obj_get_x(home) + kStripMargin,
                                    lv_obj_get_width(home) - 2 * kStripMargin);
        }
    }

    void SetChatMessage(const char* role, const char* content) override {
        BaseDisplay::SetChatMessage(role, content);
        DisplayLockGuard lock(this);
        ConversationStripSetChat(role, content);
    }

    void SetStatus(const char* status) override {
        BaseDisplay::SetStatus(status);
        DisplayLockGuard lock(this);
        ConversationStripSetStatus(status);
    }

private:
    static constexpr int kStripMargin = 12;
};

#endif  // NARSIL_TABBED_DISPLAY_H_
