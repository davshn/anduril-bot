#include "head_protocol.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {
constexpr size_t kMaxEmotion = 15;
}  // namespace

std::string HeadLine(const std::string& body) {
    uint8_t sum = 0;
    for (char c : body) {
        sum ^= static_cast<uint8_t>(c);
    }
    char checksum[3];
    snprintf(checksum, sizeof(checksum), "%02X", sum);
    return "$" + body + "*" + checksum + "\n";
}

std::string HeadPoseLine(const char* pose, int stage) {
    return HeadLine(std::string("N1,P,") + pose + "," + std::to_string(stage));
}

std::string HeadVoiceLine(const char* voice) { return HeadLine(std::string("N1,V,") + voice); }

std::string HeadEmotionLine(const char* emotion) {
    return HeadLine(std::string("N1,E,") + HeadEmotionToSend(emotion));
}

std::string HeadScreenLine(bool on) { return HeadLine(on ? "N1,S,on" : "N1,S,off"); }

bool HeadScreenLit(bool belly_screen_on, bool lyrics_shown) {
    return belly_screen_on || lyrics_shown;
}

std::string HeadLyricsOffLine() { return HeadLine("N1,Y,off"); }

namespace {

// The "N1,<type>,<seq>,<k><n>,<part>" lines that carry `text`; type is 'Y' or 'U'.
std::vector<std::string> LyricPartLines(char type, char seq, const std::string& text) {
    std::string clean = text;
    for (char& c : clean) {
        if (c == '$') {
            c = 'S';
        } else if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
            c = ' ';
        }
    }
    std::vector<std::string> parts;
    size_t start = 0;
    do {
        size_t end = std::min(clean.size(), start + kHeadLyricPart);
        while (end < clean.size() && end > start &&
               (static_cast<unsigned char>(clean[end]) & 0xC0) == 0x80) {
            end--;
        }
        parts.push_back(clean.substr(start, end - start));
        start = end;
    } while (start < clean.size() && parts.size() < static_cast<size_t>(kHeadLyricMaxParts));
    std::vector<std::string> lines;
    char count = static_cast<char>('0' + parts.size());
    for (size_t i = 0; i < parts.size(); i++) {
        lines.push_back(HeadLine(std::string("N1,") + type + "," + seq + "," +
                                 static_cast<char>('1' + i) + count + "," + parts[i]));
    }
    return lines;
}

}  // namespace

std::vector<std::string> HeadLyricLines(char seq, const std::string& text) {
    return LyricPartLines('Y', seq, text);
}

std::vector<std::string> HeadLyricNextLines(char seq, const std::string& text) {
    if (text.empty()) {
        return {};
    }
    return LyricPartLines('U', seq, text);
}

char HeadNextLyricSeq(char seq) {
    if (seq >= '0' && seq < '9') {
        return static_cast<char>(seq + 1);
    }
    if (seq == '9') {
        return 'a';
    }
    if (seq >= 'a' && seq < 'z') {
        return static_cast<char>(seq + 1);
    }
    return '0';
}

const char* HeadEmotionToSend(const char* emotion) {
    size_t len = emotion == nullptr ? 0 : strlen(emotion);
    if (len == 0 || len > kMaxEmotion) {
        return "neutral";
    }
    for (size_t i = 0; i < len; i++) {
        char c = emotion[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return "neutral";
        }
    }
    return emotion;
}

const char* HeadPoseForState(DeviceState state, const char* base_pose) {
    switch (state) {
        case kDeviceStateStarting:
        case kDeviceStateActivating:
        case kDeviceStateConnecting:
        case kDeviceStateUpgrading:
            return "trabajando";
        case kDeviceStateWifiConfiguring:
        case kDeviceStateAudioTesting:
            return "necesita";
        case kDeviceStateFatalError:
            return "error";
        default:
            return base_pose;
    }
}

const char* HeadVoiceForState(DeviceState state) {
    switch (state) {
        case kDeviceStateListening:
        case kDeviceStateAudioTesting:
            return "listening";
        case kDeviceStateSpeaking:
            return "speaking";
        default:
            return "idle";
    }
}

HeadRequest HeadLineDetector::Feed(uint8_t byte) {
    if (byte == '$') {
        line_.clear();
        overflow_ = false;
    }
    if (byte == '\r') {
        return HeadRequest::kNone;
    }
    if (byte != '\n') {
        if (line_.size() < kMaxLine) {
            line_ += static_cast<char>(byte);
        } else {
            overflow_ = true;
        }
        return HeadRequest::kNone;
    }
    HeadRequest request = HeadRequest::kNone;
    if (!overflow_ && line_ == "$N1,H*1B") {
        request = HeadRequest::kHello;
    } else if (!overflow_ && line_ == "$N1,W*04") {
        request = HeadRequest::kWake;
    }
    line_.clear();
    overflow_ = false;
    return request;
}
