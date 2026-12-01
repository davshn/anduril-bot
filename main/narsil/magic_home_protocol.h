#ifndef NARSIL_MAGIC_HOME_PROTOCOL_H_
#define NARSIL_MAGIC_HOME_PROTOCOL_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Magic Home (Zengge / LEDENET) local protocol, as the flux_led library
// implements it: UDP discovery on port 48899 and TCP control on port 5577.
namespace magic_home {

constexpr uint16_t kDiscoveryPort = 48899;
constexpr uint16_t kControlPort = 5577;
constexpr const char* kDiscoveryMessage = "HF-A11ASSISTHREAD";
constexpr size_t kStateLength = 14;

using Frame = std::vector<uint8_t>;

struct Device {
    std::string ip;
    std::string mac;
    std::string model;
};

// Parses a discovery reply such as "192.168.1.20,B4E842E10588,AK001-ZJ2145".
std::optional<Device> ParseDiscoveryReply(std::string_view reply);

enum class Wire { k8Byte, k9Byte, kUnsupported };

// The frame family a device speaks, from its model number and firmware version.
Wire WireFor(uint8_t model, uint8_t version);

struct State {
    uint8_t model = 0;
    uint8_t version = 0;
    bool on = false;
    uint8_t red = 0;
    uint8_t green = 0;
    uint8_t blue = 0;
    uint8_t warm_white = 0;
    uint8_t cool_white = 0;
};

// Parses the 14-byte answer to StateQuery().
std::optional<State> ParseState(const uint8_t* data, size_t length);

Frame StateQuery();
Frame PowerCommand(bool on);
Frame ColorCommand(Wire wire, uint8_t red, uint8_t green, uint8_t blue);
Frame WhiteCommand(Wire wire, uint8_t warm, uint8_t cool);

struct Color {
    uint8_t red = 0;
    uint8_t green = 0;
    uint8_t blue = 0;
    uint8_t warm_white = 0;
    uint8_t cool_white = 0;
};

// A Spanish or English color name ("azul", "rojo", "blanco cálido", "blue") or "#RRGGBB".
std::optional<Color> ParseColor(std::string_view text);

// 0-100: the brightest channel of the light as it is now.
int BrightnessPercent(const State& state);

struct Request {
    std::string power;
    std::string color;
    int brightness = -1;
};

struct Plan {
    std::vector<Frame> frames;
    std::string error;
};

// The frames that take the light from `current` to what `request` asks.
// `power` is "", "on" or "off"; `brightness` is -1 (unchanged) or 0-100.
Plan PlanRequest(const State& current, Wire wire, const Request& request);

}  // namespace magic_home

#endif  // NARSIL_MAGIC_HOME_PROTOCOL_H_
