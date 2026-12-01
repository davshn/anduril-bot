#include "narsil/magic_home_protocol.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>

namespace magic_home {

namespace {

constexpr uint8_t kStateHead = 0x81;
constexpr uint8_t kPowerOn = 0x23;
constexpr uint8_t kPowerOff = 0x24;
constexpr uint8_t kPersist = 0x31;
constexpr uint8_t kWriteColors = 0xF0;
constexpr uint8_t kWriteWhites = 0x0F;
constexpr uint8_t kTerminator = 0x0F;

Frame WithChecksum(std::initializer_list<uint8_t> bytes) {
    Frame frame(bytes);
    unsigned sum = 0;
    for (uint8_t byte : frame) {
        sum += byte;
    }
    frame.push_back(static_cast<uint8_t>(sum & 0xFF));
    return frame;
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

bool IsHex(std::string_view text) {
    return std::all_of(text.begin(), text.end(),
                       [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; });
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

// Lower-cases ASCII, folds Spanish accented vowels and collapses spaces.
std::string Normalize(std::string_view text) {
    static constexpr struct {
        const char* utf8;
        char ascii;
    } kFolds[] = {{"á", 'a'}, {"é", 'e'}, {"í", 'i'}, {"ó", 'o'}, {"ú", 'u'},
                  {"ü", 'u'}, {"ñ", 'n'}, {"Á", 'a'}, {"É", 'e'}, {"Í", 'i'},
                  {"Ó", 'o'}, {"Ú", 'u'}, {"Ü", 'u'}, {"Ñ", 'n'}};
    std::string out;
    text = Trim(text);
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
        if (std::isspace(static_cast<unsigned char>(next))) {
            if (!out.empty() && out.back() != ' ') {
                out.push_back(' ');
            }
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(next))));
    }
    if (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

struct NamedColor {
    const char* name;
    Color color;
};

constexpr Color Rgb(uint8_t red, uint8_t green, uint8_t blue) {
    return Color{red, green, blue, 0, 0};
}

constexpr Color Warm() { return Color{0, 0, 0, 255, 0}; }
constexpr Color Cool() { return Color{0, 0, 0, 0, 255}; }

constexpr NamedColor kNamedColors[] = {
    {"rojo", Rgb(255, 0, 0)},
    {"red", Rgb(255, 0, 0)},
    {"verde", Rgb(0, 255, 0)},
    {"green", Rgb(0, 255, 0)},
    {"azul", Rgb(0, 0, 255)},
    {"blue", Rgb(0, 0, 255)},
    {"amarillo", Rgb(255, 200, 0)},
    {"yellow", Rgb(255, 200, 0)},
    {"naranja", Rgb(255, 100, 0)},
    {"anaranjado", Rgb(255, 100, 0)},
    {"orange", Rgb(255, 100, 0)},
    {"morado", Rgb(150, 0, 255)},
    {"purpura", Rgb(150, 0, 255)},
    {"violeta", Rgb(150, 0, 255)},
    {"lila", Rgb(180, 100, 255)},
    {"purple", Rgb(150, 0, 255)},
    {"rosado", Rgb(255, 60, 150)},
    {"rosa", Rgb(255, 60, 150)},
    {"pink", Rgb(255, 60, 150)},
    {"fucsia", Rgb(255, 0, 255)},
    {"magenta", Rgb(255, 0, 255)},
    {"cian", Rgb(0, 255, 255)},
    {"cyan", Rgb(0, 255, 255)},
    {"turquesa", Rgb(0, 255, 180)},
    {"celeste", Rgb(80, 180, 255)},
    {"blanco", Rgb(255, 255, 255)},
    {"white", Rgb(255, 255, 255)},
    {"blanco calido", Warm()},
    {"calido", Warm()},
    {"luz calida", Warm()},
    {"warm white", Warm()},
    {"warm", Warm()},
    {"blanco frio", Cool()},
    {"frio", Cool()},
    {"luz fria", Cool()},
    {"cool white", Cool()},
    {"cool", Cool()},
};

bool IsWhite(const Color& color) { return color.warm_white != 0 || color.cool_white != 0; }

uint8_t Scale(uint8_t value, uint8_t from_max, int percent) {
    if (from_max == 0) {
        return 0;
    }
    int target = (255 * percent + 50) / 100;
    return static_cast<uint8_t>((value * target + from_max / 2) / from_max);
}

Color ScaleTo(const Color& color, int percent) {
    Color out = color;
    if (IsWhite(color)) {
        uint8_t top = std::max(color.warm_white, color.cool_white);
        out.warm_white = Scale(color.warm_white, top, percent);
        out.cool_white = Scale(color.cool_white, top, percent);
    } else {
        uint8_t top = std::max({color.red, color.green, color.blue});
        out.red = Scale(color.red, top, percent);
        out.green = Scale(color.green, top, percent);
        out.blue = Scale(color.blue, top, percent);
    }
    return out;
}

Color CurrentColor(const State& state) {
    if (state.red != 0 || state.green != 0 || state.blue != 0) {
        return Rgb(state.red, state.green, state.blue);
    }
    if (state.warm_white != 0 || state.cool_white != 0) {
        return Color{0, 0, 0, state.warm_white, state.cool_white};
    }
    return Rgb(255, 255, 255);
}

}  // namespace

std::optional<Device> ParseDiscoveryReply(std::string_view reply) {
    reply = Trim(reply);
    size_t first = reply.find(',');
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    size_t second = reply.find(',', first + 1);
    if (second == std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view ip = reply.substr(0, first);
    std::string_view mac = reply.substr(first + 1, second - first - 1);
    std::string_view model = reply.substr(second + 1);
    size_t extra = model.find(',');
    if (extra != std::string_view::npos) {
        model = model.substr(0, extra);
    }
    if (!IsIpv4(ip) || mac.size() != 12 || !IsHex(mac)) {
        return std::nullopt;
    }
    Device device{std::string(ip), std::string(mac), std::string(model)};
    std::transform(device.mac.begin(), device.mac.end(), device.mac.begin(), [](char c) {
        return static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    });
    return device;
}

Wire WireFor(uint8_t model, uint8_t version) {
    switch (model) {
        case 0x07:
        case 0x0E:
        case 0x1E:
        case 0x25:
            return Wire::k9Byte;
        case 0x35:
            return version >= 10 ? Wire::kUnsupported : Wire::k9Byte;
        case 0x01:
        case 0x02:
        case 0x03:
        case 0x09:
        case 0x10:
        case 0x19:
        case 0x1A:
        case 0x1C:
        case 0x93:
        case 0x94:
        case 0x95:
        case 0x96:
        case 0x97:
        case 0xA1:
        case 0xA2:
        case 0xA3:
        case 0xA4:
        case 0xA6:
        case 0xA7:
            return Wire::kUnsupported;
        default:
            return Wire::k8Byte;
    }
}

std::optional<State> ParseState(const uint8_t* data, size_t length) {
    if (data == nullptr || length < kStateLength || data[0] != kStateHead) {
        return std::nullopt;
    }
    unsigned sum = 0;
    for (size_t i = 0; i + 1 < kStateLength; i++) {
        sum += data[i];
    }
    if ((sum & 0xFF) != data[kStateLength - 1]) {
        return std::nullopt;
    }
    State state;
    state.model = data[1];
    state.on = data[2] == kPowerOn;
    state.red = data[6];
    state.green = data[7];
    state.blue = data[8];
    state.warm_white = data[9];
    state.version = data[10];
    state.cool_white = data[11];
    return state;
}

Frame StateQuery() { return WithChecksum({kStateHead, 0x8A, 0x8B}); }

Frame PowerCommand(bool on) { return WithChecksum({0x71, on ? kPowerOn : kPowerOff, kTerminator}); }

Frame ColorCommand(Wire wire, uint8_t red, uint8_t green, uint8_t blue) {
    if (wire == Wire::k9Byte) {
        return WithChecksum({kPersist, red, green, blue, 0x00, 0x00, kWriteColors, kTerminator});
    }
    return WithChecksum({kPersist, red, green, blue, 0x00, kWriteColors, kTerminator});
}

Frame WhiteCommand(Wire wire, uint8_t warm, uint8_t cool) {
    if (wire == Wire::k9Byte) {
        return WithChecksum({kPersist, 0x00, 0x00, 0x00, warm, cool, kWriteWhites, kTerminator});
    }
    return WithChecksum(
        {kPersist, 0x00, 0x00, 0x00, std::max(warm, cool), kWriteWhites, kTerminator});
}

std::optional<Color> ParseColor(std::string_view text) {
    text = Trim(text);
    if (text.size() == 7 && text[0] == '#' && IsHex(text.substr(1))) {
        auto nibble = [](char c) {
            return std::isdigit(static_cast<unsigned char>(c))
                       ? c - '0'
                       : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10;
        };
        auto channel = [&](size_t at) {
            return static_cast<uint8_t>(nibble(text[at]) * 16 + nibble(text[at + 1]));
        };
        Color color = Rgb(channel(1), channel(3), channel(5));
        if (color.red == 0 && color.green == 0 && color.blue == 0) {
            return std::nullopt;
        }
        return color;
    }
    std::string name = Normalize(text);
    for (const auto& named : kNamedColors) {
        if (name == named.name) {
            return named.color;
        }
    }
    return std::nullopt;
}

int BrightnessPercent(const State& state) {
    uint8_t top = std::max({state.red, state.green, state.blue});
    if (top == 0) {
        top = std::max(state.warm_white, state.cool_white);
    }
    return (top * 100 + 127) / 255;
}

Plan PlanRequest(const State& current, Wire wire, const Request& request) {
    Plan plan;
    if (request.power != "" && request.power != "on" && request.power != "off") {
        plan.error = "power must be \"on\", \"off\" or empty";
        return plan;
    }
    if (request.brightness < -1 || request.brightness > 100) {
        plan.error = "brightness must be 0-100, or -1 to keep it";
        return plan;
    }
    std::optional<Color> color;
    if (!Trim(request.color).empty()) {
        color = ParseColor(request.color);
        if (!color) {
            plan.error = "unknown color \"" + request.color +
                         "\": use a color name such as azul or blanco cálido, or #RRGGBB";
            return plan;
        }
    }
    if (wire == Wire::kUnsupported) {
        plan.error = "this light's model is not supported yet";
        return plan;
    }
    if (request.power == "off" || request.brightness == 0) {
        plan.frames.push_back(PowerCommand(false));
        return plan;
    }
    bool change_levels = color.has_value() || request.brightness > 0;
    if (request.power == "on" || (change_levels && !current.on)) {
        plan.frames.push_back(PowerCommand(true));
    }
    if (change_levels) {
        Color target = color ? *color : CurrentColor(current);
        int percent = request.brightness;
        if (percent < 0) {
            int now = BrightnessPercent(current);
            percent = current.on && now > 0 ? now : 100;
        }
        target = ScaleTo(target, percent);
        if (IsWhite(target)) {
            plan.frames.push_back(WhiteCommand(wire, target.warm_white, target.cool_white));
        } else {
            plan.frames.push_back(ColorCommand(wire, target.red, target.green, target.blue));
        }
    }
    if (plan.frames.empty()) {
        plan.error = "nothing to change: give power, color or brightness";
    }
    return plan;
}

}  // namespace magic_home
