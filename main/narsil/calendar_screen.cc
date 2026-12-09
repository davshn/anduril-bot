#include "narsil/calendar_screen.h"

#include <array>
#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

#include "narsil/anduril_palette.h"
#include "narsil/calendar_client.h"
#include "narsil/calendar_feeds.h"
#include "narsil/calendar_view.h"
#include "narsil/conversation_strip.h"
#include "narsil/holidays.h"

LV_FONT_DECLARE(font_noto_sans_basic_20_4);

namespace {

using calendar_tab::Phase;
using calendar_tab::Snapshot;
using calendar_view::Date;
namespace palette = anduril_palette::dark;

constexpr uint32_t kCardTop = 0x25321F;
constexpr uint32_t kCardBottom = 0x172015;
constexpr uint32_t kCardBorder = 0x2E3A2A;

constexpr uint32_t kRenderMs = 500;
constexpr int kPad = 12;
constexpr int kGap = 12;
constexpr int kCardRadius = 24;
constexpr int kHeaderHeight = 52;
constexpr int kButtonRadius = 16;
constexpr int kButtonHeight = 52;
constexpr int kGridWidth = 420;
constexpr int kGridInset = 10;
constexpr int kWeekdayHeight = 24;
constexpr int kCellGap = 2;
constexpr int kCellRadius = 12;
constexpr int kMarkDot = 8;
constexpr int kDayInset = 16;
constexpr int kSmallLine = 28;
constexpr int kTitleWidth = 250;
constexpr int kColorBar = 4;
// The belly's clock reads 1970 until the server first sets it.
constexpr int kFirstValidYear = 2025;

const char* const kWeekdayLetters[] = {"L", "M", "M", "J", "V", "S", "D"};

struct Cell {
    lv_obj_t* box = nullptr;
    lv_obj_t* number = nullptr;
    std::array<lv_obj_t*, calendar_feeds::kMaxCalendars> dots{};
};

bool shown_ = false;
lv_obj_t* title_ = nullptr;
lv_obj_t* status_ = nullptr;
lv_obj_t* day_title_ = nullptr;
lv_obj_t* day_list_ = nullptr;
lv_obj_t* legend_ = nullptr;
std::array<Cell, calendar_view::kGridDays> cells_;
int shown_year_ = 0;
int shown_month_ = 0;
Date first_;
Date selected_;
Date today_;
uint32_t rendered_version_ = UINT32_MAX;
bool dirty_ = true;
// The day the list was last drawn for, to scroll a new day's list back to its top.
Date listed_day_;

lv_color_t Color(uint32_t hex) { return lv_color_hex(hex); }

void SetShown(lv_obj_t* obj, bool shown) {
    if (shown) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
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

lv_obj_t* Column(lv_obj_t* parent, int gap) {
    lv_obj_t* box = Plain(parent);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(box, gap, 0);
    return box;
}

lv_obj_t* Row(lv_obj_t* parent, int gap) {
    lv_obj_t* box = Plain(parent);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_gap(box, gap, 0);
    return box;
}

void Scrolls(lv_obj_t* obj) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(obj, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_width(obj, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(obj, 2, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(obj, Color(palette::kText2), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(obj, LV_OPA_60, LV_PART_SCROLLBAR);
}

// The home screen's card: large corners and a soft vertical gradient.
lv_obj_t* Card(lv_obj_t* parent) {
    lv_obj_t* card = Plain(parent);
    lv_obj_set_style_radius(card, kCardRadius, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(card, Color(kCardTop), 0);
    lv_obj_set_style_bg_grad_color(card, Color(kCardBottom), 0);
    lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, Color(kCardBorder), 0);
    return card;
}

lv_obj_t* Label(lv_obj_t* parent, const std::string& text, uint32_t color) {
    lv_obj_t* label = lv_label_create(parent);
    lv_label_set_text(label, text.c_str());
    lv_obj_set_style_text_color(label, Color(color), 0);
    return label;
}

// Smaller than the theme's 30 px font; compiled into flash and never freed, unlike the theme's.
lv_obj_t* SmallLabel(lv_obj_t* parent, const std::string& text, uint32_t color) {
    lv_obj_t* label = Label(parent, text, color);
    lv_obj_set_style_text_font(label, &font_noto_sans_basic_20_4, 0);
    return label;
}

void Wraps(lv_obj_t* label) {
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
}

void Clips(lv_obj_t* label, int32_t height) {
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(label, height);
}

lv_obj_t* Dot(lv_obj_t* parent, uint32_t color, int size) {
    lv_obj_t* dot = Plain(parent);
    lv_obj_set_size(dot, size, size);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, Color(color), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    return dot;
}

// One of LVGL's symbols, which only its built-in Montserrat fonts carry, on the home screen's
// secondary button.
lv_obj_t* IconButton(lv_obj_t* parent, const char* symbol, lv_event_cb_t on_click) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_size(button, 64, kButtonHeight);
    lv_obj_set_style_radius(button, kButtonRadius, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, Color(palette::kLine), 0);
    lv_obj_set_style_bg_color(button, Color(palette::kSurface3), 0);
    lv_obj_set_style_bg_color(button, Color(palette::kSelected), LV_STATE_PRESSED);
    lv_obj_t* icon = Label(button, symbol, palette::kText0);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_24, 0);
    lv_obj_center(icon);
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, nullptr);
    return button;
}

void Render();

Date Today() { return calendar_view::DateOf(static_cast<int64_t>(time(nullptr))); }

bool ClockSet(const Date& today) { return today.year >= kFirstValidYear; }

void GoToMonth(int year, int month, const Date& selected) {
    shown_year_ = year;
    shown_month_ = month;
    selected_ = selected;
    int64_t from = 0;
    int64_t to = 0;
    calendar_feeds::MonthWindow(year, month, &from, &to);
    first_ = calendar_view::DateOf(from);
    dirty_ = true;
    calendar_tab::ShowMonth(year, month);
}

// Moves `months` from the month on screen, selecting today when it is there.
void StepMonth(int months) {
    int index = shown_year_ * 12 + (shown_month_ - 1) + months;
    int year = index / 12;
    int month = index % 12 + 1;
    Date selected{year, month, 1};
    if (today_.year == year && today_.month == month) {
        selected = today_;
    }
    GoToMonth(year, month, selected);
}

void OnPrevious(lv_event_t*) {
    if (shown_year_ != 0) {
        StepMonth(-1);
        Render();
    }
}

void OnNext(lv_event_t*) {
    if (shown_year_ != 0) {
        StepMonth(1);
        Render();
    }
}

void OnRefresh(lv_event_t*) { calendar_tab::RequestRefresh(); }

void OnCell(lv_event_t* event) {
    int index = static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
    if (shown_year_ == 0 || index < 0 || index >= calendar_view::kGridDays) {
        return;
    }
    Date date = calendar_view::AddDays(first_, index);
    if (date.year != shown_year_ || date.month != shown_month_) {
        GoToMonth(date.year, date.month, date);
    } else {
        selected_ = date;
        dirty_ = true;
    }
    Render();
}

std::string StatusText(const Snapshot& s, bool month_loaded) {
    switch (s.phase) {
        case Phase::kNoCalendars:
            return "sin calendarios";
        case Phase::kLoading:
            return "cargando...";
        case Phase::kIdle:
            return "";
        case Phase::kReady:
            break;
    }
    if (!month_loaded) {
        return "cargando...";
    }
    for (const auto& source : s.calendars) {
        if (!source.name.empty() && !source.error.empty()) {
            return "con errores";
        }
    }
    return "";
}

void RenderGrid(const Snapshot& s, bool month_loaded) {
    std::array<uint8_t, calendar_view::kGridDays> marks{};
    if (month_loaded) {
        marks = calendar_view::GridMarks(s.from, s.events);
    }
    for (int i = 0; i < calendar_view::kGridDays; i++) {
        const Cell& cell = cells_[i];
        Date date = calendar_view::AddDays(first_, i);
        bool in_month = date.month == shown_month_;
        bool holiday = !holidays::On(date.year, date.month, date.day).empty();
        lv_label_set_text(cell.number, std::to_string(date.day).c_str());
        uint32_t color = holiday ? palette::kDanger : palette::kText0;
        lv_obj_set_style_text_color(cell.number, Color(color), 0);
        lv_obj_set_style_text_opa(cell.number, in_month ? LV_OPA_COVER : LV_OPA_40, 0);
        bool selected = date == selected_;
        lv_obj_set_style_bg_opa(cell.box, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(cell.box, date == today_ ? 2 : 0, 0);
        for (int c = 0; c < calendar_feeds::kMaxCalendars; c++) {
            bool marked = (marks[i] >> c & 1) != 0 && c < static_cast<int>(s.calendars.size());
            SetShown(cell.dots[c], marked);
            if (marked) {
                lv_obj_set_style_bg_color(cell.dots[c], Color(s.calendars[c].color), 0);
                lv_obj_set_style_bg_opa(cell.dots[c], in_month ? LV_OPA_COVER : LV_OPA_40, 0);
            }
        }
    }
}

void Note(const std::string& text, uint32_t color) { Wraps(SmallLabel(day_list_, text, color)); }

void AddEvent(const calendar_view::Item& item, const Snapshot& s) {
    lv_obj_t* row = Row(day_list_, 0);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    uint32_t color = item.calendar < static_cast<int>(s.calendars.size())
                         ? s.calendars[item.calendar].color
                         : palette::kText2;
    // A bar of the calendar's color down the left of the event, as tall as its text.
    lv_obj_t* text = Column(row, 0);
    lv_obj_set_height(text, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(text, 1);
    lv_obj_set_style_border_side(text, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(text, kColorBar, 0);
    lv_obj_set_style_border_color(text, Color(color), 0);
    lv_obj_set_style_pad_left(text, 10, 0);
    SmallLabel(text, calendar_view::TimeOnDay(item, selected_), palette::kText2);
    const std::string& summary = item.event.summary;
    Wraps(SmallLabel(text, summary.empty() ? "(sin título)" : summary, palette::kText0));
}

void RenderDay(const Snapshot& s, bool month_loaded) {
    lv_label_set_text(day_title_, calendar_view::DayTitle(selected_).c_str());
    lv_obj_clean(day_list_);
    for (const char* name : holidays::On(selected_.year, selected_.month, selected_.day)) {
        lv_obj_t* row = Row(day_list_, 8);
        lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
        Dot(row, palette::kDanger, kMarkDot);
        lv_obj_t* label = SmallLabel(row, std::string("Festivo: ") + name, palette::kDanger);
        lv_obj_set_flex_grow(label, 1);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    }

    if (s.phase == Phase::kNoCalendars) {
        Note("Sin calendarios. Cárgalos por USB con provision-calendars.ps1.", palette::kText2);
    } else if (!month_loaded) {
        Note("Cargando calendarios...", palette::kText2);
    } else {
        std::vector<calendar_view::Item> items = calendar_view::OnDay(selected_, s.events);
        for (const auto& item : items) {
            AddEvent(item, s);
        }
        if (items.empty()) {
            Note("Sin eventos.", palette::kText2);
        }
        for (const auto& source : s.calendars) {
            if (!source.name.empty() && !source.error.empty()) {
                Note(source.name + ": " + source.error, palette::kWarning);
            }
        }
    }

    lv_obj_clean(legend_);
    for (const auto& source : s.calendars) {
        if (source.name.empty()) {
            continue;
        }
        lv_obj_t* row = Row(legend_, 8);
        lv_obj_set_size(row, LV_PCT(100), kSmallLine);
        Dot(row, source.color, kMarkDot + 2);
        lv_obj_t* name = SmallLabel(row, source.name, palette::kText1);
        Clips(name, kSmallLine);
        lv_obj_set_flex_grow(name, 1);
    }
    if (!(listed_day_ == selected_)) {
        listed_day_ = selected_;
        lv_obj_scroll_to_y(day_list_, 0, LV_ANIM_OFF);
    }
}

void Render() {
    Snapshot s = calendar_tab::GetSnapshot();
    rendered_version_ = s.version;
    dirty_ = false;
    bool month_loaded = s.year == shown_year_ && s.month == shown_month_;
    lv_label_set_text(title_, calendar_view::MonthTitle(shown_year_, shown_month_).c_str());
    // One line of the theme's font, read now: the assets may have changed its size since setup.
    Clips(title_, lv_font_get_line_height(lv_obj_get_style_text_font(title_, LV_PART_MAIN)));
    lv_label_set_text(status_, StatusText(s, month_loaded).c_str());
    RenderGrid(s, month_loaded);
    RenderDay(s, month_loaded);
}

// Picks today's month once the belly's clock is set, follows the date and redraws what changed.
void Tick() {
    if (!shown_) {
        return;
    }
    Date today = Today();
    if (!ClockSet(today)) {
        return;
    }
    if (shown_year_ == 0) {
        today_ = today;
        GoToMonth(today.year, today.month, today);
    } else if (!(today == today_)) {
        today_ = today;
        dirty_ = true;
    }
    if (dirty_ || calendar_tab::GetSnapshotVersion() != rendered_version_) {
        Render();
    }
}

void OnRenderTimer(lv_timer_t*) { Tick(); }

void CreateHeader(lv_obj_t* page, int width) {
    lv_obj_t* header = Row(page, kGap);
    lv_obj_set_pos(header, kPad, kConversationStripBottom);
    lv_obj_set_size(header, width, kHeaderHeight);
    IconButton(header, LV_SYMBOL_LEFT, OnPrevious);
    title_ = Label(header, "", palette::kText0);
    lv_obj_set_width(title_, kTitleWidth);
    lv_obj_set_style_text_align(title_, LV_TEXT_ALIGN_CENTER, 0);
    IconButton(header, LV_SYMBOL_RIGHT, OnNext);
    status_ = SmallLabel(header, "", palette::kText2);
    Clips(status_, kSmallLine);
    lv_obj_set_flex_grow(status_, 1);
    lv_obj_set_style_text_align(status_, LV_TEXT_ALIGN_RIGHT, 0);
    IconButton(header, LV_SYMBOL_REFRESH, OnRefresh);
}

void CreateGrid(lv_obj_t* page, int top, int height) {
    lv_obj_t* card = Card(page);
    lv_obj_set_pos(card, kPad, top);
    lv_obj_set_size(card, kGridWidth, height);

    int inner = kGridWidth - 2 * kGridInset;
    int cell_width = (inner - 6 * kCellGap) / 7;
    int cell_height = (height - 2 * kGridInset - kWeekdayHeight - 6 * kCellGap) / 6;
    for (int column = 0; column < 7; column++) {
        lv_obj_t* letter = SmallLabel(card, kWeekdayLetters[column], palette::kText2);
        lv_obj_set_width(letter, cell_width);
        lv_obj_set_style_text_align(letter, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(letter, kGridInset + column * (cell_width + kCellGap), kGridInset - 4);
    }
    for (int i = 0; i < calendar_view::kGridDays; i++) {
        Cell& cell = cells_[i];
        cell.box = Plain(card);
        lv_obj_set_size(cell.box, cell_width, cell_height);
        lv_obj_set_pos(cell.box, kGridInset + (i % 7) * (cell_width + kCellGap),
                       kGridInset + kWeekdayHeight + (i / 7) * (cell_height + kCellGap));
        lv_obj_set_style_radius(cell.box, kCellRadius, 0);
        lv_obj_set_style_bg_color(cell.box, Color(palette::kSelected), 0);
        lv_obj_set_style_border_color(cell.box, Color(palette::kAccent), 0);
        lv_obj_add_flag(cell.box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(cell.box, LV_OPA_50, LV_STATE_PRESSED);
        lv_obj_add_event_cb(cell.box, OnCell, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<uintptr_t>(i)));

        cell.number = SmallLabel(cell.box, "", palette::kText0);
        lv_obj_align(cell.number, LV_ALIGN_TOP_MID, 0, 4);
        lv_obj_t* dots = Row(cell.box, 3);
        lv_obj_set_size(dots, LV_SIZE_CONTENT, kMarkDot);
        lv_obj_align(dots, LV_ALIGN_BOTTOM_MID, 0, -6);
        for (auto& dot : cell.dots) {
            dot = Dot(dots, palette::kText2, kMarkDot);
            lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void CreateDay(lv_obj_t* page, int left, int top, int width, int height) {
    lv_obj_t* card = Card(page);
    lv_obj_set_pos(card, left, top);
    lv_obj_set_size(card, width, height);

    lv_obj_t* column = Column(card, 10);
    lv_obj_set_pos(column, kDayInset, kDayInset);
    lv_obj_set_size(column, width - 2 * kDayInset, height - 2 * kDayInset);
    day_title_ = SmallLabel(column, "", palette::kText0);
    Wraps(day_title_);
    day_list_ = Column(column, 10);
    lv_obj_set_width(day_list_, LV_PCT(100));
    lv_obj_set_flex_grow(day_list_, 1);
    Scrolls(day_list_);
    legend_ = Column(column, 2);
    lv_obj_set_size(legend_, LV_PCT(100), LV_SIZE_CONTENT);
}

}  // namespace

void CalendarScreenCreate(lv_obj_t* page) {
    if (page == nullptr || title_ != nullptr) {
        return;
    }
    lv_obj_set_style_bg_color(page, Color(palette::kSurface0), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_update_layout(page);
    int width = lv_obj_get_width(page) - 2 * kPad;
    int top = kConversationStripBottom + kHeaderHeight + kGap;
    int height = lv_obj_get_height(page) - top - kPad;
    CreateHeader(page, width);
    CreateGrid(page, top, height);
    CreateDay(page, kPad + kGridWidth + kGap, top, width - kGridWidth - kGap, height);
    lv_timer_create(OnRenderTimer, kRenderMs, nullptr);
}

void CalendarScreenShown(bool shown) {
    shown_ = shown;
    if (shown) {
        dirty_ = true;
        if (shown_year_ != 0) {
            calendar_tab::ShowMonth(shown_year_, shown_month_);
        }
    }
    calendar_tab::SetScreenVisible(shown);
    Tick();
}
