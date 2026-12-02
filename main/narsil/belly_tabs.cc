#include "narsil/belly_tabs.h"

#include <vector>

#include "application.h"

namespace {

constexpr int kBarHeight = 72;
constexpr int kMaxTabs = 4;
constexpr uint32_t kStatePollMs = 300;

struct Tab {
    lv_obj_t* page = nullptr;
    lv_obj_t* button = nullptr;
    lv_obj_t* label = nullptr;
    BellyTabShown on_shown = nullptr;
};

lv_obj_t* screen_ = nullptr;
lv_obj_t* bar_ = nullptr;
BellyTabStyle style_;
std::vector<Tab> tabs_;
int current_ = 0;
DeviceState last_state_ = kDeviceStateUnknown;

lv_obj_t* CreatePage(lv_obj_t* parent) {
    lv_obj_t* page = lv_obj_create(parent);
    lv_obj_set_size(page, LV_HOR_RES, LV_VER_RES - kBarHeight);
    lv_obj_set_pos(page, 0, 0);
    lv_obj_set_style_radius(page, 0, 0);
    lv_obj_set_style_border_width(page, 0, 0);
    lv_obj_set_style_pad_all(page, 0, 0);
    lv_obj_set_style_bg_color(page, style_.background, 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    return page;
}

void StyleButton(const Tab& tab, bool selected) {
    lv_obj_set_style_bg_color(tab.button, selected ? style_.selected : style_.background, 0);
    lv_obj_set_style_bg_opa(tab.button, LV_OPA_COVER, 0);
}

void OnTabClicked(lv_event_t* event) {
    BellyTabsSelect(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event))));
}

void AddButton(Tab& tab, const char* title, int index) {
    tab.button = lv_button_create(bar_);
    lv_obj_set_height(tab.button, LV_PCT(100));
    lv_obj_set_flex_grow(tab.button, 1);
    lv_obj_set_style_radius(tab.button, 0, 0);
    lv_obj_set_style_shadow_width(tab.button, 0, 0);
    lv_obj_set_style_border_width(tab.button, 0, 0);
    tab.label = lv_label_create(tab.button);
    lv_label_set_text(tab.label, title);
    lv_obj_set_style_text_font(tab.label, style_.font, 0);
    lv_obj_set_style_text_color(tab.label, style_.text, 0);
    lv_obj_center(tab.label);
    lv_obj_add_event_cb(tab.button, OnTabClicked, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(index)));
    StyleButton(tab, index == current_);
}

// Back to the face as soon as the owner talks to Anduril.
void OnStatePoll(lv_timer_t*) {
    DeviceState state = Application::GetInstance().GetDeviceState();
    bool talking = state == kDeviceStateListening || state == kDeviceStateSpeaking;
    bool was_talking = last_state_ == kDeviceStateListening || last_state_ == kDeviceStateSpeaking;
    if (talking && !was_talking && current_ != 0) {
        BellyTabsSelect(0);
    }
    last_state_ = state;
}

}  // namespace

void BellyTabsSetup(lv_obj_t* screen, const char* main_title, const BellyTabStyle& style) {
    if (screen_ != nullptr) {
        return;
    }
    screen_ = screen;
    style_ = style;

    std::vector<lv_obj_t*> existing;
    for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
        existing.push_back(lv_obj_get_child(screen, static_cast<int32_t>(i)));
    }
    Tab main_tab;
    main_tab.page = CreatePage(screen);
    for (lv_obj_t* child : existing) {
        lv_obj_set_parent(child, main_tab.page);
    }

    bar_ = lv_obj_create(screen);
    lv_obj_set_size(bar_, LV_HOR_RES, kBarHeight);
    lv_obj_align(bar_, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_radius(bar_, 0, 0);
    lv_obj_set_style_pad_all(bar_, 0, 0);
    lv_obj_set_style_pad_column(bar_, 0, 0);
    lv_obj_set_style_border_width(bar_, 1, 0);
    lv_obj_set_style_border_side(bar_, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_color(bar_, style.border, 0);
    lv_obj_set_style_bg_color(bar_, style.background, 0);
    lv_obj_remove_flag(bar_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(bar_, LV_FLEX_FLOW_ROW);

    tabs_.push_back(main_tab);
    AddButton(tabs_.back(), main_title, 0);
    lv_timer_create(OnStatePoll, kStatePollMs, nullptr);
}

lv_obj_t* BellyTabsAdd(const char* title, BellyTabShown on_shown) {
    if (screen_ == nullptr || static_cast<int>(tabs_.size()) >= kMaxTabs) {
        return nullptr;
    }
    Tab tab;
    tab.page = CreatePage(screen_);
    tab.on_shown = on_shown;
    lv_obj_add_flag(tab.page, LV_OBJ_FLAG_HIDDEN);
    tabs_.push_back(tab);
    AddButton(tabs_.back(), title, static_cast<int>(tabs_.size()) - 1);
    return tab.page;
}

void BellyTabsSelect(int index) {
    if (index < 0 || index >= static_cast<int>(tabs_.size()) || index == current_) {
        return;
    }
    Tab& old_tab = tabs_[current_];
    lv_obj_add_flag(old_tab.page, LV_OBJ_FLAG_HIDDEN);
    StyleButton(old_tab, false);
    if (old_tab.on_shown != nullptr) {
        old_tab.on_shown(false);
    }
    current_ = index;
    Tab& new_tab = tabs_[current_];
    lv_obj_remove_flag(new_tab.page, LV_OBJ_FLAG_HIDDEN);
    StyleButton(new_tab, true);
    if (new_tab.on_shown != nullptr) {
        new_tab.on_shown(true);
    }
}
