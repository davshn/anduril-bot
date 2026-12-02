#ifndef NARSIL_TRACK_LOOKUP_H_
#define NARSIL_TRACK_LOOKUP_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "narsil/lyrics.h"

// How the belly finds the lyrics of the video YouTube plays after the song it was asked for:
// the title from YouTube's oEmbed becomes artist and track, LRCLIB's answers become versions of
// the song, one version is chosen by the video's length and its LRC becomes lyric lines. The
// rules port server/providers/youtube/play_song.py and run against the same cases
// (server/tests/lyrics_cases.json). Pure C++ with cJSON, no ESP-IDF, so host tests run it.
namespace track {

// A version whose length is this close to the video's is the video's song.
inline constexpr double kMatchSeconds = 2.0;
inline constexpr double kLooseSeconds = 4.0;
// Versions whose first sung line starts this close to each other agree on the timing.
inline constexpr int64_t kFirstLineSpreadMs = 1500;

// The most a lookup reads from each service.
inline constexpr size_t kMaxOembedBytes = 8 * 1024;
inline constexpr size_t kMaxGetBytes = 64 * 1024;
inline constexpr size_t kMaxSearchBytes = 192 * 1024;
// Bounds on the timed lines read from one LRC text, so a crafted row of many timestamps cannot
// copy its text without limit.
inline constexpr size_t kMaxStampsPerRow = 16;
inline constexpr size_t kMaxRawLines = 4 * lyrics::kMaxLines;

inline constexpr const char* kUserAgent = "anduril-bot (https://github.com/davshn/anduril-bot)";

struct Query {
    std::string artist;
    std::string track;
};

// Artist and track from a YouTube title such as "Artist - Song (Official Video) [4K]"; without
// an artist in the title, the channel (minus " - Topic", "VEVO"...) is the artist.
Query CleanTitle(std::string_view title, std::string_view channel);

struct Title {
    std::string title;
    std::string channel;
};

// The title and channel of an oEmbed answer; nullopt without a title.
std::optional<Title> ParseOembed(std::string_view json);

struct Entry {
    int64_t id = -1;
    double duration = 0;
    std::string lrc;
};

// The versions with synced lyrics in LRCLIB's answer: one object (/api/get) or an array
// (/api/search). With `near_duration` >= 0 only those within kLooseSeconds of it are kept, so a
// long answer does not stay in memory. Invalid JSON gives none.
std::vector<Entry> ParseEntries(std::string_view json, double near_duration = -1);
// Adds the entries whose id `into` does not have yet.
void MergeEntries(std::vector<Entry>& into, std::vector<Entry> more);
// True when an entry is within kMatchSeconds of `duration`, so a search is not needed.
bool HasMatch(const std::vector<Entry>& entries, double duration);

struct RawLine {
    int64_t ms;
    std::string text;
};

// The timed lines of an LRC text, sorted, [offset:] applied: the first kMaxStampsPerRow times of
// a row and the first kMaxRawLines lines.
std::vector<RawLine> ParseLrc(std::string_view lrc);
// A lyric text as the head shows it: ASCII quotes and dashes, no control characters, single
// spaces, at most lyrics::kMaxText bytes cut on a character boundary.
std::string CleanLine(std::string_view text);
// The first lyrics::kMaxLines lines as the belly's lyric lines: cleaned, with repeats in a row
// dropped and as many as fit lyrics::kMaxPayload. Empty when a time is beyond lyrics::kMaxMs.
std::vector<lyrics::Line> Compact(const std::vector<RawLine>& lines);
std::vector<lyrics::Line> LinesFromLrc(std::string_view lrc);
// When the first sung line of an LRC starts.
std::optional<int64_t> FirstLineMs(std::string_view lrc);

// The index of the version for a video of `duration` seconds: among those within kMatchSeconds
// (else kLooseSeconds) the one whose first line most of them agree on; ties keep their order.
std::optional<size_t> ChooseEntry(const std::vector<Entry>& entries, double duration);

std::string UrlEncode(std::string_view text);
std::string OembedUrl(std::string_view video_id);
std::string LrclibGetUrl(std::string_view artist, std::string_view track, double duration);
std::string LrclibSearchUrl(std::string_view artist, std::string_view track);

enum class Source { kPlaylist, kNowPlaying };
enum class Move { kNone, kNewVideo, kMaybeClosed };

// What a Lounge event says about the video being followed. `polled` is a nowPlaying answer to
// the belly's own getNowPlaying; `song_pending` is lyrics armed for a video that has not started
// on the TV yet, when the events may still be about the video that was playing before. A
// nowPlaying with no video is only "maybe closed": YouTube also says it between two videos, so
// the TV's DIAL state decides (see AppOpen).
Move ClassifyMove(Source source, std::string_view video_id, std::string_view followed_id,
                  bool polled, double current_s, bool song_pending);

// Whether the TV's YouTube app is still there: DIAL named its screen and did not say it stopped.
bool AppOpen(std::string_view dial_state, bool has_screen);

// Whether a nowPlaying with no video needs a DIAL check: once the TV said the app is open, the
// empty answers that follow need none until a video was seen again.
bool ClosedCheckDue(bool open_since_last_video);

// Whether the Lounge session behind a failed request is gone, so it must be joined again: the
// event stream answered 400, 401, 404 or 410, or nothing at all (-1).
bool EventsSessionLost(int status);
// Same for getNowPlaying, which answers 400 or 401 once the session or its token expired.
bool AskSessionLost(int status);

// The wait before rejoin attempt `attempt` (0 is the first), in milliseconds: 2, 4, 8, 16, 30
// and 30 seconds, about two minutes in all; -1 once the attempts are used up.
int RejoinDelayMs(int attempt);

// The ofs of the next command in a Lounge session: a cast sent setPlaylist as message 0, so its
// next command is 1; a session opened only to follow (a rejoin, "follow") starts at 0.
int FirstCommandOfs(bool cast);

// Whether a Lounge event shows that the TV's screen is behind the session: a nowPlaying or a
// state change. An events 200 alone does not, so it never resets the rejoin backoff.
bool ShowsScreen(std::string_view event_name);

// Caps the rejoins actually sent: kPerSong while one cast or follow lasts and kPerHour in any
// hour, so a session that keeps failing cannot flood YouTube's servers.
class RejoinBudget {
public:
    static constexpr int kPerSong = 12;
    static constexpr int kPerHour = 30;
    static constexpr int64_t kHourMs = 3600000;

    void NewSong() { song_ = 0; }
    // Takes one rejoin at `now_ms`; false when either cap is used up.
    bool Take(int64_t now_ms);

private:
    int song_ = 0;
    int64_t sent_ms_[kPerHour] = {};
    int count_ = 0;
    int next_ = 0;
};

}  // namespace track

#endif  // NARSIL_TRACK_LOOKUP_H_
