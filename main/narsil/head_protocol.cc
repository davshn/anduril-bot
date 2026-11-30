#include "head_protocol.h"

#include <cstdio>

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
