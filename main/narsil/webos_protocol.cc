#include "narsil/webos_protocol.h"

#include <algorithm>
#include <cctype>

namespace webos {

namespace {

// The signed manifest of aiowebostv's handshake.py (Apache-2.0), which the TV accepts.
constexpr const char kManifest[] =
    R"json({"appVersion":"1.1","manifestVersion":1,"permissions":["LAUNCH","LAUNCH_WEBAPP","APP_TO_APP","CLOSE","TEST_OPEN","TEST_PROTECTED","CONTROL_AUDIO","CONTROL_DISPLAY","CONTROL_INPUT_JOYSTICK","CONTROL_INPUT_MEDIA_RECORDING","CONTROL_INPUT_MEDIA_PLAYBACK","CONTROL_INPUT_TV","CONTROL_POWER","CONTROL_TV_SCREEN","READ_APP_STATUS","READ_CURRENT_CHANNEL","READ_INPUT_DEVICE_LIST","READ_NETWORK_STATE","READ_RUNNING_APPS","READ_TV_CHANNEL_LIST","WRITE_NOTIFICATION_TOAST","READ_POWER_STATE","READ_COUNTRY_INFO","CONTROL_INPUT_TEXT","CONTROL_MOUSE_AND_KEYBOARD","READ_INSTALLED_APPS","READ_SETTINGS"],"signatures":[{"signature":"eyJhbGdvcml0aG0iOiJSU0EtU0hBMjU2Iiwia2V5SWQiOiJ0ZXN0LXNpZ25pbmctY2VydCIsInNpZ25hdHVyZVZlcnNpb24iOjF9.hrVRgjCwXVvE2OOSpDZ58hR+59aFNwYDyjQgKk3auukd7pcegmE2CzPCa0bJ0ZsRAcKkCTJrWo5iDzNhMBWRyaMOv5zWSrthlf7G128qvIlpMT0YNY+n/FaOHE73uLrS/g7swl3/qH/BGFG2Hu4RlL48eb3lLKqTt2xKHdCs6Cd4RMfJPYnzgvI4BNrFUKsjkcu+WD4OO2A27Pq1n50cMchmcaXadJhGrOqH5YmHdOCj5NSHzJYrsW0HPlpuAx/ECMeIZYDh6RMqaFM2DXzdKX9NmmyqzJ3o/0lkk/N97gfVRLW5hA29yeAwaCViZNCP8iC9aO0q9fQojoa7NQnAtw==","signatureVersion":1}],"signed":{"appId":"com.lge.test","created":"20140509","localizedAppNames":{"":"LG Remote App","ko-KR":"\ub9ac\ubaa8\ucee8 \uc571","zxx-XX":"\u041b\u0413 R\u044d\u043cot\u044d A\u041f\u041f"},"localizedVendorNames":{"":"LG Electronics"},"permissions":["TEST_SECURE","CONTROL_INPUT_TEXT","CONTROL_MOUSE_AND_KEYBOARD","READ_INSTALLED_APPS","READ_LGE_SDX","READ_NOTIFICATIONS","SEARCH","WRITE_SETTINGS","WRITE_NOTIFICATION_ALERT","CONTROL_POWER","READ_CURRENT_CHANNEL","READ_RUNNING_APPS","READ_UPDATE_INFO","UPDATE_FROM_REMOTE_APP","READ_LGE_TV_INPUT_EVENTS","READ_TV_CURRENT_TIME"],"serial":"2f930e2d2cfe083771f68e4fe7bb07","vendorId":"com.lge"}})json";

// The same manifest without the signature, which newer firmware wants instead.
constexpr const char kUnsignedManifest[] =
    R"json({"appVersion":"1.1","manifestVersion":1,"permissions":["APP_TO_APP","CLOSE","CONTROL_AUDIO","CONTROL_DISPLAY","CONTROL_INPUT_JOYSTICK","CONTROL_INPUT_MEDIA_PLAYBACK","CONTROL_INPUT_MEDIA_RECORDING","CONTROL_INPUT_TEXT","CONTROL_INPUT_TV","CONTROL_MOUSE_AND_KEYBOARD","CONTROL_POWER","CONTROL_TV_SCREEN","LAUNCH","LAUNCH_WEBAPP","READ_APP_STATUS","READ_COUNTRY_INFO","READ_CURRENT_CHANNEL","READ_INPUT_DEVICE_LIST","READ_INSTALLED_APPS","READ_LGE_SDX","READ_LGE_TV_INPUT_EVENTS","READ_NETWORK_STATE","READ_NOTIFICATIONS","READ_POWER_STATE","READ_RUNNING_APPS","READ_SETTINGS","READ_TV_CHANNEL_LIST","READ_TV_CURRENT_TIME","READ_UPDATE_INFO","SEARCH","TEST_OPEN","TEST_PROTECTED","TEST_SECURE","UPDATE_FROM_REMOTE_APP","WRITE_NOTIFICATION_ALERT","WRITE_NOTIFICATION_TOAST","WRITE_SETTINGS"]})json";

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    return out;
}

std::string_view Trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

// The value of `name` in an HTTP-style header block, compared case-insensitively.
std::optional<std::string_view> Header(std::string_view block, std::string_view name) {
    std::string wanted = Lower(name);
    size_t start = 0;
    while (start < block.size()) {
        size_t end = block.find('\n', start);
        if (end == std::string_view::npos) {
            end = block.size();
        }
        std::string_view line = block.substr(start, end - start);
        size_t colon = line.find(':');
        if (colon != std::string_view::npos && Lower(Trim(line.substr(0, colon))) == wanted) {
            return Trim(line.substr(colon + 1));
        }
        start = end + 1;
    }
    return std::nullopt;
}

int HexValue(char c) {
    if (std::isdigit(static_cast<unsigned char>(c))) {
        return c - '0';
    }
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

std::string UrlDecode(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '%' && i + 2 < text.size() && HexValue(text[i + 1]) >= 0 &&
            HexValue(text[i + 2]) >= 0) {
            out.push_back(static_cast<char>(HexValue(text[i + 1]) * 16 + HexValue(text[i + 2])));
            i += 2;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

bool IsIpv4(std::string_view text) {
    int dots = 0;
    int digits = 0;
    for (char c : text) {
        if (c == '.') {
            if (digits == 0) {
                return false;
            }
            dots++;
            digits = 0;
        } else if (std::isdigit(static_cast<unsigned char>(c)) && digits < 3) {
            digits++;
        } else {
            return false;
        }
    }
    return dots == 3 && digits > 0;
}

// Words of the text, lower-cased, Spanish accents folded and number words as digits,
// joined without separators.
std::string Key(std::string_view text) {
    static constexpr struct {
        const char* utf8;
        char ascii;
    } kFolds[] = {{"á", 'a'}, {"é", 'e'}, {"í", 'i'}, {"ó", 'o'}, {"ú", 'u'},
                  {"ü", 'u'}, {"ñ", 'n'}, {"Á", 'a'}, {"É", 'e'}, {"Í", 'i'},
                  {"Ó", 'o'}, {"Ú", 'u'}, {"Ü", 'u'}, {"Ñ", 'n'}};
    static constexpr struct {
        const char* word;
        const char* digit;
    } kNumbers[] = {{"uno", "1"},  {"one", "1"},   {"dos", "2"},    {"two", "2"},
                    {"tres", "3"}, {"three", "3"}, {"cuatro", "4"}, {"four", "4"}};
    std::vector<std::string> words(1);
    for (size_t i = 0; i < text.size();) {
        char next = text[i];
        size_t used = 1;
        for (const auto& fold : kFolds) {
            std::string_view utf8(fold.utf8);
            if (text.substr(i, utf8.size()) == utf8) {
                next = fold.ascii;
                used = utf8.size();
                break;
            }
        }
        i += used;
        if (std::isalnum(static_cast<unsigned char>(next))) {
            words.back().push_back(
                static_cast<char>(std::tolower(static_cast<unsigned char>(next))));
        } else if (!words.back().empty()) {
            words.emplace_back();
        }
    }
    std::string key;
    for (const auto& word : words) {
        std::string piece = word;
        for (const auto& number : kNumbers) {
            if (word == number.word) {
                piece = number.digit;
            }
        }
        key += piece;
    }
    return key;
}

}  // namespace

std::string SsdpSearch() {
    return std::string("M-SEARCH * HTTP/1.1\r\n") + "HOST: " + kSsdpAddress + ":1900\r\n" +
           "MAN: \"ssdp:discover\"\r\n" + "MX: 2\r\n" + "ST: " + kSsdpTarget + "\r\n\r\n";
}

std::optional<Tv> ParseSsdpReply(std::string_view reply) {
    if (reply.substr(0, 12) != "HTTP/1.1 200") {
        return std::nullopt;
    }
    auto target = Header(reply, "ST");
    if (!target || Lower(*target) != kSsdpTarget) {
        return std::nullopt;
    }
    auto location = Header(reply, "LOCATION");
    if (!location) {
        return std::nullopt;
    }
    size_t scheme = location->find("://");
    if (scheme == std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view host = location->substr(scheme + 3);
    size_t host_end = host.find_first_of(":/");
    if (host_end != std::string_view::npos) {
        host = host.substr(0, host_end);
    }
    if (!IsIpv4(host)) {
        return std::nullopt;
    }
    Tv tv;
    tv.ip = std::string(host);
    if (auto usn = Header(reply, "USN")) {
        tv.usn = std::string(usn->substr(0, usn->find("::")));
    }
    if (auto name = Header(reply, "DLNADeviceName.lge.com")) {
        tv.name = UrlDecode(*name);
    }
    if (tv.usn.empty()) {
        tv.usn = tv.ip;
    }
    return tv;
}

std::string Base64(const uint8_t* data, size_t length) {
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < length; i += 3) {
        uint32_t chunk = data[i] << 16;
        if (i + 1 < length) {
            chunk |= data[i + 1] << 8;
        }
        if (i + 2 < length) {
            chunk |= data[i + 2];
        }
        out.push_back(kAlphabet[(chunk >> 18) & 0x3F]);
        out.push_back(kAlphabet[(chunk >> 12) & 0x3F]);
        out.push_back(i + 1 < length ? kAlphabet[(chunk >> 6) & 0x3F] : '=');
        out.push_back(i + 2 < length ? kAlphabet[chunk & 0x3F] : '=');
    }
    return out;
}

std::string HandshakeRequest(std::string_view host, uint16_t port, std::string_view key) {
    std::string request = "GET / HTTP/1.1\r\nHost: ";
    request += host;
    request += ":" + std::to_string(port) + "\r\n";
    request += "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ";
    request += key;
    request += "\r\nSec-WebSocket-Version: 13\r\n\r\n";
    return request;
}

bool IsHandshakeAccepted(std::string_view response) {
    return response.substr(0, 12) == "HTTP/1.1 101";
}

std::vector<uint8_t> EncodeFrame(Opcode opcode, std::string_view payload,
                                 const std::array<uint8_t, 4>& mask) {
    std::vector<uint8_t> frame;
    frame.push_back(0x80 | static_cast<uint8_t>(opcode));
    size_t length = payload.size();
    if (length < 126) {
        frame.push_back(0x80 | static_cast<uint8_t>(length));
    } else if (length < 65536) {
        frame.push_back(0x80 | 126);
        frame.push_back(static_cast<uint8_t>(length >> 8));
        frame.push_back(static_cast<uint8_t>(length));
    } else {
        frame.push_back(0x80 | 127);
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<uint8_t>(static_cast<uint64_t>(length) >> shift));
        }
    }
    frame.insert(frame.end(), mask.begin(), mask.end());
    for (size_t i = 0; i < length; i++) {
        frame.push_back(static_cast<uint8_t>(payload[i]) ^ mask[i % 4]);
    }
    return frame;
}

