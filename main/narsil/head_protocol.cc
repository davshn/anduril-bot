#include "head_protocol.h"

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

bool HeadHelloDetector::Feed(uint8_t byte) {
    if (byte == '$') {
        line_.clear();
        overflow_ = false;
    }
    if (byte == '\r') {
        return false;
    }
    if (byte != '\n') {
        if (line_.size() < kMaxLine) {
            line_ += static_cast<char>(byte);
        } else {
            overflow_ = true;
        }
        return false;
    }
    bool hello = !overflow_ && line_ == "$N1,H*1B";
    line_.clear();
    overflow_ = false;
    return hello;
}
