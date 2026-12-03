#include "narsil/conversation_strip.h"

#include <cstring>

#include "narsil/anduril_palette.h"
#if defined(CONFIG_NARSIL_ALARMS) && defined(CONFIG_NARSIL_GITHUB)
#include "narsil/alarm_chip.h"
#endif

namespace {

namespace palette = anduril_palette::dark;

lv_obj_t* who_ = nullptr;
lv_obj_t* text_ = nullptr;
lv_obj_t* status_ = nullptr;

lv_obj_t* Label(lv_obj_t* parent, const char* text, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

}  // namespace

void ConversationStripCreate(lv_obj_t* screen, int x, int width) {
    if (who_ != nullptr) {
        return;
    }
    lv_obj_t* strip = lv_obj_create(screen);
    lv_obj_remove_flag(strip, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(strip, x, kConversationStripTop);
    lv_obj_set_size(strip, width, kConversationStripHeight);
    lv_obj_set_style_radius(strip, 14, 0);
    lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(strip, lv_color_hex(palette::kSurface1), 0);
    lv_obj_set_style_border_width(strip, 1, 0);
    lv_obj_set_style_border_color(strip, lv_color_hex(palette::kLine), 0);
    lv_obj_set_style_pad_ver(strip, 0, 0);
    lv_obj_set_style_pad_hor(strip, 14, 0);
    lv_obj_set_style_pad_gap(strip, 10, 0);
    lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(strip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    who_ = Label(strip, "Anduril", palette::kAccent);
    text_ = Label(strip, "", palette::kText1);
    lv_obj_set_flex_grow(text_, 1);
    lv_obj_set_height(text_, LV_PCT(100));
    lv_label_set_long_mode(text_, LV_LABEL_LONG_MODE_DOTS);
#if defined(CONFIG_NARSIL_ALARMS) && defined(CONFIG_NARSIL_GITHUB)
    AlarmChipCreate(strip);
#endif
    status_ = Label(strip, "", palette::kText2);
}

void ConversationStripSetChat(const char* role, const char* content) {
    if (who_ == nullptr || content == nullptr || content[0] == '\0') {
        return;
    }
    bool user = std::strcmp(role, "user") == 0;
    bool assistant = std::strcmp(role, "assistant") == 0;
    if (!user && !assistant) {
        return;
    }
    lv_label_set_text(who_, user ? "Tú" : "Anduril");
    lv_obj_set_style_text_color(who_, lv_color_hex(user ? palette::kText0 : palette::kAccent), 0);
    lv_label_set_text(text_, content);
}

void ConversationStripSetStatus(const char* status) {
    if (status_ == nullptr || status == nullptr) {
        return;
    }
    lv_label_set_text(status_, status);
}
