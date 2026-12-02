#ifndef NARSIL_LYRICS_H_
#define NARSIL_LYRICS_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Time-synced lyrics of the song on the TV, followed through the YouTube Lounge events.
// Pure C++, no ESP-IDF, so the same code runs in host tests.
namespace lyrics {

inline constexpr size_t kMaxLines = 400;
inline constexpr size_t kMaxText = 120;
inline constexpr size_t kMaxPayload = 16 * 1024;
inline constexpr uint32_t kMaxMs = 3 * 60 * 60 * 1000;
// Lines show this much before their time: events reach the belly a little late, and reading
// a line just before it is sung feels right.
inline constexpr int64_t kLeadMs = 400;
// A position answer this little behind the clock is jitter, not a seek: it is ignored, so a
// line does not flicker back across its start.
inline constexpr int64_t kIgnoredStepBackMs = 500;
// An empty line shorter than this keeps the line before it instead of showing the note.
inline constexpr uint32_t kShortGapMs = 1500;
// Without the song starting on the TV this long after the lyrics were armed, they are dropped.
inline constexpr int64_t kStartTimeoutMs = 45 * 1000;

// YouTube player states, as the Lounge events report them.
inline constexpr int kUnstarted = -1;
inline constexpr int kEnded = 0;
inline constexpr int kPlaying = 1;
inline constexpr int kPaused = 2;
inline constexpr int kBuffering = 3;
inline constexpr int kCued = 5;

struct Line {
    uint32_t ms;
    std::string text;
};

// The server's "<ms>\t<text>\n" lines. nullopt when the payload breaks a limit, a time is not a
// number, the times go backwards or a text is not valid UTF-8.
std::optional<std::vector<Line>> Parse(std::string_view payload);

// The index of the line sung at `position_ms`, or -1 before the first one.
int IndexAt(const std::vector<Line>& lines, int64_t position_ms);

enum class View { kFace, kNote, kLine };

struct Shown {
    View view = View::kFace;
    std::string text;
    // The next line with words, which waits below the one shown; "" at the end and in an ad.
    std::string next;
    bool operator==(const Shown& other) const {
        return view == other.view && text == other.text && next == other.next;
    }
    bool operator!=(const Shown& other) const { return !(*this == other); }
};

// What the head shows for one song: Anduril's face until the song starts on the TV, then the
// line being sung, or a music note between lines, while paused before the first line and
// during anything that is not the song (an ad). The face comes back when the song ends, another
// video starts, YouTube closes or the lyrics are turned off.
class Session {
public:
    void Load(std::string video_id, std::vector<Line> lines, int64_t now_ms);
    void Off();

    bool armed() const { return !video_id_.empty(); }
    bool started() const { return started_; }
    const std::string& video_id() const { return video_id_; }
    int state() const { return state_; }
    int64_t last_state_ms() const { return last_state_ms_; }

    // A playlistModified event: another video id ends the song.
    void OnPlaylist(std::string_view video_id);
    // A nowPlaying event the TV sent on its own. The song's id starts it; "" (YouTube closed)
    // ends it, and so does another video that is starting (under a second in). Another video
    // further in is a late report about the previous video and is ignored.
    void OnNowPlaying(std::string_view video_id, int state, double current_s, int64_t now_ms);
    // A nowPlaying answer to the getNowPlaying sent at `asked_ms`. It carries the position at
    // that moment, however late it arrives; it is ignored if the state changed since. Before the
    // song started, an answer about it starts it.
    void OnPolledNowPlaying(std::string_view video_id, int state, double current_s,
                            int64_t asked_ms, int64_t now_ms);
    // An onStateChange event, about the video playing now. `current_s` < 0 when it has no time.
    void OnState(int state, double current_s, int64_t now_ms);
    // An ad started (true) or ended (false). The TV sends no event when an ad ends: the next
    // onStateChange with a known state ends it.
    void OnAd(bool playing, int64_t now_ms);
    // Drops lyrics armed for a song that never started. Returns true when it did.
    bool ExpireIfNotStarted(int64_t now_ms);

    // The song position in milliseconds, or nullopt before the song started.
    std::optional<int64_t> Position(int64_t now_ms) const;
    Shown Show(int64_t now_ms) const;

private:
    void Anchor(double current_s, int64_t at_ms);

    std::string video_id_;
    std::vector<Line> lines_;
    int64_t armed_ms_ = 0;
    bool started_ = false;
    bool ad_ = false;
    int state_ = kUnstarted;
    int64_t last_state_ms_ = 0;
    int64_t anchor_position_ms_ = 0;
    int64_t anchor_ms_ = 0;
};

}  // namespace lyrics

#endif  // NARSIL_LYRICS_H_
