#ifndef NARSIL_YOUTUBE_LOUNGE_H_
#define NARSIL_YOUTUBE_LOUNGE_H_

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Requests and answers of YouTube's Lounge API, the channel the phone's cast button uses to
// tell the TV's YouTube app what to play, and of the TV's DIAL server that names its screen.
namespace lounge {

inline constexpr int kDialPort = 36866;
inline constexpr const char* kDialOrigin = "package:com.google.android.youtube";
inline constexpr const char* kTokenUrl =
    "https://www.youtube.com/api/lounge/pairing/get_lounge_token_batch";
inline constexpr const char* kAvailabilityUrl =
    "https://www.youtube.com/api/lounge/pairing/get_screen_availability";
inline constexpr const char* kConnectUrl =
    "https://www.youtube.com/api/lounge/bc/bind?RID=1&VER=8&CVER=1&auth_failure_option=send_error";
inline constexpr const char* kBindUrl = "https://www.youtube.com/api/lounge/bc/bind";

struct DialApp {
    std::string state;
    std::string screen_id;
};

struct BindSession {
    std::string sid;
    std::string gsession;
    std::string aid;
};

std::string DialAppUrl(std::string_view tv_ip);
// The app's state and screen id from the TV's DIAL answer; nullopt when it has no state.
std::optional<DialApp> ParseDialApp(std::string_view xml);

std::string FormEncode(const std::vector<std::pair<std::string, std::string>>& fields);

std::string TokenBody(std::string_view screen_id);
// The lounge token of the first screen, or "" when there is none.
std::string ParseLoungeToken(std::string_view json);

std::string AvailabilityBody(std::string_view lounge_token);
bool IsScreenOnline(std::string_view json);

std::string ConnectBody(std::string_view lounge_token, std::string_view device_id,
                        std::string_view name);
// The session ids and the last event id from the connect answer.
std::optional<BindSession> ParseBindSession(std::string_view text);

std::string CommandUrl(std::string_view lounge_token, const BindSession& session,
                       std::string_view name, int rid = 1);
std::string SetPlaylistBody(std::string_view video_id);
// A command with no arguments, such as getNowPlaying or stopVideo; `ofs` counts the commands
// sent in the session.
std::string CommandBody(std::string_view command, int ofs);

// The long poll that streams the session's events.
std::string PollUrl(std::string_view lounge_token, const BindSession& session,
                    std::string_view name);

struct Event {
    long long id;
    std::string name;
    std::string data;  // the event's JSON object, or "" when it has none
};

// Splits the bind stream ("<length>\n[[id,["name",{...}]],...]", in pieces of any size) into
// events, by bracket balance.
class EventStream {
public:
    std::vector<Event> Feed(std::string_view bytes);
    void Reset() { buffer_.clear(); }

private:
    static constexpr size_t kMaxBuffer = 64 * 1024;
    std::string buffer_;
};

// The string value of `key` in an event's data, or "" when it has none.
std::string EventField(std::string_view data, std::string_view key);

}  // namespace lounge

#endif  // NARSIL_YOUTUBE_LOUNGE_H_
