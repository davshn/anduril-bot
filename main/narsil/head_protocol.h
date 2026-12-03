#ifndef NARSIL_HEAD_PROTOCOL_H_
#define NARSIL_HEAD_PROTOCOL_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "device_state.h"

std::string HeadLine(const std::string& body);
std::string HeadPoseLine(const char* pose, int stage);
std::string HeadVoiceLine(const char* voice);
std::string HeadEmotionLine(const char* emotion);

// Bytes of lyric text per line: a line holds 64 bytes before its '\n'.
inline constexpr size_t kHeadLyricPart = 50;
inline constexpr int kHeadLyricMaxParts = 4;

// "N1,S,on" or "N1,S,off": the head lights its screen or turns it dark.
std::string HeadScreenLine(bool on);
// Whether the head's screen is lit: while the belly's is, or while the head shows lyrics.
bool HeadScreenLit(bool belly_screen_on, bool lyrics_shown);

// "N1,Y,off": the head shows Anduril's face again.
std::string HeadLyricsOffLine();
// The lines that show `text` on the head as view `seq` (0-9, a-z): "N1,Y,<seq>,<k><n>,<part>"
// for part k of n, as full as the link allows and never cut inside a UTF-8 character; the
// head joins the parts as they are. An empty `text` is one empty part: a music note. '$'
// becomes 'S', since it starts a line.
std::vector<std::string> HeadLyricLines(char seq, const std::string& text);
// The lines that tell the head the line after the one of view `seq`: "N1,U,<seq>,<k><n>,<part>",
// split exactly like HeadLyricLines. Sent after the view's Y lines; the head shows the line
// once all its parts arrived. An empty `text` gives no lines: the view has no next line.
std::vector<std::string> HeadLyricNextLines(char seq, const std::string& text);
// The view number after `seq`: 0-9, then a-z, then 0 again.
char HeadNextLyricSeq(char seq);

const char* HeadPoseForState(DeviceState state, const char* base_pose);
const char* HeadVoiceForState(DeviceState state);

// The emotion to send: `emotion` itself if the head can parse it (1-15 of a-z,
// 0-9 and _), otherwise "neutral".
const char* HeadEmotionToSend(const char* emotion);

// What a line from the head asks for: "N1,H" says it booted, "N1,W" that its BOOT button was
// pressed and both screens should light.
enum class HeadRequest { kNone, kHello, kWake };

class HeadLineDetector {
public:
    HeadRequest Feed(uint8_t byte);

private:
    static constexpr size_t kMaxLine = 64;
    std::string line_;
    bool overflow_ = false;
};

#endif  // NARSIL_HEAD_PROTOCOL_H_
