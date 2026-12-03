#ifndef NARSIL_WEBOS_PROTOCOL_H_
#define NARSIL_WEBOS_PROTOCOL_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// LG webOS second-screen protocol (SSAP over WebSocket), as the aiowebostv
// library that Home Assistant uses implements it.
namespace webos {

constexpr uint16_t kSecurePort = 3001;
constexpr uint16_t kPlainPort = 3000;
constexpr uint16_t kSsdpPort = 1900;
constexpr uint16_t kWakePort = 9;
constexpr const char* kSsdpAddress = "239.255.255.250";
constexpr const char* kSsdpTarget = "urn:lge-com:service:webos-second-screen:1";

std::string SsdpSearch();

struct Tv {
    std::string ip;
    std::string usn;
    std::string name;
};

// Parses an SSDP answer for kSsdpTarget; the TV's address comes from LOCATION.
std::optional<Tv> ParseSsdpReply(std::string_view reply);

std::string Base64(const uint8_t* data, size_t length);
std::string HandshakeRequest(std::string_view host, uint16_t port, std::string_view key);
bool IsHandshakeAccepted(std::string_view response);

enum class Opcode : uint8_t {
    kContinuation = 0x0,
    kText = 0x1,
    kBinary = 0x2,
    kClose = 0x8,
    kPing = 0x9,
    kPong = 0xA,
};

// A client frame, masked with `mask` as RFC 6455 requires.
std::vector<uint8_t> EncodeFrame(Opcode opcode, std::string_view payload,
                                 const std::array<uint8_t, 4>& mask);

struct Frame {
    bool fin = false;
    Opcode opcode = Opcode::kText;
    std::string payload;
    size_t consumed = 0;
};

enum class DecodeStatus { kNeedMore, kFrame, kError };

// Decodes one server frame from the start of `data`.
DecodeStatus DecodeFrame(const uint8_t* data, size_t length, size_t max_payload, Frame* frame);

std::string JsonString(std::string_view text);
// Registration with the signed manifest, or the unsigned one newer firmware asks for.
std::string RegisterMessage(std::string_view client_key, bool signed_manifest = true);
std::string RequestMessage(std::string_view id, std::string_view uri,
                           std::string_view payload_json);

using Mac = std::array<uint8_t, 6>;

std::optional<Mac> ParseMac(std::string_view text);
std::vector<uint8_t> MagicPacket(const Mac& mac);

struct Choice {
    std::string id;
    std::string label;
};

// The id of the choice whose label or id best matches `wanted`, ignoring case,
// accents, spaces and punctuation ("hdmi 2" matches "HDMI_2", "netflix" matches "Netflix").
std::optional<std::string> MatchChoice(const std::vector<Choice>& choices, std::string_view wanted);

struct Command {
    std::string action;
    std::string value;
    int level = -1;
};

// "" when the command is well formed, else what is wrong with it.
std::string ValidateCommand(const Command& command);

// How the TV's command jobs ended, for the last kSize of them, so the belly's screen can follow
// its own commands. Not thread-safe: the TV code holds its lock around it.
class JobOutcomes {
public:
    static constexpr size_t kSize = 8;
    enum class State { kPending, kDone, kFailed, kUnknown };

    void Record(uint32_t job, const std::string& error);
    // `active` says whether the job is still queued or running. kUnknown means its outcome was
    // overwritten by later jobs.
    State Find(uint32_t job, bool active, std::string* error) const;

private:
    struct Entry {
        uint32_t job = 0;
        std::string error;
    };
    std::array<Entry, kSize> entries_;
};

inline constexpr const char* kYouTubeAppId = "youtube.leanback.v4";

// True for an 11-character YouTube video id: letters, digits, '-' and '_'.
bool IsYouTubeVideoId(std::string_view id);

}  // namespace webos

#endif  // NARSIL_WEBOS_PROTOCOL_H_