DecodeStatus DecodeFrame(const uint8_t* data, size_t length, size_t max_payload, Frame* frame) {
    if (length < 2) {
        return DecodeStatus::kNeedMore;
    }
    bool fin = (data[0] & 0x80) != 0;
    uint8_t opcode = data[0] & 0x0F;
    bool masked = (data[1] & 0x80) != 0;
    uint64_t payload_length = data[1] & 0x7F;
    size_t header = 2;
    if (payload_length == 126) {
        if (length < 4) {
            return DecodeStatus::kNeedMore;
        }
        payload_length = (data[2] << 8) | data[3];
        header = 4;
    } else if (payload_length == 127) {
        if (length < 10) {
            return DecodeStatus::kNeedMore;
        }
        payload_length = 0;
        for (int i = 2; i < 10; i++) {
            payload_length = (payload_length << 8) | data[i];
        }
        header = 10;
    }
    bool control = (opcode & 0x08) != 0;
    if ((data[0] & 0x70) != 0 || payload_length > max_payload ||
        (control && (payload_length > 125 || !fin)) ||
        (opcode > 0x2 && opcode != 0x8 && opcode != 0x9 && opcode != 0xA)) {
        return DecodeStatus::kError;
    }
    size_t mask_at = header;
    if (masked) {
        header += 4;
    }
    if (length < header || length - header < payload_length) {
        return DecodeStatus::kNeedMore;
    }
    frame->fin = fin;
    frame->opcode = static_cast<Opcode>(opcode);
    frame->payload.assign(reinterpret_cast<const char*>(data + header), payload_length);
    if (masked) {
        for (size_t i = 0; i < payload_length; i++) {
            frame->payload[i] = static_cast<char>(frame->payload[i] ^ data[mask_at + i % 4]);
        }
    }
    frame->consumed = header + payload_length;
    return DecodeStatus::kFrame;
}

