#include "narsil/youtube_lounge.h"

#include <cctype>

namespace lounge {

namespace {

std::string Between(std::string_view text, std::string_view open, std::string_view close) {
    size_t start = text.find(open);
    if (start == std::string_view::npos) {
        return "";
    }
    start += open.size();
    size_t end = text.find(close, start);
    if (end == std::string_view::npos) {
        return "";
    }
    return std::string(text.substr(start, end - start));
}

std::string JsonStringField(std::string_view json, std::string_view key) {
    return Between(json, "\"" + std::string(key) + "\":\"", "\"");
}

}  // namespace

std::string DialAppUrl(std::string_view tv_ip) {
    return "http://" + std::string(tv_ip) + ":" + std::to_string(kDialPort) + "/apps/YouTube";
}

std::optional<DialApp> ParseDialApp(std::string_view xml) {
    DialApp app{Between(xml, "<state>", "</state>"), Between(xml, "<screenId>", "</screenId>")};
    if (app.state.empty()) {
        return std::nullopt;
    }
    return app;
}

std::string FormEncode(const std::vector<std::pair<std::string, std::string>>& fields) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const auto& [key, value] : fields) {
        if (!out.empty()) {
            out += '&';
        }
        for (const std::string* part : {&key, &value}) {
            for (unsigned char c : *part) {
                if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                    out += static_cast<char>(c);
                } else {
                    out += '%';
                    out += kHex[c >> 4];
                    out += kHex[c & 0x0F];
                }
            }
            if (part == &key) {
                out += '=';
            }
        }
    }
    return out;
}

std::string TokenBody(std::string_view screen_id) {
    return FormEncode({{"screen_ids", std::string(screen_id)}});
}

std::string ParseLoungeToken(std::string_view json) { return JsonStringField(json, "loungeToken"); }

std::string AvailabilityBody(std::string_view lounge_token) {
    return FormEncode({{"lounge_token", std::string(lounge_token)}});
}

bool IsScreenOnline(std::string_view json) { return JsonStringField(json, "status") == "online"; }

std::string ConnectBody(std::string_view lounge_token, std::string_view device_id,
                        std::string_view name) {
    return FormEncode({
        {"app", "web"},
        {"mdx-version", "3"},
        {"name", std::string(name)},
        {"id", std::string(device_id)},
        {"device", "REMOTE_CONTROL"},
        {"capabilities", "que,dsdtr,atp,vsp"},
        {"magnaKey", "cloudPairedDevice"},
        {"ui", "false"},
        {"theme", "cl"},
        {"loungeIdToken", std::string(lounge_token)},
    });
}

std::optional<BindSession> ParseBindSession(std::string_view text) {
    BindSession session{Between(text, "[\"c\",\"", "\""), Between(text, "[\"S\",\"", "\""), ""};
    if (session.sid.empty() || session.gsession.empty()) {
        return std::nullopt;
    }
    for (size_t at = text.find('['); at != std::string_view::npos; at = text.find('[', at + 1)) {
        size_t digits = at + 1;
        while (digits < text.size() && std::isdigit(static_cast<unsigned char>(text[digits]))) {
            digits++;
        }
        if (digits > at + 1 && text.substr(digits, 2) == ",[") {
            session.aid = std::string(text.substr(at + 1, digits - at - 1));
        }
    }
    return session;
}

std::string CommandUrl(std::string_view lounge_token, const BindSession& session,
                       std::string_view name) {
    return std::string(kBindUrl) + "?" +
           FormEncode({
               {"name", std::string(name)},
               {"loungeIdToken", std::string(lounge_token)},
               {"SID", session.sid},
               {"AID", session.aid},
               {"gsessionid", session.gsession},
               {"device", "REMOTE_CONTROL"},
               {"app", "youtube-desktop"},
               {"VER", "8"},
               {"v", "2"},
               {"RID", "1"},
           });
}

std::string SetPlaylistBody(std::string_view video_id) {
    return FormEncode({
        {"count", "1"},
        {"ofs", "0"},
        {"req0__sc", "setPlaylist"},
        {"req0_videoId", std::string(video_id)},
    });
}

}  // namespace lounge
