#include "narsil/home_screen.h"

#include <cstdint>
#include <cstring>
#include <string>

#include "narsil/anduril_palette.h"
#include "narsil/belly_tab_icons.h"
#ifdef CONFIG_NARSIL_HEAD_LIGHT
#include "narsil/head_light.h"
#endif
#ifdef CONFIG_NARSIL_WEBOS_TV
#include "narsil/webos_tv.h"
#endif

namespace {

namespace palette = anduril_palette::dark;

// Anduril's amber gems, for the light.
constexpr uint32_t kAmber = 0xE8A33D;
constexpr uint32_t kCardTop = 0x25321F;
constexpr uint32_t kCardBottom = 0x172015;
constexpr uint32_t kCardBorder = 0x2E3A2A;

constexpr uint32_t kTickMs = 250;
constexpr uint32_t kNoticeMs = 4000;
constexpr int kPad = 12;
constexpr int kGap = 14;
constexpr int kStripHeight = 36;
constexpr int kLightWidth = 330;
constexpr int kTvHeight = 204;
constexpr int kCardRadius = 24;
constexpr int kInset = 16;
constexpr int kButtonRadius = 16;
constexpr int kBigButton = 52;
constexpr int kRoundButton = 64;
constexpr int kArcSize = 236;
constexpr int kArcWidth = 16;
constexpr int kBrightnessStep = 25;
constexpr int kVolumeBars = 10;

lv_color_t Color(uint32_t hex) { return lv_color_hex(hex); }

lv_obj_t* page_ = nullptr;
lv_obj_t* strip_who_ = nullptr;
lv_obj_t* strip_text_ = nullptr;
lv_obj_t* strip_status_ = nullptr;
lv_timer_t* timer_ = nullptr;

// The line under a card that tells how the last command went.
enum class Feedback { kIdle, kPending, kDone, kFailed };

struct Notice {
    lv_obj_t* dot = nullptr;
    lv_obj_t* label = nullptr;
    uint32_t shown_at = 0;
    Feedback feedback = Feedback::kIdle;
};

void ShowNotice(Notice& notice, Feedback feedback, const std::string& error = "") {
    if (notice.label == nullptr) {
        return;
    }
    notice.feedback = feedback;
    notice.shown_at = lv_tick_get();
    bool hidden = feedback == Feedback::kIdle;
    if (hidden) {
        lv_obj_add_flag(notice.dot, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(notice.label, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(notice.dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(notice.label, LV_OBJ_FLAG_HIDDEN);
    uint32_t color = feedback == Feedback::kPending ? palette::kWarning
                     : feedback == Feedback::kDone  ? palette::kSuccess
                                                    : palette::kDanger;
    lv_obj_set_style_bg_color(notice.dot, Color(color), 0);
    std::string text = feedback == Feedback::kPending ? "Enviando..."
                       : feedback == Feedback::kDone  ? "Hecho"
                                                      : "No se pudo: " + error;
    lv_label_set_text(notice.label, text.c_str());
}

// Done and failed fade after a while; pending stays until the command ends.
void AgeNotice(Notice& notice) {
    if ((notice.feedback == Feedback::kDone || notice.feedback == Feedback::kFailed) &&
        lv_tick_elaps(notice.shown_at) >= kNoticeMs) {
        ShowNotice(notice, Feedback::kIdle);
    }
}

lv_obj_t* Plain(lv_obj_t* parent) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_radius(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

// A card as the reference draws them: large corners and a soft vertical gradient.
lv_obj_t* Card(lv_obj_t* parent, int x, int y, int width, int height) {
    lv_obj_t* card = Plain(parent);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, width, height);
    lv_obj_set_style_radius(card, kCardRadius, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(card, Color(kCardTop), 0);
    lv_obj_set_style_bg_grad_color(card, Color(kCardBottom), 0);
    lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, Color(kCardBorder), 0);
    return card;
}

lv_obj_t* Label(lv_obj_t* parent, const char* text, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, Color(color), 0);
    return label;
}

// A big readout in LVGL's built-in Montserrat 48, which lives in flash and is never freed (the
// Kconfig selects it), unlike the theme's text font.
lv_obj_t* BigLabel(lv_obj_t* parent, const char* text) {
    lv_obj_t* label = Label(parent, text, palette::kText0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_48, 0);
    return label;
}

lv_obj_t* Button(lv_obj_t* parent, const char* text, int width, int height, lv_event_cb_t on_click,
                 void* data) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_size(button, width, height);
    lv_obj_set_style_radius(button, kButtonRadius, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_bg_color(button, Color(palette::kSurface3), 0);
    lv_obj_set_style_bg_color(button, Color(palette::kSelected), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, Color(palette::kLine), 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    if (text != nullptr) {
        lv_obj_t* label = Label(button, text, palette::kText0);
        lv_obj_center(label);
    }
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, data);
    return button;
}

Notice MakeNotice(lv_obj_t* card, int y, int card_width) {
    Notice notice;
    notice.dot = Plain(card);
    lv_obj_set_size(notice.dot, 8, 8);
    lv_obj_set_style_radius(notice.dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(notice.dot, LV_OPA_COVER, 0);
    lv_obj_set_pos(notice.dot, kInset, y + 6);
    notice.label = Label(card, "", palette::kText2);
    lv_obj_set_width(notice.label, card_width - 2 * kInset - 14);
    lv_label_set_long_mode(notice.label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(notice.label, kInset + 14, y);
    ShowNotice(notice, Feedback::kIdle);
    return notice;
}

void SetEnabled(lv_obj_t* obj, bool enabled) {
    if (enabled) {
        lv_obj_remove_state(obj, LV_STATE_DISABLED);
    } else {
        lv_obj_add_state(obj, LV_STATE_DISABLED);
    }
}

// The strip above the cards: the last line of the conversation and the voice state.
void CreateStrip(int width) {
    lv_obj_t* strip = Plain(page_);
    lv_obj_set_pos(strip, kPad, kPad);
    lv_obj_set_size(strip, width, kStripHeight);
    lv_obj_set_style_radius(strip, 14, 0);
    lv_obj_set_style_bg_opa(strip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(strip, Color(palette::kSurface1), 0);
    lv_obj_set_style_border_width(strip, 1, 0);
    lv_obj_set_style_border_color(strip, Color(palette::kLine), 0);
    lv_obj_set_style_pad_hor(strip, 14, 0);
    lv_obj_set_style_pad_gap(strip, 10, 0);
    lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(strip, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    strip_who_ = Label(strip, "Anduril", palette::kAccent);
    strip_text_ = Label(strip, "", palette::kText1);
    lv_obj_set_flex_grow(strip_text_, 1);
    lv_label_set_long_mode(strip_text_, LV_LABEL_LONG_MODE_DOTS);
    strip_status_ = Label(strip, "", palette::kText2);
}

#ifdef CONFIG_NARSIL_HEAD_LIGHT
struct Swatch {
    const char* name;
    uint32_t color;
};

// Names self.light.set knows.
constexpr Swatch kSwatches[] = {
    {"blanco cálido", 0xFFE7C2}, {"ámbar", kAmber},  {"rojo", 0xE0473D},
    {"verde", 0x7BC04A},         {"azul", 0x3F7EE8}, {"morado", 0x9A5CE0},
};
constexpr int kSwatchCount = sizeof(kSwatches) / sizeof(kSwatches[0]);
constexpr int kSwatchSize = 40;

struct LightCard {
    lv_obj_t* power = nullptr;
    lv_obj_t* arc = nullptr;
    lv_obj_t* value = nullptr;
    lv_obj_t* unit = nullptr;
    lv_obj_t* caption = nullptr;
    lv_obj_t* swatches[kSwatchCount] = {};
    Notice notice;
    bool dragging = false;
    head_light::Status shown;
    bool rendered = false;
};

LightCard light_;

bool SameStatus(const head_light::Status& a, const head_light::Status& b) {
    return a.known == b.known && a.on == b.on && a.brightness == b.brightness && a.color == b.color;
}

void RenderLight(bool force) {
    head_light::Status status = HeadLightStatus();
    if (!force && light_.rendered && SameStatus(status, light_.shown)) {
        return;
    }
    light_.shown = status;
    light_.rendered = true;
    bool on = status.known && status.on;
    if (on) {
        lv_obj_add_state(light_.power, LV_STATE_CHECKED);
    } else {
        lv_obj_remove_state(light_.power, LV_STATE_CHECKED);
    }
    int brightness = status.known ? status.brightness : 100;
    if (!light_.dragging) {
        lv_arc_set_value(light_.arc, brightness);
    }
    lv_obj_set_style_arc_opa(light_.arc, on ? LV_OPA_COVER : LV_OPA_40, LV_PART_INDICATOR);
    lv_label_set_text(light_.value, status.known ? std::to_string(brightness).c_str() : "--");
    std::string caption = !status.known          ? "Sin órdenes desde que arrancó"
                          : !on                  ? "Apagada"
                          : status.color.empty() ? "Brillo"
                                                 : "Brillo · " + status.color;
    lv_label_set_text(light_.caption, caption.c_str());
    for (int i = 0; i < kSwatchCount; i++) {
        bool chosen = on && status.color == kSwatches[i].name;
        lv_obj_set_style_outline_width(light_.swatches[i], chosen ? 3 : 0, 0);
    }
}

void SendLight(const head_light::Request& request) {
    std::string error = HeadLightSet(request);
    ShowNotice(light_.notice, error.empty() ? Feedback::kDone : Feedback::kFailed, error);
    RenderLight(true);
}

void OnPower(lv_event_t*) {
    head_light::Request request;
    request.power = lv_obj_has_state(light_.power, LV_STATE_CHECKED) ? "on" : "off";
    SendLight(request);
}

void OnArc(lv_event_t* event) {
    lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        light_.dragging = true;
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        lv_label_set_text(light_.value, std::to_string(lv_arc_get_value(light_.arc)).c_str());
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        light_.dragging = false;
        head_light::Request request;
        request.brightness = lv_arc_get_value(light_.arc);
        SendLight(request);
    }
}

void OnStep(lv_event_t* event) {
    head_light::Request request;
    request.brightness_change =
        static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
    SendLight(request);
}

void OnSwatch(lv_event_t* event) {
    head_light::Request request;
    request.color = kSwatches[reinterpret_cast<intptr_t>(lv_event_get_user_data(event))].name;
    SendLight(request);
}

void CreateLightCard(int x, int y, int height) {
    lv_obj_t* card = Card(page_, x, y, kLightWidth, height);
    lv_obj_t* title = Label(card, "Luz del cuarto", palette::kText0);
    lv_obj_set_pos(title, kInset + 4, kInset + 4);

    light_.power = lv_switch_create(card);
    lv_obj_set_size(light_.power, 64, 34);
    lv_obj_align(light_.power, LV_ALIGN_TOP_RIGHT, -kInset, kInset);
    lv_obj_set_style_bg_color(light_.power, Color(palette::kSurface3), LV_PART_MAIN);
    lv_obj_set_style_bg_color(light_.power, Color(kAmber),
                              static_cast<lv_style_selector_t>(LV_PART_INDICATOR) |
                                  static_cast<lv_style_selector_t>(LV_STATE_CHECKED));
    lv_obj_set_style_bg_color(light_.power, Color(palette::kSurface0), LV_PART_KNOB);
    lv_obj_add_event_cb(light_.power, OnPower, LV_EVENT_VALUE_CHANGED, nullptr);

    light_.arc = lv_arc_create(card);
    lv_obj_set_size(light_.arc, kArcSize, kArcSize);
    lv_obj_align(light_.arc, LV_ALIGN_TOP_MID, 0, 56);
    lv_arc_set_rotation(light_.arc, 180);
    lv_arc_set_bg_angles(light_.arc, 0, 180);
    lv_arc_set_range(light_.arc, 1, 100);
    lv_obj_add_flag(light_.arc, LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_set_style_arc_width(light_.arc, kArcWidth, LV_PART_MAIN);
    lv_obj_set_style_arc_color(light_.arc, Color(kCardBorder), LV_PART_MAIN);
    lv_obj_set_style_arc_width(light_.arc, kArcWidth, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(light_.arc, Color(kAmber), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(light_.arc, Color(palette::kSurface0), LV_PART_KNOB);
    lv_obj_set_style_border_width(light_.arc, 4, LV_PART_KNOB);
    lv_obj_set_style_border_color(light_.arc, Color(palette::kWarning), LV_PART_KNOB);
    lv_obj_set_style_pad_all(light_.arc, 6, LV_PART_KNOB);
    lv_obj_add_event_cb(light_.arc, OnArc, LV_EVENT_ALL, nullptr);

    lv_obj_t* readout = Plain(card);
    lv_obj_set_size(readout, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(readout, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(readout, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_gap(readout, 4, 0);
    lv_obj_align(readout, LV_ALIGN_TOP_MID, 0, 56 + kArcSize / 2 - 64);
    light_.value = BigLabel(readout, "--");
    light_.unit = Label(readout, "%", palette::kText2);
    lv_obj_set_style_pad_bottom(light_.unit, 8, 0);

    light_.caption = Label(card, "", palette::kText2);
    lv_obj_align(light_.caption, LV_ALIGN_TOP_MID, 0, 56 + kArcSize / 2 + 6);

    int step_y = 56 + kArcSize / 2 + 30;
    lv_obj_t* down = Button(card, "-", kBigButton, kBigButton, OnStep,
                            reinterpret_cast<void*>(static_cast<intptr_t>(-kBrightnessStep)));
    lv_obj_set_pos(down, kInset + 4, step_y);
    lv_obj_t* up = Button(card, "+", kBigButton, kBigButton, OnStep,
                          reinterpret_cast<void*>(static_cast<intptr_t>(kBrightnessStep)));
    lv_obj_set_pos(up, kLightWidth - kInset - 4 - kBigButton, step_y);

    light_.notice = MakeNotice(card, step_y + kBigButton + 16, kLightWidth);

    lv_obj_t* row = Plain(card);
    lv_obj_set_size(row, kLightWidth - 2 * kInset, kSwatchSize + 10);
    lv_obj_align(row, LV_ALIGN_BOTTOM_MID, 0, -kInset);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    for (int i = 0; i < kSwatchCount; i++) {
        lv_obj_t* swatch = Button(row, nullptr, kSwatchSize, kSwatchSize, OnSwatch,
                                  reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        lv_obj_set_style_radius(swatch, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(swatch, Color(kSwatches[i].color), 0);
        lv_obj_set_style_bg_color(swatch, Color(kSwatches[i].color), LV_STATE_PRESSED);
        lv_obj_set_style_border_color(swatch, Color(palette::kSurface0), 0);
        lv_obj_set_style_border_width(swatch, 2, 0);
        lv_obj_set_style_outline_color(swatch, Color(kAmber), 0);
        lv_obj_set_style_outline_pad(swatch, 2, 0);
        light_.swatches[i] = swatch;
    }
    RenderLight(true);
}
#endif

#ifdef CONFIG_NARSIL_WEBOS_TV
struct TvCard {
    lv_obj_t* state = nullptr;
    lv_obj_t* on = nullptr;
    lv_obj_t* off = nullptr;
    lv_obj_t* volume = nullptr;
    lv_obj_t* bars[kVolumeBars] = {};
    lv_obj_t* down = nullptr;
    lv_obj_t* up = nullptr;
    lv_obj_t* mute = nullptr;
    lv_obj_t* mute_label = nullptr;
    Notice notice;
    uint32_t job = 0;
};

struct YouTubeCard {
    lv_obj_t* previous = nullptr;
    lv_obj_t* next = nullptr;
    lv_obj_t* pressed = nullptr;
    Notice notice;
    uint32_t job = 0;
};

TvCard tv_;
YouTubeCard youtube_;
TvSnapshot tv_shown_;
bool tv_rendered_ = false;

bool PowerIsOn(const TvSnapshot& tv) {
    return tv.reachable && !tv.power.empty() && tv.power.rfind("off", 0) != 0 &&
           tv.power.find("Standby") == std::string::npos;
}

void StylePill(lv_obj_t* pill, bool filled) {
    lv_obj_set_style_bg_color(pill, Color(filled ? palette::kAccent : palette::kSurface3), 0);
    lv_obj_set_style_border_color(pill, Color(filled ? palette::kAccent : palette::kLine), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(pill, 0),
                                Color(filled ? palette::kOnAccent : palette::kText1), 0);
}

void RenderTv(bool force) {
    TvSnapshot tv = WebOsTvSnapshot();
    if (!force && tv_rendered_ && tv.paired == tv_shown_.paired &&
        tv.reachable == tv_shown_.reachable && tv.power == tv_shown_.power &&
        tv.volume == tv_shown_.volume && tv.muted == tv_shown_.muted) {
        return;
    }
    tv_shown_ = tv;
    tv_rendered_ = true;
    bool on = PowerIsOn(tv);
    const char* state = !tv.paired         ? "LG · sin configurar"
                        : tv.power.empty() ? "LG · sin datos"
                        : on               ? "LG · encendida"
                                           : "LG · apagada";
    lv_label_set_text(tv_.state, state);
    StylePill(tv_.on, tv.paired && on);
    StylePill(tv_.off, false);
    lv_label_set_text(tv_.volume, tv.volume >= 0 ? std::to_string(tv.volume).c_str() : "--");
    int lit = tv.volume <= 0 ? 0 : (tv.volume * kVolumeBars + 99) / 100;
    for (int i = 0; i < kVolumeBars; i++) {
        lv_obj_set_style_bg_color(tv_.bars[i], Color(i < lit ? palette::kAccent : 0x3A4733), 0);
    }
    lv_label_set_text(tv_.mute_label, tv.muted ? "Con sonido" : "Silencio");
    bool idle = tv_.job == 0 && tv.paired;
    for (lv_obj_t* button : {tv_.on, tv_.off, tv_.down, tv_.up, tv_.mute}) {
        SetEnabled(button, idle);
    }
    bool youtube_idle = youtube_.job == 0 && tv.paired;
    SetEnabled(youtube_.previous, youtube_idle);
    SetEnabled(youtube_.next, youtube_idle);
}

// Queues a command for the TV; `job` and `notice` follow it until it ends.
void SendTv(uint32_t* job, Notice& notice, const char* action, int level) {
    TvCommandResult result = WebOsTvControl(action, "", level);
    *job = result.job;
    ShowNotice(notice, result.job == 0 ? Feedback::kFailed : Feedback::kPending, result.error);
    RenderTv(true);
}

void OnTvAction(lv_event_t* event) {
    const char* action = static_cast<const char*>(lv_event_get_user_data(event));
    if (std::strcmp(action, "mute") == 0 && tv_shown_.muted) {
        action = "unmute";
    }
    SendTv(&tv_.job, tv_.notice, action, -1);
}

void MarkPressed(lv_obj_t* button) {
    if (youtube_.pressed != nullptr) {
        lv_obj_set_style_border_color(youtube_.pressed, Color(palette::kLine), 0);
        lv_obj_set_style_border_width(youtube_.pressed, 1, 0);
    }
    youtube_.pressed = button;
    if (button != nullptr) {
        lv_obj_set_style_border_color(button, Color(palette::kWarning), 0);
        lv_obj_set_style_border_width(button, 3, 0);
    }
}

void OnYouTube(lv_event_t* event) {
    MarkPressed(static_cast<lv_obj_t*>(lv_event_get_target(event)));
    SendTv(&youtube_.job, youtube_.notice, static_cast<const char*>(lv_event_get_user_data(event)),
           -1);
    if (youtube_.job == 0) {
        MarkPressed(nullptr);
    }
}

// Moves a pending job's notice on once the TV task finished it.
bool FollowJob(uint32_t* job, Notice& notice) {
    if (*job == 0) {
        return false;
    }
    std::string error;
    TvJobState state = WebOsTvJobState(*job, &error);
    if (state == TvJobState::kPending) {
        return false;
    }
    *job = 0;
    Feedback feedback = state == TvJobState::kDone     ? Feedback::kDone
                        : state == TvJobState::kFailed ? Feedback::kFailed
                                                       : Feedback::kIdle;
    ShowNotice(notice, feedback, error);
    return true;
}

lv_obj_t* Pill(lv_obj_t* card, const char* text, const char* action) {
    lv_obj_t* pill = Button(card, text, 96, 36, OnTvAction, const_cast<char*>(action));
    lv_obj_set_style_radius(pill, 18, 0);
    return pill;
}

void CreateTvCard(int x, int y, int width) {
    lv_obj_t* card = Card(page_, x, y, width, kTvHeight);
    lv_obj_t* title = Label(card, "Televisor", palette::kText0);
    lv_obj_set_pos(title, kInset + 4, kInset + 8);
    tv_.state = Label(card, "", palette::kText2);
    lv_obj_align_to(tv_.state, title, LV_ALIGN_OUT_RIGHT_MID, 8, 0);

    tv_.off = Pill(card, "Apagar", "off");
    lv_obj_align(tv_.off, LV_ALIGN_TOP_RIGHT, -kInset, kInset);
    tv_.on = Pill(card, "Encender", "on");
    lv_obj_align_to(tv_.on, tv_.off, LV_ALIGN_OUT_LEFT_MID, -8, 0);

    lv_obj_t* readout = Plain(card);
    lv_obj_set_size(readout, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_pos(readout, kInset + 4, 54);
    lv_obj_set_flex_flow(readout, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(readout, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_gap(readout, 6, 0);
    tv_.volume = BigLabel(readout, "--");
    lv_obj_t* unit = Label(readout, "vol", palette::kText2);
    lv_obj_set_style_pad_bottom(unit, 8, 0);
    lv_obj_t* bars = Plain(readout);
    lv_obj_set_size(bars, LV_SIZE_CONTENT, 46);
    lv_obj_set_style_pad_left(bars, 12, 0);
    lv_obj_set_style_pad_bottom(bars, 8, 0);
    lv_obj_set_flex_flow(bars, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bars, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_gap(bars, 5, 0);
    for (int i = 0; i < kVolumeBars; i++) {
        lv_obj_t* bar = Plain(bars);
        lv_obj_set_size(bar, 6, 8 + i * 3);
        lv_obj_set_style_radius(bar, 3, 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        tv_.bars[i] = bar;
    }

    int button_width = (width - 2 * kInset - 2 * 10) / 3;
    int buttons_y = 120;
    tv_.down =
        Button(card, "- Volumen", button_width, 44, OnTvAction, const_cast<char*>("volume_down"));
    lv_obj_set_pos(tv_.down, kInset, buttons_y);
    tv_.up =
        Button(card, "+ Volumen", button_width, 44, OnTvAction, const_cast<char*>("volume_up"));
    lv_obj_set_pos(tv_.up, kInset + button_width + 10, buttons_y);
    tv_.mute = Button(card, "Silencio", button_width, 44, OnTvAction, const_cast<char*>("mute"));
    lv_obj_set_pos(tv_.mute, kInset + 2 * (button_width + 10), buttons_y);
    tv_.mute_label = lv_obj_get_child(tv_.mute, 0);

    tv_.notice = MakeNotice(card, buttons_y + 44 + 12, width);
}

lv_obj_t* RoundButton(lv_obj_t* card, const lv_image_dsc_t* icon, const char* action) {
    lv_obj_t* button =
        Button(card, nullptr, kRoundButton, kRoundButton, OnYouTube, const_cast<char*>(action));
    lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
    lv_obj_t* image = lv_image_create(button);
    lv_image_set_src(image, icon);
    lv_obj_set_style_image_recolor(image, Color(palette::kText0), 0);
    lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
    lv_obj_center(image);
    return button;
}

void CreateYouTubeCard(int x, int y, int width, int height) {
    lv_obj_t* card = Card(page_, x, y, width, height);
    lv_obj_t* title = Label(card, "YouTube en la TV", palette::kText0);
    lv_obj_set_pos(title, kInset + 4, kInset + 4);
    lv_obj_t* hint = Label(card, "Anterior y siguiente de lo que suena", palette::kText2);
    lv_obj_set_pos(hint, kInset + 4, kInset + 30);

    youtube_.previous = RoundButton(card, &belly_icon_previous, "previous_video");
    lv_obj_align(youtube_.previous, LV_ALIGN_TOP_MID, -(kRoundButton / 2 + 16), 74);
    youtube_.next = RoundButton(card, &belly_icon_next, "next_video");
    lv_obj_align(youtube_.next, LV_ALIGN_TOP_MID, kRoundButton / 2 + 16, 74);

    youtube_.notice = MakeNotice(card, 74 + kRoundButton + 14, width);
}

void TickTv() {
    bool ended = FollowJob(&tv_.job, tv_.notice);
    if (FollowJob(&youtube_.job, youtube_.notice)) {
        ended = true;
        MarkPressed(nullptr);
    }
    RenderTv(ended);
    AgeNotice(tv_.notice);
    AgeNotice(youtube_.notice);
}
#endif

void OnTick(lv_timer_t*) {
#ifdef CONFIG_NARSIL_HEAD_LIGHT
    RenderLight(false);
    AgeNotice(light_.notice);
#endif
#ifdef CONFIG_NARSIL_WEBOS_TV
    TickTv();
#endif
}

}  // namespace

void HomeScreenCreate(lv_obj_t* page) {
    if (page == nullptr || page_ != nullptr) {
        return;
    }
    page_ = page;
    lv_obj_set_style_bg_color(page, Color(palette::kSurface0), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_update_layout(page);
    int width = lv_obj_get_width(page) - 2 * kPad;
    int height = lv_obj_get_height(page);
    CreateStrip(width);
    int top = kPad + kStripHeight + kPad;
    int cards_height = height - top - kPad;
#ifdef CONFIG_NARSIL_HEAD_LIGHT
    CreateLightCard(kPad, top, cards_height);
#endif
#ifdef CONFIG_NARSIL_WEBOS_TV
    int right_x = kPad + kLightWidth + kGap;
    int right_width = kPad + width - right_x;
    CreateTvCard(right_x, top, right_width);
    CreateYouTubeCard(right_x, top + kTvHeight + kGap, right_width,
                      cards_height - kTvHeight - kGap);
    RenderTv(true);
#endif
    timer_ = lv_timer_create(OnTick, kTickMs, nullptr);
}

void HomeScreenShown(bool shown) {
    if (timer_ == nullptr) {
        return;
    }
    if (shown) {
        lv_timer_resume(timer_);
        OnTick(timer_);
#ifdef CONFIG_NARSIL_WEBOS_TV
        WebOsTvRefresh();
#endif
    } else {
        lv_timer_pause(timer_);
    }
}

void HomeScreenSetChat(const char* role, const char* content) {
    if (page_ == nullptr || content == nullptr || content[0] == '\0') {
        return;
    }
    bool user = std::strcmp(role, "user") == 0;
    bool assistant = std::strcmp(role, "assistant") == 0;
    if (!user && !assistant) {
        return;
    }
    lv_label_set_text(strip_who_, user ? "Tú" : "Anduril");
    lv_obj_set_style_text_color(strip_who_, Color(user ? palette::kText0 : palette::kAccent), 0);
    lv_label_set_text(strip_text_, content);
}

void HomeScreenSetStatus(const char* status) {
    if (page_ == nullptr || status == nullptr) {
        return;
    }
    lv_label_set_text(strip_status_, status);
}
