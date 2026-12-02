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
    {"verde menta", Rgb(60, 255, 150)},
    {"menta", Rgb(60, 255, 150)},
    {"verde agua", Rgb(0, 255, 170)},
    {"aguamarina", Rgb(60, 255, 200)},
    {"verde lima", Rgb(150, 255, 0)},
    {"verde limon", Rgb(150, 255, 0)},
    {"lima", Rgb(150, 255, 0)},
    {"verde claro", Rgb(100, 255, 100)},
    {"verde oscuro", Rgb(0, 120, 0)},
    {"verde esmeralda", Rgb(0, 200, 80)},
    {"esmeralda", Rgb(0, 200, 80)},
    {"verde oliva", Rgb(110, 130, 0)},
    {"oliva", Rgb(110, 130, 0)},
    {"azul claro", Rgb(100, 170, 255)},
    {"azul cielo", Rgb(80, 180, 255)},
    {"azul rey", Rgb(30, 60, 255)},
    {"azul oscuro", Rgb(0, 0, 140)},
    {"azul marino", Rgb(0, 0, 120)},
    {"indigo", Rgb(75, 0, 200)},
    {"anil", Rgb(75, 0, 200)},
    {"rojo oscuro", Rgb(150, 0, 0)},
    {"granate", Rgb(130, 0, 30)},
    {"vino", Rgb(120, 0, 40)},
    {"carmesi", Rgb(220, 0, 50)},
    {"coral", Rgb(255, 90, 70)},
    {"salmon", Rgb(255, 120, 100)},
    {"durazno", Rgb(255, 150, 90)},
    {"melocoton", Rgb(255, 150, 90)},
    {"naranja oscuro", Rgb(255, 70, 0)},
    {"dorado", Rgb(255, 170, 0)},
    {"oro", Rgb(255, 170, 0)},
    {"ambar", Rgb(255, 140, 0)},
    {"mostaza", Rgb(220, 170, 0)},
    {"amarillo claro", Rgb(255, 240, 100)},
    {"lavanda", Rgb(190, 140, 255)},
    {"morado oscuro", Rgb(90, 0, 160)},
    {"rosa claro", Rgb(255, 150, 200)},
    {"rosa pastel", Rgb(255, 150, 200)},
    {"rosa fuerte", Rgb(255, 20, 120)},
    {"rosa chicle", Rgb(255, 80, 170)},
    {"blanco", White()},
    {"blanco neutro", White()},
    {"blanco natural", White()},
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

Request ResolveBrightness(const Request& request, const Status& status) {
    Request resolved = request;
    if (request.brightness == -1 && request.brightness_change != 0) {
        resolved.brightness = std::clamp(status.brightness + request.brightness_change, 1, 100);
    }
    resolved.brightness_change = 0;
    return resolved;
}

Plan PlanRequest(const Request& request) {
    Plan plan;
    if (request.power != "" && request.power != "on" && request.power != "off") {
        plan.error = "No entendí si encender o apagar la luz.";
        return plan;
    }
    if (request.brightness < -1 || request.brightness > 100) {
        plan.error = "El brillo va de 0 a 100 por ciento.";
        return plan;
    }
    std::optional<Color> color;
    std::string_view color_text = Trim(request.color);
    if (!color_text.empty()) {
        color = ParseColor(color_text);
        if (!color) {
            plan.error = "No conozco el color " + std::string(color_text) +
                         ". Prueba con otro parecido de la lista o con su código #RRGGBB.";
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
        plan.error =
            "No dijiste qué cambiar de la luz: encenderla, apagarla, el color o el brillo.";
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
