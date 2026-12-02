#ifndef NARSIL_TABBED_DISPLAY_H_
#define NARSIL_TABBED_DISPLAY_H_

#include "display/lvgl_display/lvgl_theme.h"
#include "narsil/anduril_palette.h"
#include "narsil/belly_tab_icons.h"
#include "narsil/belly_tabs.h"
#include "narsil/github_screen.h"

// A display whose screen is split into tabs: Anduril's face first, in the light
// palette of anduril-proxy, then the belly's other pages, such as GitHub in its dark
// palette. With CONFIG_NARSIL_BELLY_LANDSCAPE the whole UI is rotated to landscape.
template <typename BaseDisplay>
class TabbedDisplay : public BaseDisplay {
public:
    using BaseDisplay::BaseDisplay;

    void SetupUI() override {
        if (this->IsSetupUICalled()) {
            return;
        }
        {
            DisplayLockGuard lock(this);
#ifdef CONFIG_NARSIL_BELLY_LANDSCAPE
            // Software rotation: the port rotates each flush and LVGL rotates the touch
            // points, so the touch driver keeps its native orientation.
#ifdef CONFIG_NARSIL_BELLY_ROTATION_270
            lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_270);
#else
            lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_90);
#endif
#endif
            UseLightPalette();
        }
        BaseDisplay::SetupUI();

        namespace light = anduril_palette::light;
        namespace dark = anduril_palette::dark;
        DisplayLockGuard lock(this);
        BellyTabsSetup(
            lv_screen_active(), &belly_icon_anduril,
            BellyTabPalette{lv_color_hex(light::kSurface1), lv_color_hex(light::kSelected),
                            lv_color_hex(light::kLine), lv_color_hex(light::kText1)});
        GitHubScreenCreate(BellyTabsAdd(
            &belly_icon_github,
            BellyTabPalette{lv_color_hex(dark::kSurface1), lv_color_hex(dark::kSelected),
                            lv_color_hex(dark::kLine), lv_color_hex(dark::kText0)},
            GitHubScreenShown));
    }

private:
    // The face, chat and status bars draw with Xiaozhi's "light" theme; give it the
    // light palette of anduril-proxy and make it the one the display starts with.
    void UseLightPalette() {
        namespace light = anduril_palette::light;
        auto* theme = static_cast<LvglTheme*>(LvglThemeManager::GetInstance().GetTheme("light"));
        if (theme == nullptr) {
            return;
        }
        theme->set_background_color(lv_color_hex(light::kSurface0));
        theme->set_text_color(lv_color_hex(light::kText0));
        theme->set_chat_background_color(lv_color_hex(light::kSurface1));
        theme->set_user_bubble_color(lv_color_hex(light::kAccent));
        theme->set_assistant_bubble_color(lv_color_hex(light::kSurface2));
        theme->set_system_bubble_color(lv_color_hex(light::kSurface1));
        theme->set_system_text_color(lv_color_hex(light::kText2));
        theme->set_border_color(lv_color_hex(light::kLine));
        theme->set_low_battery_color(lv_color_hex(light::kDanger));
        this->current_theme_ = theme;
    }
};

#endif  // NARSIL_TABBED_DISPLAY_H_