std::string JsonString(std::string_view text) {
    std::string out = "\"";
    for (char c : text) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(kHex[(c >> 4) & 0x0F]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(c);
                }
        }
    }
    out += "\"";
    return out;
}

std::string RegisterMessage(std::string_view client_key, bool signed_manifest) {
    std::string message =
        R"({"type":"register","id":"register_0","payload":{"forcePairing":false,)";
    if (!client_key.empty()) {
        message += "\"client-key\":" + JsonString(client_key) + ",";
    }
    message += "\"manifest\":";
    message += signed_manifest ? kManifest : kUnsignedManifest;
    message += R"(,"pairingType":"PROMPT"}})";
    return message;
}

std::string RequestMessage(std::string_view id, std::string_view uri,
                           std::string_view payload_json) {
    std::string message = "{\"id\":" + JsonString(id) + ",\"type\":\"request\",\"uri\":" +
                          JsonString(std::string("ssap://") + std::string(uri)) + ",\"payload\":";
    message += payload_json.empty() ? std::string_view("{}") : payload_json;
    message += "}";
    return message;
}

std::optional<Mac> ParseMac(std::string_view text) {
    std::string digits;
    for (char c : Trim(text)) {
        if (c == ':' || c == '-') {
            continue;
        }
        if (HexValue(c) < 0) {
            return std::nullopt;
        }
        digits.push_back(c);
    }
    if (digits.size() != 12) {
        return std::nullopt;
    }
    Mac mac;
    for (size_t i = 0; i < mac.size(); i++) {
        mac[i] = static_cast<uint8_t>(HexValue(digits[2 * i]) * 16 + HexValue(digits[2 * i + 1]));
    }
    if (std::all_of(mac.begin(), mac.end(), [](uint8_t b) { return b == 0; })) {
        return std::nullopt;
    }
    return mac;
}

