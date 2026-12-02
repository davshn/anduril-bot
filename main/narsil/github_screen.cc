#include "narsil/github_screen.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "narsil/github_client.h"

namespace {

using github::Ci;
using github_tab::DetailSnapshot;
using github_tab::Phase;
using github_tab::Snapshot;

constexpr uint32_t kRenderMs = 500;
constexpr int kPad = 12;
constexpr int kDot = 18;
constexpr size_t kMaxTitleChars = 90;

enum class Pending { kNone, kMerge, kApprove, kChanges };

BellyTabStyle style_;
bool shown_ = false;
lv_obj_t* list_view_ = nullptr;
lv_obj_t* status_label_ = nullptr;
lv_obj_t* list_ = nullptr;
lv_obj_t* detail_view_ = nullptr;
lv_obj_t* detail_title_ = nullptr;
lv_obj_t* detail_info_ = nullptr;
lv_obj_t* detail_message_ = nullptr;
lv_obj_t* detail_body_ = nullptr;
lv_obj_t* approve_button_ = nullptr;
lv_obj_t* changes_button_ = nullptr;
lv_obj_t* merge_button_ = nullptr;
lv_obj_t* confirm_ = nullptr;
uint32_t list_version_ = UINT32_MAX;
uint32_t detail_version_ = UINT32_MAX;
std::vector<std::pair<std::string, int>> rows_;
Pending pending_ = Pending::kNone;
std::string pending_label_;
github::PullRequest shown_pr_;
github::PullRequest pending_pr_;

lv_color_t CiColor(Ci ci) {
    switch (ci) {
        case Ci::kSuccess:
            return lv_color_hex(0x2EA043);
        case Ci::kFailure:
            return lv_color_hex(0xCF222E);
        case Ci::kPending:
            return lv_color_hex(0xD29922);
        default:
            return lv_color_hex(0x8B949E);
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

const char* CheckMark(Ci ci) {
    switch (ci) {
        case Ci::kSuccess:
            return "[ok]";
        case Ci::kFailure:
            return "[falla]";
        case Ci::kPending:
            return "[en curso]";
        default:
            return "[-]";
    }
}

std::string MergeStateText(const std::string& state) {
    if (state == "CLEAN" || state == "HAS_HOOKS")
        return "listo para merge";
    if (state == "UNSTABLE")
        return "se puede, con checks fallando";
    if (state == "BLOCKED")
        return "bloqueado por las reglas de la rama";
    if (state == "BEHIND")
        return "atrasado respecto a la rama base";
    if (state == "DIRTY")
        return "con conflictos";
    if (state == "DRAFT")
        return "borrador";
    return "estado de merge sin calcular";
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

lv_obj_t* Column(lv_obj_t* parent) {
    lv_obj_t* column = lv_obj_create(parent);
    lv_obj_set_width(column, LV_PCT(100));
    lv_obj_set_style_bg_opa(column, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(column, 0, 0);
    lv_obj_set_style_radius(column, 0, 0);
    lv_obj_set_style_pad_all(column, 0, 0);
    lv_obj_set_style_pad_row(column, kPad / 2, 0);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    return column;
}

lv_obj_t* Row(lv_obj_t* parent) {
    lv_obj_t* row = Column(parent);
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, kPad, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

lv_obj_t* WrappedLabel(lv_obj_t* parent, const char* text) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_label_set_text(label, text);
    return label;
}

lv_obj_t* Button(lv_obj_t* parent, const char* text, lv_event_cb_t on_click) {
    lv_obj_t* button = lv_button_create(parent);
    lv_obj_set_style_bg_color(button, style_.selected, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_pad_all(button, kPad, 0);
    lv_obj_t* label = lv_label_create(button);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, style_.text, 0);
    lv_obj_center(label);
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, nullptr);
    return button;
}

void SetVisible(lv_obj_t* obj, bool visible) {
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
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

// Every action that changes GitHub goes through this dialog, bound to the pull
// request on screen when it opened.
void AskConfirm(Pending action, const std::string& question) {
    CloseConfirm();
    if (shown_pr_.id.empty()) {
        return;
    }
    pending_ = action;
    pending_pr_ = shown_pr_;
    confirm_ = lv_obj_create(lv_layer_top());
    lv_obj_set_size(confirm_, LV_HOR_RES, LV_VER_RES);
    lv_obj_set_style_bg_color(confirm_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(confirm_, LV_OPA_70, 0);
    lv_obj_set_style_border_width(confirm_, 0, 0);
    lv_obj_set_style_radius(confirm_, 0, 0);
    lv_obj_remove_flag(confirm_, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* box = Column(confirm_);
    lv_obj_set_width(box, LV_HOR_RES - 4 * kPad);
    lv_obj_set_height(box, LV_SIZE_CONTENT);
    lv_obj_center(box);
    lv_obj_set_style_bg_color(box, style_.background, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, kPad, 0);
    lv_obj_set_style_pad_all(box, 2 * kPad, 0);
    lv_obj_set_style_pad_row(box, 2 * kPad, 0);
    lv_obj_set_style_text_font(box, style_.font, 0);
    lv_obj_set_style_text_color(box, style_.text, 0);
    WrappedLabel(box, question.c_str());
    lv_obj_t* buttons = Row(box);
    Button(buttons, "Sí", OnConfirmYes);
    lv_obj_t* no = Button(buttons, "Cancelar", OnConfirmNo);
    lv_obj_set_style_bg_color(no, style_.border, 0);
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
void OnBack(lv_event_t*) {
    CloseConfirm();
    github_tab::CloseDetail();
}

void OnRowClicked(lv_event_t* event) {
    size_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index < rows_.size()) {
        github_tab::OpenDetail(rows_[index].first, rows_[index].second);
    }
}

void RenderList(const Snapshot& s) {
    std::string status;
    switch (s.phase) {
        case Phase::kNoToken:
            status =
                "Falta el token de GitHub. Cárgalo por USB con "
                "scripts/provision-github-token.ps1.";
            break;
        case Phase::kLoading:
            status = "Consultando GitHub...";
            break;
        case Phase::kError:
            status = s.message;
            break;
        case Phase::kReady:
            status = s.prs.empty() ? "No hay PRs abiertos."
                                   : std::to_string(s.prs.size()) + " PRs abiertos.";
            break;
    }
    if (!s.notice.empty()) {
        status = s.notice + " " + status;
    }
    lv_label_set_text(status_label_, status.c_str());

    lv_obj_clean(list_);
    rows_.clear();
    for (const auto& pr : s.prs) {
        lv_obj_t* row = Column(list_);
        lv_obj_set_height(row, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(row, style_.border, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_40, 0);
        lv_obj_set_style_radius(row, kPad / 2, 0);
        lv_obj_set_style_pad_all(row, kPad, 0);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, OnRowClicked, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<uintptr_t>(rows_.size())));
        rows_.emplace_back(pr.repo, pr.number);

        lv_obj_t* head = Row(row);
        lv_obj_add_flag(head, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t* dot = lv_obj_create(head);
        lv_obj_set_size(dot, kDot, kDot);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(dot, 0, 0);
        lv_obj_set_style_bg_color(dot, CiColor(pr.ci), 0);
        lv_obj_add_flag(dot, LV_OBJ_FLAG_EVENT_BUBBLE);
        std::string name =
            ShortRepo(pr.repo) + " #" + std::to_string(pr.number) + (pr.draft ? " (borrador)" : "");
        lv_obj_t* repo = lv_label_create(head);
        lv_label_set_text(repo, name.c_str());
        lv_obj_add_flag(repo, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_t* title = WrappedLabel(row, Shorten(pr.title, kMaxTitleChars).c_str());
        lv_obj_add_flag(title, LV_OBJ_FLAG_EVENT_BUBBLE);
    }
}

void RenderDetail(const DetailSnapshot& d, const Snapshot& s) {
    SetVisible(list_view_, !d.open);
    SetVisible(detail_view_, d.open);
    bool loaded = d.open && d.detail.has_value();
    shown_pr_ = loaded ? d.detail->pr : github::PullRequest{};
    // A dialog asked about one pull request must not stay up once another one shows.
    if (confirm_ != nullptr && shown_pr_.id != pending_pr_.id) {
        CloseConfirm();
    }
    if (!d.open) {
        return;
    }
    if (loaded) {
        const github::PullRequest& pr = d.detail->pr;
        pending_label_ = "#" + std::to_string(pr.number) + " en " + ShortRepo(pr.repo);
        lv_label_set_text(detail_title_,
                          ("#" + std::to_string(pr.number) + " " + pr.title).c_str());
        std::string info = pr.repo + "\n" + CiText(pr.ci) + ", " +
                           MergeStateText(pr.draft ? "DRAFT" : d.detail->merge_state);
        if (!pr.author.empty()) {
            info += "\nde " + pr.author;
        }
        lv_label_set_text(detail_info_, info.c_str());
        std::string body;
        if (!d.detail->checks.empty()) {
            body += "Checks:\n";
            for (const auto& check : d.detail->checks) {
                body += std::string(CheckMark(check.state)) + " " + check.name + "\n";
            }
        }
        if (!d.detail->comments.empty()) {
            body += "\nÚltimos comentarios:\n";
            for (const auto& comment : d.detail->comments) {
                body += comment.author + ": " + comment.text + "\n";
            }
        }
        lv_label_set_text(detail_body_, body.c_str());
    } else {
        lv_label_set_text(detail_title_, d.loading ? "Cargando..." : "");
        lv_label_set_text(detail_info_, "");
        lv_label_set_text(detail_body_, "");
    }
    lv_label_set_text(detail_message_, d.message.c_str());
    bool can_act = loaded && !d.busy;
    SetVisible(merge_button_, can_act && github::CanMerge(d.detail->pr));
    bool can_review = can_act && github::CanReview(d.detail->pr, s.login);
    SetVisible(approve_button_, can_review);
    SetVisible(changes_button_, can_review);
}

void OnRenderTimer(lv_timer_t*) {
    if (!shown_) {
        return;
    }
    Snapshot s = github_tab::GetSnapshot();
    DetailSnapshot d = github_tab::GetDetail();
    if (s.version != list_version_) {
        list_version_ = s.version;
        RenderList(s);
    }
    if (d.version != detail_version_) {
        detail_version_ = d.version;
        RenderDetail(d, s);
    }
}

void BuildListView(lv_obj_t* page) {
    list_view_ = Column(page);
    lv_obj_set_height(list_view_, LV_PCT(100));
    lv_obj_remove_flag(list_view_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* header = Row(list_view_);
    lv_obj_t* title = lv_label_create(header);
    lv_label_set_text(title, "Pull requests");
    lv_obj_set_flex_grow(title, 1);
    Button(header, "Actualizar", OnRefresh);
    status_label_ = WrappedLabel(list_view_, "");
    list_ = Column(list_view_);
    lv_obj_set_flex_grow(list_, 1);
    lv_obj_set_style_pad_row(list_, kPad, 0);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
}

void BuildDetailView(lv_obj_t* page) {
    detail_view_ = Column(page);
    lv_obj_set_height(detail_view_, LV_PCT(100));
    lv_obj_set_scroll_dir(detail_view_, LV_DIR_VER);
    lv_obj_t* top = Row(detail_view_);
    Button(top, "< Volver", OnBack);
    detail_title_ = WrappedLabel(detail_view_, "");
    detail_info_ = WrappedLabel(detail_view_, "");
    lv_obj_set_style_text_color(detail_info_, style_.border, 0);
    detail_message_ = WrappedLabel(detail_view_, "");
    lv_obj_t* actions = Row(detail_view_);
    approve_button_ = Button(actions, "Aprobar", OnApprove);
    changes_button_ = Button(actions, "Pedir cambios", OnChanges);
    merge_button_ = Button(actions, "Merge", OnMerge);
    detail_body_ = WrappedLabel(detail_view_, "");
    lv_obj_add_flag(detail_view_, LV_OBJ_FLAG_HIDDEN);
}

}  // namespace

void GitHubScreenCreate(lv_obj_t* page, const BellyTabStyle& style) {
    if (page == nullptr) {
        return;
    }
    style_ = style;
    lv_obj_set_style_text_font(page, style.font, 0);
    lv_obj_set_style_text_color(page, style.text, 0);
    lv_obj_set_style_pad_all(page, kPad, 0);
    BuildListView(page);
    BuildDetailView(page);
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
