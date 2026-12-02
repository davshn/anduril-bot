#include "narsil/belly_tabs.h"

#include <vector>

#include "application.h"

namespace {

constexpr int kRailSize = 80;
constexpr int kButtonSize = 64;
constexpr int kMaxTabs = 4;
constexpr uint32_t kStatePollMs = 300;

struct Tab {
    lv_obj_t* page = nullptr;
    lv_obj_t* button = nullptr;
    lv_obj_t* icon = nullptr;
    bool tinted = false;
    BellyTabPalette palette;
    BellyTabShown on_shown = nullptr;
};

lv_obj_t* screen_ = nullptr;
lv_obj_t* rail_ = nullptr;
bool landscape_ = false;
std::vector<Tab> tabs_;
int current_ = 0;
DeviceState last_state_ = kDeviceStateUnknown;

int PageWidth() { return landscape_ ? LV_HOR_RES - kRailSize : LV_HOR_RES; }
int PageHeight() { return landscape_ ? LV_VER_RES : LV_VER_RES - kRailSize; }

lv_obj_t* CreatePage(lv_obj_t* parent) {
    lv_obj_t* page = lv_obj_create(parent);
    lv_obj_set_size(page, PageWidth(), PageHeight());
    lv_obj_set_pos(page, landscape_ ? kRailSize : 0, 0);
    lv_obj_set_style_radius(page, 0, 0);
    lv_obj_set_style_border_width(page, 0, 0);
    lv_obj_set_style_pad_all(page, 0, 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    return page;
}

// The display sized its objects to the whole screen; fit them to tab 0's page instead.
void FitToPage(lv_obj_t* child) {
    if (lv_obj_get_style_width(child, LV_PART_MAIN) == LV_HOR_RES) {
        lv_obj_set_width(child, LV_PCT(100));
    }
    if (lv_obj_get_style_height(child, LV_PART_MAIN) == LV_VER_RES) {
        lv_obj_set_height(child, LV_PCT(100));
    }
}

// The rail and every tab button take the palette of the tab on screen.
void PaintRail() {
    const BellyTabPalette& palette = tabs_[current_].palette;
    lv_obj_set_style_bg_color(rail_, palette.rail, 0);
    lv_obj_set_style_border_color(rail_, palette.border, 0);
    for (size_t i = 0; i < tabs_.size(); i++) {
        const Tab& tab = tabs_[i];
        bool selected = static_cast<int>(i) == current_;
        lv_obj_set_style_bg_color(tab.button, palette.selected, 0);
        lv_obj_set_style_bg_opa(tab.button, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        if (tab.tinted) {
            lv_obj_set_style_image_recolor(tab.icon, palette.icon, 0);
            lv_obj_set_style_image_recolor_opa(tab.icon, LV_OPA_COVER, 0);
        }
    }
}

void OnTabClicked(lv_event_t* event) {
    BellyTabsSelect(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event))));
}

void AddButton(Tab& tab, const lv_image_dsc_t* icon, int index) {
    tab.button = lv_button_create(rail_);
    lv_obj_set_size(tab.button, kButtonSize, kButtonSize);
    lv_obj_set_style_radius(tab.button, 8, 0);
    lv_obj_set_style_shadow_width(tab.button, 0, 0);
    lv_obj_set_style_border_width(tab.button, 0, 0);
    lv_obj_set_style_pad_all(tab.button, 0, 0);
    tab.icon = lv_image_create(tab.button);
    lv_image_set_src(tab.icon, icon);
    lv_obj_center(tab.icon);
    tab.tinted = icon->header.cf == LV_COLOR_FORMAT_A8;
    lv_obj_add_event_cb(tab.button, OnTabClicked, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(index)));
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

void BellyTabsSetup(lv_obj_t* screen, const lv_image_dsc_t* main_icon,
                    const BellyTabPalette& main_palette) {
    if (screen_ != nullptr) {
        return;
    }
    screen_ = screen;
    landscape_ = LV_HOR_RES > LV_VER_RES;

    std::vector<lv_obj_t*> existing;
    for (uint32_t i = 0; i < lv_obj_get_child_count(screen); i++) {
        existing.push_back(lv_obj_get_child(screen, static_cast<int32_t>(i)));
    }
    Tab main_tab;
    main_tab.page = CreatePage(screen);
    main_tab.palette = main_palette;
    for (lv_obj_t* child : existing) {
        lv_obj_set_parent(child, main_tab.page);
        FitToPage(child);
    }

    rail_ = lv_obj_create(screen);
    if (landscape_) {
        lv_obj_set_size(rail_, kRailSize, LV_VER_RES);
        lv_obj_align(rail_, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_style_border_side(rail_, LV_BORDER_SIDE_RIGHT, 0);
        lv_obj_set_flex_flow(rail_, LV_FLEX_FLOW_COLUMN);
    } else {
        lv_obj_set_size(rail_, LV_HOR_RES, kRailSize);
        lv_obj_align(rail_, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_set_style_border_side(rail_, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_flex_flow(rail_, LV_FLEX_FLOW_ROW);
    }
    lv_obj_set_flex_align(rail_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_radius(rail_, 0, 0);
    lv_obj_set_style_pad_all(rail_, (kRailSize - kButtonSize) / 2, 0);
    lv_obj_set_style_pad_gap(rail_, 12, 0);
    lv_obj_set_style_border_width(rail_, 1, 0);
    lv_obj_set_style_bg_opa(rail_, LV_OPA_COVER, 0);
    lv_obj_remove_flag(rail_, LV_OBJ_FLAG_SCROLLABLE);

    tabs_.push_back(main_tab);
    AddButton(tabs_.back(), main_icon, 0);
    PaintRail();
    lv_timer_create(OnStatePoll, kStatePollMs, nullptr);
}

lv_obj_t* BellyTabsAdd(const lv_image_dsc_t* icon, const BellyTabPalette& palette,
                       BellyTabShown on_shown) {
    if (screen_ == nullptr || static_cast<int>(tabs_.size()) >= kMaxTabs) {
        return nullptr;
    }
    Tab tab;
    tab.page = CreatePage(screen_);
    tab.palette = palette;
    tab.on_shown = on_shown;
    lv_obj_add_flag(tab.page, LV_OBJ_FLAG_HIDDEN);
    tabs_.push_back(tab);
    AddButton(tabs_.back(), icon, static_cast<int>(tabs_.size()) - 1);
    PaintRail();
    return tab.page;
}

void BellyTabsSelect(int index) {
    if (index < 0 || index >= static_cast<int>(tabs_.size()) || index == current_) {
        return;
    }
    Tab& old_tab = tabs_[current_];
    lv_obj_add_flag(old_tab.page, LV_OBJ_FLAG_HIDDEN);
    if (old_tab.on_shown != nullptr) {
        old_tab.on_shown(false);
    }
    current_ = index;
    Tab& new_tab = tabs_[current_];
    lv_obj_remove_flag(new_tab.page, LV_OBJ_FLAG_HIDDEN);
    PaintRail();
    if (new_tab.on_shown != nullptr) {
        new_tab.on_shown(true);
    }
}
