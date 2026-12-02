#include "narsil/github_screen.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "narsil/anduril_palette.h"
#include "narsil/github_client.h"

namespace {

using github::Ci;
using github_tab::DetailSnapshot;
using github_tab::Phase;
using github_tab::Snapshot;
namespace palette = anduril_palette::dark;

constexpr uint32_t kRenderMs = 500;
constexpr int kPad = 12;
constexpr int kListWidth = 300;
constexpr int kDot = 16;
constexpr int kMinTouch = 48;
constexpr int kStripe = 3;
constexpr size_t kMaxTitleChars = 60;
constexpr lv_opa_t kSoftMix = 36;     // 14%: a pill's fill
constexpr lv_opa_t kBorderMix = 115;  // 45%: a pill's border

enum class Pending { kNone, kMerge, kApprove, kChanges };
enum class ButtonKind { kPrimary, kSecondary, kDanger };

lv_color_t Color(uint32_t hex) { return lv_color_hex(hex); }

bool shown_ = false;
lv_obj_t* status_label_ = nullptr;
lv_obj_t* list_ = nullptr;
lv_obj_t* detail_ = nullptr;
lv_obj_t* confirm_ = nullptr;
uint32_t list_version_ = UINT32_MAX;
uint32_t detail_version_ = UINT32_MAX;
std::vector<std::pair<std::string, int>> rows_;
std::string selected_repo_;
int selected_number_ = 0;
Pending pending_ = Pending::kNone;
std::string pending_label_;
github::PullRequest shown_pr_;
github::PullRequest pending_pr_;

lv_color_t CiColor(Ci ci) {
    switch (ci) {
        case Ci::kSuccess:
            return Color(palette::kSuccess);
        case Ci::kFailure:
            return Color(palette::kDanger);
        case Ci::kPending:
            return Color(palette::kWarning);
        default:
            return Color(palette::kText2);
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
        return "merge posible, checks fallando";
    if (state == "BLOCKED")
        return "bloqueado por la rama";
    if (state == "BEHIND")
        return "atrasado con la base";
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

std::string Shorten(const std::string& text, size_t max) {
    if (text.size() <= max) {
        return text;
    }
    size_t cut = max;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
        cut--;
    }
    return text.substr(0, cut) + "...";
}

lv_obj_t* Box(lv_obj_t* parent, lv_flex_flow_t flow) {
    lv_obj_t* box = lv_obj_create(parent);
    lv_obj_set_size(box, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_style_pad_gap(box, kPad / 2, 0);
    lv_obj_set_flex_flow(box, flow);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

// A surface-2 card, as anduril-proxy draws its cards: 10 px corners, no shadow.
lv_obj_t* Card(lv_obj_t* parent) {
    lv_obj_t* card = Box(parent, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(card, Color(palette::kSurface2), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 10, 0);
    lv_obj_set_style_pad_all(card, kPad, 0);
    return card;
}

lv_obj_t* Label(lv_obj_t* parent, const std::string& text, uint32_t color, bool wrap) {
    lv_obj_t* label = lv_label_create(parent);
    if (wrap) {
        lv_obj_set_width(label, LV_PCT(100));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    }
    lv_label_set_text(label, text.c_str());
    lv_obj_set_style_text_color(label, Color(color), 0);
    return label;
}

lv_obj_t* Dot(lv_obj_t* parent, Ci ci) {
    lv_obj_t* dot = lv_obj_create(parent);
    lv_obj_set_size(dot, kDot, kDot);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_set_style_bg_color(dot, CiColor(ci), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    return dot;
}

// A status pill: the tone's text on a soft fill of it, with a stronger border.
lv_obj_t* Pill(lv_obj_t* parent, const std::string& text, lv_color_t tone) {
    lv_obj_t* pill = lv_label_create(parent);
    lv_label_set_text(pill, text.c_str());
    lv_obj_set_style_text_color(pill, tone, 0);
    lv_obj_set_style_bg_color(pill, lv_color_mix(tone, Color(palette::kSurface2), kSoftMix), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(pill, lv_color_mix(tone, Color(palette::kSurface2), kBorderMix),
                                  0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_pad_hor(pill, kPad, 0);
    lv_obj_set_style_pad_ver(pill, 4, 0);
    return pill;
}

// anduril-proxy's buttons: primary is the accent fill, secondary a surface-3 fill with a
// line border, and destructive an outline in the danger color.
lv_obj_t* Button(lv_obj_t* parent, const char* text, ButtonKind kind, lv_event_cb_t on_click) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_height(button, kMinTouch);
    lv_obj_set_style_radius(button, 6, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_hor(button, 2 * kPad, 0);
    lv_obj_set_style_pad_ver(button, 0, 0);
    uint32_t text_color = palette::kText0;
    switch (kind) {
        case ButtonKind::kPrimary:
            lv_obj_set_style_bg_color(button, Color(palette::kAccent), 0);
            lv_obj_set_style_border_width(button, 0, 0);
            text_color = palette::kOnAccent;
            break;
        case ButtonKind::kSecondary:
            lv_obj_set_style_bg_color(button, Color(palette::kSurface3), 0);
            lv_obj_set_style_border_width(button, 1, 0);
            lv_obj_set_style_border_color(button, Color(palette::kLine), 0);
            break;
        case ButtonKind::kDanger:
            lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(button, 1, 0);
            lv_obj_set_style_border_color(button, Color(palette::kDanger), 0);
            text_color = palette::kDanger;
            break;
    }
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, Color(text_color), 0);
    lv_obj_center(label);
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, nullptr);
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

// Every action that changes GitHub goes through this dialog, bound to the pull request
// on screen when it opened. It lives on the screen so it inherits the screen's font.
void AskConfirm(Pending action, const std::string& question) {
    CloseConfirm();
    if (shown_pr_.id.empty()) {
        return;
    }
    pending_ = action;
    pending_pr_ = shown_pr_;
    confirm_ = lv_obj_create(lv_screen_active());
    lv_obj_set_size(confirm_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_pos(confirm_, 0, 0);
    lv_obj_set_style_bg_color(confirm_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(confirm_, LV_OPA_60, 0);
    lv_obj_set_style_border_width(confirm_, 0, 0);
    lv_obj_set_style_radius(confirm_, 0, 0);
    lv_obj_remove_flag(confirm_, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* box = Card(confirm_);
    lv_obj_set_width(box, LV_HOR_RES / 2 + 80);
    lv_obj_center(box);
    lv_obj_set_style_border_width(box, 1, 0);
    lv_obj_set_style_border_color(box, Color(palette::kLine), 0);
    lv_obj_set_style_pad_all(box, 2 * kPad, 0);
    lv_obj_set_style_pad_gap(box, 2 * kPad, 0);
    Label(box, question, palette::kText0, true);
    lv_obj_t* buttons = Box(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(buttons, kPad, 0);
    Button(buttons, "Sí", action == Pending::kChanges ? ButtonKind::kDanger : ButtonKind::kPrimary,
           OnConfirmYes);
    Button(buttons, "Cancelar", ButtonKind::kSecondary, OnConfirmNo);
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

void OnRowClicked(lv_event_t* event) {
    size_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index >= rows_.size()) {
        return;
    }
    selected_repo_ = rows_[index].first;
    selected_number_ = rows_[index].second;
    github_tab::OpenDetail(selected_repo_, selected_number_);
    // Redraw on the next tick: cleaning the list here would delete the row being clicked.
    list_version_ = UINT32_MAX;
}

void RenderList(const Snapshot& s) {
    std::string status;
    switch (s.phase) {
        case Phase::kNoToken:
            status = "Falta el token de GitHub.";
            break;
        case Phase::kLoading:
            status = "Consultando GitHub...";
            break;
        case Phase::kError:
            status = s.message;
            break;
        case Phase::kReady:
            status =
                s.prs.empty() ? "No hay PRs abiertos." : std::to_string(s.prs.size()) + " abiertos";
            break;
    }
    if (!s.notice.empty()) {
        status = s.notice + " " + status;
    }
    lv_label_set_text(status_label_, status.c_str());

    lv_obj_clean(list_);
    rows_.clear();
    for (const auto& pr : s.prs) {
        bool selected = pr.repo == selected_repo_ && pr.number == selected_number_;
        lv_obj_t* row = Card(list_);
        lv_obj_set_style_pad_left(row, kPad + kStripe, 0);
        if (selected) {
            // anduril-proxy marks the active card with an accent stripe on its left edge.
            lv_obj_set_style_border_side(row, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(row, kStripe, 0);
            lv_obj_set_style_border_color(row, Color(palette::kAccent), 0);
            lv_obj_set_style_pad_left(row, kPad, 0);
        }
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, OnRowClicked, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<uintptr_t>(rows_.size())));
        rows_.emplace_back(pr.repo, pr.number);

        lv_obj_t* head = Box(row, LV_FLEX_FLOW_ROW);
        lv_obj_add_flag(head, LV_OBJ_FLAG_EVENT_BUBBLE);
        Dot(head, pr.ci);
        lv_obj_t* name = Label(
            head,
            ShortRepo(pr.repo) + " #" + std::to_string(pr.number) + (pr.draft ? " (borrador)" : ""),
            palette::kText2, false);
        lv_obj_add_flag(name, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t* title = Label(row, Shorten(pr.title, kMaxTitleChars), palette::kText0, true);
        lv_obj_add_flag(title, LV_OBJ_FLAG_EVENT_BUBBLE);
    }
}

void Section(lv_obj_t* parent, const char* title) { Label(parent, title, palette::kText2, false); }

void RenderDetail(const DetailSnapshot& d, const Snapshot& s) {
    bool loaded = d.open && d.detail.has_value();
    shown_pr_ = loaded ? d.detail->pr : github::PullRequest{};
    // A dialog asked about one pull request must not stay up once another one shows.
    if (confirm_ != nullptr && shown_pr_.id != pending_pr_.id) {
        CloseConfirm();
    }
    lv_obj_clean(detail_);
    if (!d.open) {
        selected_repo_.clear();
        selected_number_ = 0;
        Label(detail_, "Toca un PR para ver sus checks y comentarios.", palette::kText2, true);
        return;
    }
    if (!loaded) {
        Label(detail_, d.loading ? "Cargando..." : d.message, palette::kText2, true);
        return;
    }
    const github::Detail& detail = *d.detail;
    const github::PullRequest& pr = detail.pr;
    pending_label_ = "#" + std::to_string(pr.number) + " en " + ShortRepo(pr.repo);

    Label(detail_, "#" + std::to_string(pr.number) + " " + pr.title, palette::kText0, true);
    Label(detail_, pr.repo + (pr.author.empty() ? "" : ", de " + pr.author), palette::kText2, true);

    lv_obj_t* pills = Box(detail_, LV_FLEX_FLOW_ROW_WRAP);
    Pill(pills, CiText(pr.ci), CiColor(pr.ci));
    std::string merge = MergeStateText(pr.draft ? "DRAFT" : detail.merge_state);
    bool mergeable = github::CanMerge(pr);
    Pill(pills, merge, mergeable ? Color(palette::kAccent) : Color(palette::kWarning));

    if (!d.message.empty()) {
        Label(detail_, d.message, palette::kWarning, true);
    }

    if (!d.busy) {
        lv_obj_t* actions = Box(detail_, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_gap(actions, kPad, 0);
        if (mergeable) {
            Button(actions, "Merge", ButtonKind::kPrimary, OnMerge);
        }
        if (github::CanReview(pr, s.login)) {
            Button(actions, "Aprobar", ButtonKind::kSecondary, OnApprove);
            Button(actions, "Pedir cambios", ButtonKind::kDanger, OnChanges);
        }
    }

    if (!detail.checks.empty()) {
        Section(detail_, "Checks");
        for (const auto& check : detail.checks) {
            lv_obj_t* row = Box(detail_, LV_FLEX_FLOW_ROW);
            Dot(row, check.state);
            Label(row, check.name, palette::kText1, false);
        }
    }
    if (!detail.comments.empty()) {
        Section(detail_, "Últimos comentarios");
        for (const auto& comment : detail.comments) {
            lv_obj_t* card = Card(detail_);
            lv_obj_set_style_bg_color(card, Color(palette::kSurface3), 0);
            Label(card, comment.author, palette::kText2, false);
            Label(card, comment.text, palette::kText0, true);
        }
    }
}

void OnRenderTimer(lv_timer_t*) {
    if (!shown_) {
        return;
    }
    Snapshot s = github_tab::GetSnapshot();
    DetailSnapshot d = github_tab::GetDetail();
    bool detail_changed = d.version != detail_version_;
    if (detail_changed) {
        detail_version_ = d.version;
        RenderDetail(d, s);
    }
    // The selection is drawn in the list, so a closed detail redraws it too.
    if (s.version != list_version_ || (detail_changed && !d.open)) {
        list_version_ = s.version;
        RenderList(s);
    }
}

}  // namespace

void GitHubScreenCreate(lv_obj_t* page) {
    if (page == nullptr) {
        return;
    }
    lv_obj_set_style_bg_color(page, Color(palette::kSurface0), 0);
    lv_obj_set_style_bg_opa(page, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(page, kPad, 0);
    lv_obj_set_style_pad_gap(page, kPad, 0);
    lv_obj_set_flex_flow(page, LV_FLEX_FLOW_ROW);

    lv_obj_t* left = Box(page, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(left, kListWidth, LV_PCT(100));
    lv_obj_t* header = Box(left, LV_FLEX_FLOW_ROW);
    lv_obj_t* title = Label(header, "PRs", palette::kText0, false);
    lv_obj_set_flex_grow(title, 1);
    Button(header, "Actualizar", ButtonKind::kSecondary, OnRefresh);
    status_label_ = Label(left, "", palette::kText2, true);
    list_ = Box(left, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_grow(list_, 1);
    lv_obj_set_style_pad_gap(list_, kPad / 2, 0);
    lv_obj_add_flag(list_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);

    detail_ = Card(page);
    lv_obj_set_height(detail_, LV_PCT(100));
    lv_obj_set_flex_grow(detail_, 1);
    lv_obj_set_style_pad_gap(detail_, kPad, 0);
    lv_obj_add_flag(detail_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(detail_, LV_DIR_VER);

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
