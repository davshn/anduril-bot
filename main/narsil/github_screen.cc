#include "narsil/github_screen.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "narsil/anduril_palette.h"
#include "narsil/conversation_strip.h"
#include "narsil/github_client.h"

LV_FONT_DECLARE(font_noto_sans_basic_20_4);

namespace {

using github::Ci;
using github_tab::DetailSnapshot;
using github_tab::Phase;
using github_tab::Snapshot;
namespace palette = anduril_palette::dark;

constexpr uint32_t kCardTop = 0x25321F;
constexpr uint32_t kCardBottom = 0x172015;
constexpr uint32_t kCardBorder = 0x2E3A2A;

constexpr uint32_t kRenderMs = 500;
constexpr int kPad = 12;
constexpr int kGap = 12;
constexpr int kCardRadius = 24;
constexpr int kInset = 20;
constexpr int kButtonRadius = 16;
constexpr int kButtonHeight = 52;
constexpr int kPillHeight = 40;
constexpr int kHeaderHeight = 52;
constexpr int kColumns = 3;
constexpr int kTileHeight = 100;
constexpr int kTileInset = 18;
constexpr int kDot = 14;
constexpr int kSmallDot = 12;
constexpr int kInfoWidth = 440;
constexpr int kSmallLine = 28;
constexpr int kActionGap = 10;
constexpr lv_opa_t kSoftMix = 36;     // 14%: a pill's fill
constexpr lv_opa_t kBorderMix = 115;  // 45%: a pill's border

enum class Pending { kNone, kMerge, kApprove, kChanges };
enum class ButtonKind { kPrimary, kSecondary, kDanger };

lv_color_t Color(uint32_t hex) { return lv_color_hex(hex); }

bool shown_ = false;
lv_obj_t* list_view_ = nullptr;
lv_obj_t* list_status_ = nullptr;
lv_obj_t* grid_ = nullptr;
lv_obj_t* detail_view_ = nullptr;
lv_obj_t* back_ = nullptr;
lv_obj_t* heading_ = nullptr;
lv_obj_t* pills_ = nullptr;
lv_obj_t* info_ = nullptr;
lv_obj_t* actions_ = nullptr;
lv_obj_t* side_ = nullptr;
lv_obj_t* confirm_ = nullptr;
int tile_width_ = 0;
uint32_t list_version_ = UINT32_MAX;
uint32_t detail_version_ = UINT32_MAX;
std::vector<std::pair<std::string, int>> tiles_;
std::string selected_repo_;
int selected_number_ = 0;
Pending pending_ = Pending::kNone;
std::string pending_label_;
github::PullRequest shown_pr_;
github::PullRequest pending_pr_;

uint32_t CiColor(Ci ci) {
    switch (ci) {
        case Ci::kSuccess:
            return palette::kSuccess;
        case Ci::kFailure:
            return palette::kDanger;
        case Ci::kPending:
            return palette::kWarning;
        default:
            return palette::kText2;
    }
}

const char* CiText(Ci ci) {
    switch (ci) {
        case Ci::kSuccess:
            return "CI en verde";
        case Ci::kFailure:
            return "CI en rojo";
        case Ci::kPending:
            return "CI corriendo";
        case Ci::kUnknown:
            return "CI sin datos";
        default:
            return "sin CI";
    }
}

std::string MergeStateText(const std::string& state) {
    if (state == "CLEAN" || state == "HAS_HOOKS")
        return "listo para merge";
    if (state == "UNSTABLE")
        return "checks fallando";
    if (state == "BLOCKED")
        return "bloqueado";
    if (state == "BEHIND")
        return "atrasado";
    if (state == "DIRTY")
        return "con conflictos";
    if (state == "DRAFT")
        return "borrador";
    return "merge sin calcular";
}

std::string ShortRepo(const std::string& repo) {
    size_t slash = repo.find('/');
    return slash == std::string::npos ? repo : repo.substr(slash + 1);
}

std::string Number(int number) { return "#" + std::to_string(number); }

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
lv_obj_t* Card(lv_obj_t* parent, int radius) {
    lv_obj_t* card = Plain(parent);
    lv_obj_set_style_radius(card, radius, 0);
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

// Card text is smaller than the theme's 30 px font. This font is compiled into flash and never
// freed, unlike the theme's, which the assets replace.
lv_obj_t* SmallLabel(lv_obj_t* parent, const std::string& text, uint32_t color) {
    lv_obj_t* label = Label(parent, text, color);
    lv_obj_set_style_text_font(label, &font_noto_sans_basic_20_4, 0);
    return label;
}

void Wraps(lv_obj_t* label) {
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
}

// One line that ends in dots when it does not fit; dots need a fixed height. A label in the
// theme's font takes its row's height, since the assets may change that font's size.
void Clips(lv_obj_t* label, int32_t height) {
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(label, height);
}

void ClipsInRow(lv_obj_t* label, int32_t height) {
    Clips(label, height);
    lv_obj_set_flex_grow(label, 1);
}

lv_obj_t* Dot(lv_obj_t* parent, Ci ci, int size) {
    lv_obj_t* dot = Plain(parent);
    lv_obj_set_size(dot, size, size);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, Color(CiColor(ci)), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    return dot;
}

// A status pill: the tone's text on a soft fill of it, with a stronger border.
lv_obj_t* Pill(lv_obj_t* parent, const std::string& text, uint32_t tone) {
    lv_obj_t* pill = Plain(parent);
    lv_obj_set_size(pill, LV_SIZE_CONTENT, kPillHeight);
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(pill, 16, 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(pill, lv_color_mix(Color(tone), Color(palette::kSurface0), kSoftMix),
                              0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_border_color(
        pill, lv_color_mix(Color(tone), Color(palette::kSurface0), kBorderMix), 0);
    lv_obj_center(SmallLabel(pill, text, tone));
    return pill;
}

// The home screen's buttons; primary is the accent fill and destructive an outline in danger.
lv_obj_t* Button(lv_obj_t* parent, const char* text, ButtonKind kind, lv_event_cb_t on_click) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_size(button, LV_SIZE_CONTENT, kButtonHeight);
    lv_obj_set_style_min_width(button, 96, 0);
    lv_obj_set_style_radius(button, kButtonRadius, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_hor(button, 14, 0);
    lv_obj_set_style_pad_ver(button, 0, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    uint32_t fill = palette::kSurface3;
    uint32_t border = palette::kLine;
    uint32_t text_color = palette::kText0;
    if (kind == ButtonKind::kPrimary) {
        fill = border = palette::kAccent;
        text_color = palette::kOnAccent;
    } else if (kind == ButtonKind::kDanger) {
        border = text_color = palette::kDanger;
    }
    lv_obj_set_style_bg_color(button, Color(fill), 0);
    lv_obj_set_style_bg_color(button, Color(palette::kSelected), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(button, Color(fill), LV_STATE_DISABLED);
    lv_obj_set_style_opa(button, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_border_color(button, Color(border), 0);
    lv_obj_center(SmallLabel(button, text, text_color));
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, nullptr);
    return button;
}

// One of LVGL's symbols, which only its built-in Montserrat fonts carry.
lv_obj_t* IconButton(lv_obj_t* parent, const char* symbol, lv_event_cb_t on_click) {
    lv_obj_t* button = Button(parent, "", ButtonKind::kSecondary, on_click);
    lv_obj_set_style_min_width(button, 0, 0);
    lv_obj_set_width(button, 64);
    lv_obj_t* icon = lv_obj_get_child(button, 0);
    lv_label_set_text(icon, symbol);
    lv_obj_set_style_text_font(icon, &lv_font_montserrat_24, 0);
    return button;
}

void CloseConfirm() {
    if (confirm_ != nullptr) {
        // Async: this also runs from the dialog's own button handlers.
        lv_obj_delete_async(confirm_);
        confirm_ = nullptr;
    }
    pending_ = Pending::kNone;
    pending_pr_ = github::PullRequest{};
}

void OnConfirmYes(lv_event_t*) {
    Pending action = pending_;
    github::PullRequest pr = pending_pr_;
    CloseConfirm();
    switch (action) {
        case Pending::kMerge:
            github_tab::RequestMerge(pr);
            break;
        case Pending::kApprove:
            github_tab::RequestReview(pr, github::ReviewEvent::kApprove);
            break;
        case Pending::kChanges:
            github_tab::RequestReview(pr, github::ReviewEvent::kRequestChanges);
            break;
        case Pending::kNone:
            break;
    }
}

void OnConfirmNo(lv_event_t*) { CloseConfirm(); }

// Every action that changes GitHub goes through this dialog, bound to the pull request on screen
// when it opened. It lives on the screen, over the strip and the rail.
void AskConfirm(Pending action, const std::string& question) {
    CloseConfirm();
    if (shown_pr_.id.empty()) {
        return;
    }
    pending_ = action;
    pending_pr_ = shown_pr_;
    confirm_ = Plain(lv_screen_active());
    lv_obj_add_flag(confirm_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(confirm_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(confirm_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(confirm_, LV_OPA_60, 0);

    lv_obj_t* box = Card(confirm_, kCardRadius);
    lv_obj_set_size(box, 520, LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(box, 28, 0);
    lv_obj_set_style_pad_gap(box, 24, 0);
    Wraps(Label(box, question, palette::kText0));
    lv_obj_t* buttons = Row(box, kGap);
    lv_obj_set_size(buttons, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Button(buttons, "Cancelar", ButtonKind::kSecondary, OnConfirmNo);
    Button(buttons, "Sí", action == Pending::kChanges ? ButtonKind::kDanger : ButtonKind::kPrimary,
           OnConfirmYes);
}

void OnMerge(lv_event_t*) {
    AskConfirm(Pending::kMerge,
               "¿Hacer merge de " + pending_label_ + "? " + CiText(shown_pr_.ci) + ".");
}
void OnApprove(lv_event_t*) { AskConfirm(Pending::kApprove, "¿Aprobar " + pending_label_ + "?"); }
void OnChanges(lv_event_t*) {
    AskConfirm(Pending::kChanges, "¿Pedir cambios en " + pending_label_ + "?");
}
void OnRefresh(lv_event_t*) { github_tab::RequestRefresh(); }

void ShowList() {
    SetShown(detail_view_, false);
    SetShown(list_view_, true);
}

void OnBack(lv_event_t*) {
    CloseConfirm();
    github_tab::CloseDetail();
    selected_repo_.clear();
    selected_number_ = 0;
    ShowList();
}

void OnTileClicked(lv_event_t* event) {
    size_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index >= tiles_.size()) {
        return;
    }
    selected_repo_ = tiles_[index].first;
    selected_number_ = tiles_[index].second;
    github_tab::OpenDetail(selected_repo_, selected_number_);
    detail_version_ = UINT32_MAX;
}

// A pull request in the list: its repository, its number and a dot with its CI.
void AddTile(const github::PullRequest& pr) {
    lv_obj_t* tile = Card(grid_, 20);
    lv_obj_set_size(tile, tile_width_, kTileHeight);
    lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_color(tile, Color(palette::kAccent), LV_STATE_PRESSED);
    lv_obj_add_event_cb(tile, OnTileClicked, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(tiles_.size())));
    tiles_.emplace_back(pr.repo, pr.number);

    lv_obj_t* repo = SmallLabel(tile, ShortRepo(pr.repo), palette::kText1);
    lv_obj_set_width(repo, tile_width_ - 2 * kTileInset);
    Clips(repo, kSmallLine);
    lv_obj_set_pos(repo, kTileInset, 12);
    lv_obj_t* number = Label(tile, Number(pr.number), pr.draft ? palette::kText2 : palette::kText0);
    lv_obj_set_pos(number, kTileInset, 44);
    lv_obj_t* dot = Dot(tile, pr.ci, kDot);
    lv_obj_align(dot, LV_ALIGN_TOP_RIGHT, -kTileInset, 44 + 21 - kDot / 2);
    if (pr.draft) {
        lv_obj_t* draft = SmallLabel(tile, "borrador", palette::kText2);
        lv_obj_align_to(draft, dot, LV_ALIGN_OUT_LEFT_MID, -10, 0);
    }
}

void RenderList(const Snapshot& s) {
    std::string status;
    switch (s.phase) {
        case Phase::kNoToken:
            status = "falta el token";
            break;
        case Phase::kLoading:
            status = "consultando...";
            break;
        case Phase::kError:
            status = "sin conexión";
            break;
        case Phase::kReady:
            status = s.prs.empty() ? "ninguno abierto" : std::to_string(s.prs.size()) + " abiertos";
            break;
    }
    lv_label_set_text(list_status_, status.c_str());

    lv_obj_clean(grid_);
    tiles_.clear();
    std::string message = s.phase == Phase::kNoToken ? "Falta el token de GitHub."
                          : s.phase == Phase::kError ? s.message
                                                     : "";
    if (!s.notice.empty()) {
        message = s.notice + (message.empty() ? "" : " " + message);
    }
    if (s.prs.empty() && message.empty() && s.phase == Phase::kReady) {
        message = "No hay pull requests abiertos.";
    }
    // Above the cards, where a notice such as "Merge hecho" stays in view.
    if (!message.empty()) {
        lv_obj_t* note = Card(grid_, 20);
        lv_obj_set_size(note, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(note, kInset, 0);
        Wraps(SmallLabel(note, message,
                         s.phase == Phase::kError ? palette::kWarning : palette::kText1));
    }
    for (const auto& pr : s.prs) {
        AddTile(pr);
    }
}

void Section(lv_obj_t* parent, const char* title) {
    lv_obj_t* label = SmallLabel(parent, title, palette::kText2);
    lv_obj_set_style_pad_top(label, 6, 0);
}

void RenderSide(const github::Detail& detail) {
    if (detail.checks.empty() && detail.comments.empty()) {
        Wraps(SmallLabel(side_, "Sin checks ni comentarios.", palette::kText2));
        return;
    }
    if (!detail.checks.empty()) {
        Section(side_, "Checks");
        for (const auto& check : detail.checks) {
            lv_obj_t* row = Row(side_, 10);
            lv_obj_set_size(row, LV_PCT(100), kSmallLine);
            Dot(row, check.state, kSmallDot);
            ClipsInRow(SmallLabel(row, check.name, palette::kText1), kSmallLine);
        }
    }
    if (!detail.comments.empty()) {
        Section(side_, "Últimos comentarios");
        for (const auto& comment : detail.comments) {
            lv_obj_t* block = Column(side_, 0);
            lv_obj_set_size(block, LV_PCT(100), LV_SIZE_CONTENT);
            lv_obj_set_style_pad_bottom(block, 6, 0);
            SmallLabel(block, comment.author, palette::kAccent);
            Wraps(SmallLabel(block, comment.text, palette::kText0));
        }
    }
}

void RenderDetail(const DetailSnapshot& d, const Snapshot& s) {
    bool loaded = d.open && d.detail.has_value();
    shown_pr_ = loaded ? d.detail->pr : github::PullRequest{};
    // A dialog asked about one pull request must not stay up once another one shows.
    if (confirm_ != nullptr && shown_pr_.id != pending_pr_.id) {
        CloseConfirm();
    }
    if (!d.open) {
        selected_repo_.clear();
        selected_number_ = 0;
        ShowList();
        return;
    }
    SetShown(list_view_, false);
    SetShown(detail_view_, true);
    // A merge or review on its way finishes on this view, where its outcome shows.
    if (d.busy) {
        lv_obj_add_state(back_, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(back_, LV_STATE_DISABLED);
    }
    lv_obj_clean(pills_);
    lv_obj_clean(info_);
    lv_obj_clean(actions_);
    lv_obj_clean(side_);
    lv_obj_scroll_to_y(info_, 0, LV_ANIM_OFF);
    lv_obj_scroll_to_y(side_, 0, LV_ANIM_OFF);
    // One line of the theme's font, read now: the assets may have changed its size since setup.
    lv_obj_set_height(heading_,
                      lv_font_get_line_height(lv_obj_get_style_text_font(heading_, LV_PART_MAIN)));
    std::string heading =
        selected_repo_.empty() ? "" : ShortRepo(selected_repo_) + " " + Number(selected_number_);
    if (!loaded) {
        lv_label_set_text(heading_, heading.c_str());
        Wraps(SmallLabel(info_, d.loading ? "Cargando..." : d.message, palette::kText2));
        return;
    }
    const github::Detail& detail = *d.detail;
    const github::PullRequest& pr = detail.pr;
    heading = ShortRepo(pr.repo) + " " + Number(pr.number);
    lv_label_set_text(heading_, heading.c_str());
    pending_label_ = heading;

    Pill(pills_, CiText(pr.ci), CiColor(pr.ci));
    bool mergeable = github::CanMerge(pr);
    std::string state = pr.draft ? "DRAFT" : detail.merge_state;
    bool clean = state == "CLEAN" || state == "HAS_HOOKS";
    Pill(pills_, MergeStateText(state), clean ? palette::kAccent : palette::kWarning);

    Wraps(Label(info_, pr.title, palette::kText0));
    Wraps(SmallLabel(info_, pr.repo + (pr.author.empty() ? "" : " · de " + pr.author),
                     palette::kText2));
    if (!d.message.empty()) {
        Wraps(SmallLabel(info_, d.message, palette::kWarning));
    }

    if (d.busy) {
        SmallLabel(actions_, "Enviando a GitHub...", palette::kWarning);
    } else {
        if (mergeable) {
            Button(actions_, "Merge", ButtonKind::kPrimary, OnMerge);
        }
        if (github::CanReview(pr, s.login)) {
            Button(actions_, "Aprobar", ButtonKind::kSecondary, OnApprove);
            Button(actions_, "Pedir cambios", ButtonKind::kDanger, OnChanges);
        }
    }
    RenderSide(detail);
}

void OnRenderTimer(lv_timer_t*) {
    if (!shown_) {
        return;
    }
    Snapshot s = github_tab::GetSnapshot();
    DetailSnapshot d = github_tab::GetDetail();
    if (d.version != detail_version_) {
        detail_version_ = d.version;
        RenderDetail(d, s);
    }
    if (s.version != list_version_) {
        list_version_ = s.version;
        RenderList(s);
    }
}

void CreateListView(lv_obj_t* page, int width, int height) {
    list_view_ = Plain(page);
    lv_obj_set_pos(list_view_, kPad, kConversationStripBottom);
    lv_obj_set_size(list_view_, width, height);

    lv_obj_t* header = Row(list_view_, kGap);
    lv_obj_set_size(header, width, kHeaderHeight);
    lv_obj_set_style_pad_left(header, 8, 0);
    Label(header, "Pull requests", palette::kText0);
    list_status_ = SmallLabel(header, "", palette::kText2);
    ClipsInRow(list_status_, kSmallLine);
    IconButton(header, LV_SYMBOL_REFRESH, OnRefresh);

    grid_ = Row(list_view_, kGap);
    lv_obj_set_flex_flow(grid_, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_pos(grid_, 0, kHeaderHeight + kGap);
    lv_obj_set_size(grid_, width, height - kHeaderHeight - kGap);
    Scrolls(grid_);
    tile_width_ = (width - (kColumns - 1) * kGap) / kColumns;
}

void CreateDetailView(lv_obj_t* page, int width, int height) {
    detail_view_ = Plain(page);
    lv_obj_set_pos(detail_view_, kPad, kConversationStripBottom);
    lv_obj_set_size(detail_view_, width, height);
    lv_obj_add_flag(detail_view_, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t* header = Row(detail_view_, kGap);
    lv_obj_set_size(header, width, kHeaderHeight);
    back_ = IconButton(header, LV_SYMBOL_LEFT, OnBack);
    heading_ = Label(header, "", palette::kText0);
    ClipsInRow(heading_, LV_PCT(100));
    pills_ = Row(header, 8);
    lv_obj_set_size(pills_, LV_SIZE_CONTENT, kPillHeight);

    int top = kHeaderHeight + kGap;
    int card_height = height - top;
    lv_obj_t* card = Card(detail_view_, kCardRadius);
    lv_obj_set_pos(card, 0, top);
    lv_obj_set_size(card, kInfoWidth, card_height);
    info_ = Column(card, 8);
    lv_obj_set_pos(info_, kInset, 18);
    lv_obj_set_size(info_, kInfoWidth - 2 * kInset, card_height - 18 - kButtonHeight - 2 * kInset);
    Scrolls(info_);
    actions_ = Row(card, kActionGap);
    lv_obj_set_pos(actions_, kInset, card_height - kInset - kButtonHeight - 2);
    lv_obj_set_size(actions_, kInfoWidth - 2 * kInset, kButtonHeight);

    lv_obj_t* side_card = Card(detail_view_, kCardRadius);
    lv_obj_set_pos(side_card, kInfoWidth + kGap, top);
    lv_obj_set_size(side_card, width - kInfoWidth - kGap, card_height);
    side_ = Column(side_card, 4);
    lv_obj_set_pos(side_, kInset, 14);
    lv_obj_set_size(side_, width - kInfoWidth - kGap - 2 * kInset, card_height - 14 - kInset);
    Scrolls(side_);
}

}  // namespace

void GitHubScreenCreate(lv_obj_t* page) {
    if (page == nullptr || list_view_ != nullptr) {
        return;
    }
    lv_obj_set_style_bg_color(page, Color(palette::kSurface0), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_update_layout(page);
    int width = lv_obj_get_width(page) - 2 * kPad;
    int height = lv_obj_get_height(page) - kConversationStripBottom - kPad;
    CreateListView(page, width, height);
    CreateDetailView(page, width, height);
    lv_timer_create(OnRenderTimer, kRenderMs, nullptr);
}

void GitHubScreenShown(bool shown) {
    shown_ = shown;
    if (!shown) {
        CloseConfirm();
    } else {
        list_version_ = UINT32_MAX;
        detail_version_ = UINT32_MAX;
    }
    github_tab::SetScreenVisible(shown);
}
