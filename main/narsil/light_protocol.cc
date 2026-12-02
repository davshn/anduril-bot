#include "narsil/light_protocol.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace head_light {

namespace {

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

// The white the BRMesh app sends, and the bulbs' warm and cool white channels alone.
constexpr Color White() { return Color{0, 0, 0, 126, 129}; }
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
    {"blanco", White()},
    {"white", White()},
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

std::string ColorLine(const Color& color) {
    char body[32];
    if (IsWhite(color)) {
        std::snprintf(body, sizeof(body), "N1,L,white,%u,%u", color.warm_white, color.cool_white);
    } else {
        std::snprintf(body, sizeof(body), "N1,L,rgb,%02x%02x%02x", color.red, color.green,
                      color.blue);
    }
    return body;
}

bool TurnsOff(const Request& request) { return request.power == "off" || request.brightness == 0; }

}  // namespace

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

Plan PlanRequest(const Request& request) {
    Plan plan;
    if (request.power != "" && request.power != "on" && request.power != "off") {
        plan.error = "power must be \"on\", \"off\" or \"\".";
        return plan;
    }
    if (request.brightness < -1 || request.brightness > 100) {
        plan.error = "brightness must be 0-100, or -1 to keep it.";
        return plan;
    }
    std::optional<Color> color;
    if (!Trim(request.color).empty()) {
        color = ParseColor(request.color);
        if (!color) {
            plan.error = "Unknown color \"" + request.color + "\": use a color name or #RRGGBB.";
            return plan;
        }
    }
    if (TurnsOff(request)) {
        plan.lines.push_back("N1,L,off");
        return plan;
    }
    if (request.brightness > 0) {
        plan.lines.push_back("N1,L,bri," + std::to_string(request.brightness));
    }
    if (color) {
        plan.lines.push_back(ColorLine(*color));
    }
    if (plan.lines.empty() && request.power == "on") {
        plan.lines.push_back("N1,L,on");
    }
    if (plan.lines.empty()) {
        plan.error = "Nothing to change: give power, color or brightness.";
    }
    return plan;
}

Status Apply(const Status& status, const Request& request) {
    Status next = status;
    next.known = true;
    if (TurnsOff(request)) {
        next.on = false;
        return next;
    }
    next.on = true;
    if (request.brightness > 0) {
        next.brightness = request.brightness;
    }
    std::string_view color = Trim(request.color);
    if (!color.empty()) {
        next.color = std::string(color);
    }
    return next;
}

}  // namespace head_light
