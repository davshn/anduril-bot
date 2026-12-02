#include "narsil/lyrics.h"

#include <algorithm>
#include <cmath>

namespace lyrics {

namespace {

bool ValidUtf8(std::string_view text) {
    size_t i = 0;
    while (i < text.size()) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c == 0x7F) {
            return false;
        }
        size_t extra = c < 0x80             ? 0
                       : (c & 0xE0) == 0xC0 ? 1
                       : (c & 0xF0) == 0xE0 ? 2
                       : (c & 0xF8) == 0xF0 ? 3
                                            : 4;
        if (extra == 4 || (extra == 1 && c < 0xC2) || (extra > 0 && i + extra >= text.size())) {
            return false;
        }
        uint32_t code = extra == 0 ? c : c & (0x3F >> extra);
        for (size_t k = 1; k <= extra; k++) {
            unsigned char next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            code = (code << 6) | (next & 0x3F);
        }
        if ((extra == 2 && (code < 0x800 || (code >= 0xD800 && code <= 0xDFFF))) ||
            (extra == 3 && (code < 0x10000 || code > 0x10FFFF))) {
            return false;
        }
        i += extra + 1;
    }
    return true;
}

bool KnownState(int state) {
    return state == kUnstarted || state == kPlaying || state == kPaused || state == kBuffering ||
           state == kCued;
}

}  // namespace

std::optional<std::vector<Line>> Parse(std::string_view payload) {
    if (payload.size() > kMaxPayload) {
        return std::nullopt;
    }
    std::vector<Line> lines;
    size_t start = 0;
    while (start < payload.size()) {
        size_t end = payload.find('\n', start);
        if (end == std::string_view::npos) {
            end = payload.size();
        }
        std::string_view row = payload.substr(start, end - start);
        start = end + 1;
        size_t tab = row.find('\t');
        if (tab == std::string_view::npos || tab == 0 || tab > 8 || lines.size() >= kMaxLines) {
            return std::nullopt;
        }
        uint32_t ms = 0;
        for (size_t i = 0; i < tab; i++) {
            if (row[i] < '0' || row[i] > '9') {
                return std::nullopt;
            }
            ms = ms * 10 + static_cast<uint32_t>(row[i] - '0');
        }
        std::string_view text = row.substr(tab + 1);
        if (ms > kMaxMs || text.size() > kMaxText || !ValidUtf8(text) ||
            (!lines.empty() && ms < lines.back().ms)) {
            return std::nullopt;
        }
        lines.push_back(Line{ms, std::string(text)});
    }
    return lines;
}

int IndexAt(const std::vector<Line>& lines, int64_t position_ms) {
    auto after = std::upper_bound(lines.begin(), lines.end(), position_ms,
                                  [](int64_t position, const Line& line) {
                                      return position < static_cast<int64_t>(line.ms);
                                  });
    return static_cast<int>(after - lines.begin()) - 1;
}

void Session::Load(std::string video_id, std::vector<Line> lines, int64_t now_ms) {
    *this = Session();
    video_id_ = std::move(video_id);
    lines_ = std::move(lines);
    armed_ms_ = now_ms;
}

void Session::Off() { *this = Session(); }

void Session::OnPlaylist(std::string_view video_id) {
    if (started_ && !video_id.empty() && video_id != video_id_) {
        Off();
    }
}

void Session::OnNowPlaying(std::string_view video_id, int state, double current_s, int64_t now_ms) {
    if (!armed()) {
        return;
    }
    if (video_id.empty()) {
        if (started_) {
            Off();
        }
        return;
    }
    if (video_id != video_id_) {
        if (started_ && current_s < 1.0) {
            Off();
        }
        return;
    }
    started_ = true;
    OnState(state, current_s, now_ms);
}

void Session::OnPolledNowPlaying(std::string_view video_id, int state, double current_s,
                                 int64_t asked_ms, int64_t now_ms) {
    if (video_id != video_id_ || !started_) {
        OnNowPlaying(video_id, state, current_s, video_id == video_id_ ? asked_ms : now_ms);
        return;
    }
    if (asked_ms < last_state_ms_ || state != state_ || current_s < 0) {
        return;
    }
    auto position = Position(asked_ms);
    int64_t answered = static_cast<int64_t>(std::llround(current_s * 1000.0));
    if (position && answered < *position && *position - answered < kIgnoredStepBackMs) {
        return;
    }
    Anchor(current_s, asked_ms);
}

void Session::OnState(int state, double current_s, int64_t now_ms) {
    if (!started_) {
        return;
    }
    if (state == kEnded) {
        Off();
        return;
    }
    state_ = state;
    ad_ = !KnownState(state);
    last_state_ms_ = now_ms;
    if (current_s >= 0) {
        Anchor(current_s, now_ms);
    }
}

void Session::OnAd(bool playing, int64_t now_ms) {
    if (!started_) {
        return;
    }
    if (auto position = Position(now_ms)) {
        anchor_position_ms_ = *position;
        anchor_ms_ = now_ms;
    }
    ad_ = playing;
    last_state_ms_ = now_ms;
}

bool Session::ExpireIfNotStarted(int64_t now_ms) {
    if (armed() && !started_ && now_ms - armed_ms_ > kStartTimeoutMs) {
        Off();
        return true;
    }
    return false;
}

std::optional<int64_t> Session::Position(int64_t now_ms) const {
    if (!started_) {
        return std::nullopt;
    }
    bool running = state_ == kPlaying && !ad_;
    return anchor_position_ms_ + (running ? now_ms - anchor_ms_ : 0);
}

Shown Session::Show(int64_t now_ms) const {
    if (!armed() || !started_) {
        return Shown{};
    }
    if (ad_) {
        return Shown{View::kNote, "", ""};
    }
    int index = IndexAt(lines_, *Position(now_ms) + kLeadMs);
    if (index > 0 && lines_[index].text.empty() && !lines_[index - 1].text.empty() &&
        static_cast<size_t>(index + 1) < lines_.size() &&
        lines_[index + 1].ms - lines_[index].ms < kShortGapMs) {
        index--;
    }
    std::string next;
    for (size_t i = static_cast<size_t>(index + 1); i < lines_.size(); i++) {
        if (!lines_[i].text.empty()) {
            next = lines_[i].text;
            break;
        }
    }
    if (index < 0 || lines_[index].text.empty()) {
        return Shown{View::kNote, "", next};
    }
    return Shown{View::kLine, lines_[index].text, next};
}

void Session::Anchor(double current_s, int64_t at_ms) {
    anchor_position_ms_ = static_cast<int64_t>(std::llround(current_s * 1000.0));
    anchor_ms_ = at_ms;
}

}  // namespace lyrics
