#ifndef NARSIL_TABBED_DISPLAY_H_
#define NARSIL_TABBED_DISPLAY_H_

#include "narsil/anduril_palette.h"
#include "narsil/belly_tab_icons.h"
#include "narsil/belly_tabs.h"
#include "narsil/github_screen.h"
#include "narsil/home_screen.h"

// A display whose screen is split into tabs, in the dark palette of anduril-proxy: home with
// the room light, the TV and YouTube controls, then GitHub. The face, chat and status bars the
// display builds stay hidden (the face shows on the head); the conversation's last line and the
// voice state reach home's strip. With CONFIG_NARSIL_BELLY_LANDSCAPE the whole UI is rotated to
// landscape.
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
        HomeScreenCreate(BellyTabsAdd(&belly_icon_home, palette, HomeScreenShown));
        GitHubScreenCreate(BellyTabsAdd(&belly_icon_github, palette, GitHubScreenShown));
    }

    void SetChatMessage(const char* role, const char* content) override {
        BaseDisplay::SetChatMessage(role, content);
        DisplayLockGuard lock(this);
        HomeScreenSetChat(role, content);
    }

    void SetStatus(const char* status) override {
        BaseDisplay::SetStatus(status);
        DisplayLockGuard lock(this);
        HomeScreenSetStatus(status);
    }
};

#endif  // NARSIL_TABBED_DISPLAY_H_
