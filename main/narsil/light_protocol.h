#ifndef NARSIL_LIGHT_PROTOCOL_H_
#define NARSIL_LIGHT_PROTOCOL_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace head_light {

struct Color {
    uint8_t red = 0;
    uint8_t green = 0;
    uint8_t blue = 0;
    uint8_t warm_white = 0;
    uint8_t cool_white = 0;
};

// A Spanish or English color name ("azul", "rojo", "blanco cálido", "blue") or "#RRGGBB".
std::optional<Color> ParseColor(std::string_view text);

struct Request {
    std::string power;
    std::string color;
    int brightness = -1;
};

// What the belly last sent; the bulbs never confirm it.
struct Status {
    bool known = false;
    bool on = false;
    int brightness = 100;
    std::string color;
};

struct Plan {
    // Bodies of head link lines, such as "N1,L,off", in the order to send them.
    std::vector<std::string> lines;
    std::string error;
};

// The head link lines that carry `request` to the bulbs. `power` is "", "on" or "off";
// `brightness` is -1 (unchanged) or 0-100, where 0 turns the light off.
Plan PlanRequest(const Request& request);

// `status` after the head sent `request`, which PlanRequest accepted.
Status Apply(const Status& status, const Request& request);

}  // namespace head_light

#endif  // NARSIL_LIGHT_PROTOCOL_H_