std::vector<uint8_t> MagicPacket(const Mac& mac) {
    std::vector<uint8_t> packet(6, 0xFF);
    for (int i = 0; i < 16; i++) {
        packet.insert(packet.end(), mac.begin(), mac.end());
    }
    return packet;
}

std::optional<std::string> MatchChoice(const std::vector<Choice>& choices,
                                       std::string_view wanted) {
    std::string key = Key(wanted);
    if (key.empty()) {
        return std::nullopt;
    }
    auto find = [&](auto matches) -> std::optional<std::string> {
        for (const auto& choice : choices) {
            if (matches(Key(choice.label)) || matches(Key(choice.id))) {
                return choice.id;
            }
        }
        return std::nullopt;
    };
    if (auto id = find([&](const std::string& k) { return k == key; })) {
        return id;
    }
    if (auto id = find([&](const std::string& k) { return k.rfind(key, 0) == 0; })) {
        return id;
    }
    if (auto id = find([&](const std::string& k) { return k.find(key) != std::string::npos; })) {
        return id;
    }
    return find(
        [&](const std::string& k) { return k.size() >= 3 && key.find(k) != std::string::npos; });
}

std::string ValidateCommand(const Command& command) {
    static constexpr const char* kActions[] = {
        "on",   "off",    "volume_up", "volume_down", "set_volume",
        "mute", "unmute", "open_app",  "input",       "play_youtube"};
    if (std::none_of(std::begin(kActions), std::end(kActions),
                     [&](const char* action) { return command.action == action; })) {
        return "action must be one of on, off, volume_up, volume_down, set_volume, mute, unmute, "
               "open_app, input, play_youtube";
    }
    if (command.action == "play_youtube" && !IsYouTubeVideoId(command.value)) {
        return "play_youtube needs value: an 11-character YouTube video id from search_youtube";
    }
    if (command.action == "play_youtube" && command.level >= kYouTubeLaunchForms) {
        return "play_youtube level must be -1, or a launch form 0-4";
    }
    if (command.level < -1 || command.level > 100) {
        return "level must be 0-100, or -1";
    }
    if (command.action == "set_volume" && command.level < 0) {
        return "set_volume needs level 0-100";
    }
    if ((command.action == "volume_up" || command.action == "volume_down") && command.level == 0) {
        return "the volume step must be 1-100, or -1 for 5";
    }
    if ((command.action == "open_app" || command.action == "input") &&
        Trim(command.value).empty()) {
        return command.action + " needs value: the app or the input to open";
    }
    return "";
}

bool IsYouTubeVideoId(std::string_view id) {
    return id.size() == 11 && std::all_of(id.begin(), id.end(), [](char c) {
               return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                      c == '-' || c == '_';
           });
}

std::string YouTubeLaunchPayload(std::string_view app_id, std::string_view video_id, int form) {
    std::string id(video_id);
    std::string head = "{\"id\":" + JsonString(app_id);
    switch (form) {
        case 1:
            return head + ",\"contentId\":" + JsonString("v=" + id) + "}";
        case 2:
            return head + ",\"contentId\":" + JsonString("https://www.youtube.com/watch?v=" + id) +
                   "}";
        case 3:
            return head + ",\"params\":{\"contentTarget\":" + JsonString("v=" + id) + "}}";
        case 4:
            return head + ",\"params\":{\"contentTarget\":" +
                   JsonString("https://www.youtube.com/tv?v=" + id) + "}}";
        default:
            return head + ",\"contentId\":" + JsonString(id) + "}";
    }
}

}  // namespace webos
