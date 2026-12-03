#include "narsil/alarm_chip.h"

#include <string>

#include "application.h"
#include "narsil/alarms.h"
#include "narsil/anduril_palette.h"

LV_FONT_DECLARE(font_noto_sans_basic_20_4);

namespace {

namespace palette = anduril_palette::dark;

constexpr uint32_t kRefreshMs = 1000;
constexpr int kChipHeight = 36;
constexpr int kButtonHeight = 52;
constexpr char kSeparator[] = " · ";

lv_obj_t* chip_ = nullptr;
lv_obj_t* chip_text_ = nullptr;
lv_obj_t* dialog_ = nullptr;
AlarmPreview shown_;
int dialog_id_ = 0;

lv_color_t Color(uint32_t hex) { return lv_color_hex(hex); }

lv_obj_t* Label(lv_obj_t* parent, const char* text, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, Color(color), 0);
    lv_obj_set_style_text_font(label, &font_noto_sans_basic_20_4, 0);
    return label;
}

lv_obj_t* Button(lv_obj_t* parent, const char* text, uint32_t text_color, lv_event_cb_t on_click) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_size(button, LV_SIZE_CONTENT, kButtonHeight);
    lv_obj_set_style_min_width(button, 120, 0);
    lv_obj_set_style_radius(button, 16, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_hor(button, 16, 0);
    lv_obj_set_style_pad_ver(button, 0, 0);
    lv_obj_set_style_bg_color(button, Color(palette::kSurface3), 0);
    lv_obj_set_style_bg_color(button, Color(palette::kSelected), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, Color(text_color), 0);
    lv_obj_center(Label(button, text, text_color));
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, nullptr);
    return button;
}

void CloseDialog() {
    if (dialog_ != nullptr) {
        // Async: this also runs from the dialog's own button handlers.
        lv_obj_delete_async(dialog_);
        dialog_ = nullptr;
    }
}

void Render() {
    AlarmPreview next = AlarmsNext();
    if (next.id == shown_.id && next.label == shown_.label) {
        return;
    }
    shown_ = next;
    if (next.id == 0) {
        lv_obj_add_flag(chip_, LV_OBJ_FLAG_HIDDEN);
        CloseDialog();
        return;
    }
    size_t cut = next.label.find(kSeparator);
    lv_label_set_text(chip_text_, next.label.substr(0, cut).c_str());
    lv_obj_remove_flag(chip_, LV_OBJ_FLAG_HIDDEN);
}

void OnCancel(lv_event_t*) {
    int id = dialog_id_;
    // The NVS write runs on the main task, like the voice tools, not on the LVGL task.
    Application::GetInstance().Schedule([id]() { AlarmsCancel(id); });
    CloseDialog();
}

void OnClose(lv_event_t*) { CloseDialog(); }

void OnChip(lv_event_t*) {
    CloseDialog();
    if (shown_.id == 0) {
        return;
    }
    dialog_id_ = shown_.id;
    dialog_ = lv_obj_create(lv_screen_active());
    lv_obj_remove_flag(dialog_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(dialog_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(dialog_, 0, 0);
    lv_obj_set_style_radius(dialog_, 0, 0);
    lv_obj_set_style_border_width(dialog_, 0, 0);
    lv_obj_set_style_bg_color(dialog_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(dialog_, LV_OPA_60, 0);

    lv_obj_t* box = lv_obj_create(dialog_);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(box, 520, LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_style_radius(box, 24, 0);
    lv_obj_set_style_bg_color(box, Color(palette::kSurface2), 0);
    lv_obj_set_style_border_color(box, Color(palette::kLine), 0);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, 28, 0);
    lv_obj_set_style_pad_gap(box, 24, 0);

    std::string text = "Alarma " + std::to_string(shown_.id) + "\n" + shown_.label;
    lv_obj_t* label = Label(box, text.c_str(), palette::kText0);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t* buttons = lv_obj_create(box);
    lv_obj_remove_flag(buttons, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(buttons, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(buttons, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(buttons, 0, 0);
    lv_obj_set_style_pad_all(buttons, 0, 0);
    lv_obj_set_style_pad_gap(buttons, 12, 0);
    lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Button(buttons, "Cerrar", palette::kText0, OnClose);
    Button(buttons, "Cancelar alarma", palette::kDanger, OnCancel);
}

void OnTimer(lv_timer_t*) { Render(); }

}  // namespace

void AlarmChipCreate(lv_obj_t* strip) {
    if (chip_ != nullptr || strip == nullptr) {
        return;
    }
    chip_ = lv_button_create(strip);
    lv_obj_set_size(chip_, LV_SIZE_CONTENT, kChipHeight);
    lv_obj_set_style_radius(chip_, kChipHeight / 2, 0);
    lv_obj_set_style_shadow_width(chip_, 0, 0);
    lv_obj_set_style_pad_hor(chip_, 12, 0);
    lv_obj_set_style_pad_ver(chip_, 0, 0);
    lv_obj_set_style_pad_gap(chip_, 8, 0);
    lv_obj_set_style_bg_color(chip_, Color(palette::kSurface3), 0);
    lv_obj_set_style_bg_color(chip_, Color(palette::kSelected), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(chip_, 1, 0);
    lv_obj_set_style_border_color(chip_, Color(palette::kWarning), 0);
    lv_obj_set_flex_flow(chip_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(chip_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t* bell = Label(chip_, LV_SYMBOL_BELL, palette::kWarning);
    lv_obj_set_style_text_font(bell, &lv_font_montserrat_24, 0);
    chip_text_ = Label(chip_, "", palette::kText0);
    lv_obj_add_event_cb(chip_, OnChip, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_flag(chip_, LV_OBJ_FLAG_HIDDEN);
    Render();
    lv_timer_create(OnTimer, kRefreshMs, nullptr);
}
