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

// The index just past the bracket or brace that closes the one at `open`, skipping strings;
// npos while it is not closed yet.
size_t Matching(std::string_view text, size_t open) {
    int depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (size_t i = open; i < text.size(); i++) {
        char c = text[i];
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '[' || c == '{') {
            depth++;
        } else if ((c == ']' || c == '}') && --depth == 0) {
            return i + 1;
        }
    }
    return std::string_view::npos;
}

// The end of the JSON string that starts at `quote`, or npos.
size_t StringEnd(std::string_view text, size_t quote) {
    for (size_t i = quote + 1; i < text.size(); i++) {
        if (text[i] == '\\') {
            i++;
        } else if (text[i] == '"') {
            return i + 1;
        }
    }
    return std::string_view::npos;
}

// One "[id,["name",...,{data}]]" element of a block.
std::optional<Event> ParseEvent(std::string_view element) {
    size_t digits = 1;
    while (digits < element.size() && std::isdigit(static_cast<unsigned char>(element[digits]))) {
        digits++;
    }
    if (digits == 1 || digits - 1 > 18) {
        return std::nullopt;
    }
    size_t quote = element.find('"', digits);
    size_t name_end = quote == std::string_view::npos ? quote : StringEnd(element, quote);
    if (name_end == std::string_view::npos) {
        return std::nullopt;
    }
    Event event{std::stoll(std::string(element.substr(1, digits - 1))),
                std::string(element.substr(quote + 1, name_end - quote - 2)), ""};
    for (size_t at = name_end; at < element.size(); at++) {
        if (element[at] == '"') {
            size_t end = StringEnd(element, at);
            if (end == std::string_view::npos) {
                break;
            }
            at = end - 1;
        } else if (element[at] == '{') {
            size_t close = Matching(element, at);
            if (close != std::string_view::npos) {
                event.data = std::string(element.substr(at, close - at));
            }
            break;
        }
    }
    return event;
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
                       std::string_view name, int rid) {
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
               {"RID", std::to_string(rid)},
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

std::string CommandBody(std::string_view command, int ofs) {
    return FormEncode({
        {"count", "1"},
        {"ofs", std::to_string(ofs)},
        {"req0__sc", std::string(command)},
    });
}

std::string PollUrl(std::string_view lounge_token, const BindSession& session,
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
               {"RID", "rpc"},
               {"CI", "0"},
               {"TYPE", "xmlhttp"},
           });
}

std::vector<Event> EventStream::Feed(std::string_view bytes) {
    std::vector<Event> events;
    if (buffer_.size() + bytes.size() > kMaxBuffer) {
        buffer_.clear();
        return events;
    }
    buffer_.append(bytes.data(), bytes.size());
    while (true) {
        size_t start = 0;
        while (start < buffer_.size() && std::isspace(static_cast<unsigned char>(buffer_[start]))) {
            start++;
        }
        size_t digits = start;
        while (digits < buffer_.size() &&
               std::isdigit(static_cast<unsigned char>(buffer_[digits]))) {
            digits++;
        }
        size_t open = digits;
        while (open < buffer_.size() && std::isspace(static_cast<unsigned char>(buffer_[open]))) {
            open++;
        }
        if (open == buffer_.size()) {
            break;
        }
        if (digits == start || buffer_[open] != '[') {
            buffer_.clear();
            break;
        }
        size_t end = Matching(buffer_, open);
        if (end == std::string_view::npos) {
            break;
        }
        std::string_view block(buffer_.data() + open, end - open);
        for (size_t at = 1; at < block.size();) {
            if (block[at] == '"') {
                size_t skip = StringEnd(block, at);
                at = skip == std::string_view::npos ? block.size() : skip;
                continue;
            }
            if (block[at] != '[') {
                at++;
                continue;
            }
            size_t close = Matching(block, at);
            if (close == std::string_view::npos) {
                break;
            }
            if (auto event = ParseEvent(block.substr(at, close - at))) {
                events.push_back(std::move(*event));
            }
            at = close;
        }
        buffer_.erase(0, end);
    }
    return events;
}

std::string EventField(std::string_view data, std::string_view key) {
    return JsonStringField(data, key);
}

}  // namespace lounge
