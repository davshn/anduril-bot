#ifndef NARSIL_TABBED_DISPLAY_H_
#define NARSIL_TABBED_DISPLAY_H_

#include "display/lvgl_display/lvgl_theme.h"
#include "narsil/belly_tabs.h"
#include "narsil/github_screen.h"

// A display whose screen is split into tabs: the face first, then the belly's
// other pages, such as GitHub.
template <typename BaseDisplay>
class TabbedDisplay : public BaseDisplay {
public:
    using BaseDisplay::BaseDisplay;

    void SetupUI() override {
        BaseDisplay::SetupUI();
        DisplayLockGuard lock(this);
        auto* theme = static_cast<LvglTheme*>(this->current_theme_);
        BellyTabStyle style{theme->text_font()->font(), theme->background_color(),
                            theme->text_color(), theme->user_bubble_color(), theme->border_color()};
        BellyTabsSetup(lv_screen_active(), "Anduril", style);
        GitHubScreenCreate(BellyTabsAdd("GitHub", GitHubScreenShown), style);
    }
};

#endif  // NARSIL_TABBED_DISPLAY_H_
