#ifndef NARSIL_HEAD_PROTOCOL_H_
#define NARSIL_HEAD_PROTOCOL_H_

#include <cstddef>
#include <cstdint>
#include <string>

#include "device_state.h"

std::string HeadLine(const std::string& body);
std::string HeadPoseLine(const char* pose, int stage);
std::string HeadVoiceLine(const char* voice);
std::string HeadEmotionLine(const char* emotion);

const char* HeadPoseForState(DeviceState state, const char* base_pose);
const char* HeadVoiceForState(DeviceState state);

// The emotion to send: `emotion` itself if the head can parse it (1-15 of a-z,
// 0-9 and _), otherwise "neutral".
const char* HeadEmotionToSend(const char* emotion);

class HeadHelloDetector {
public:
    bool Feed(uint8_t byte);

private:
    static constexpr size_t kMaxLine = 64;
    std::string line_;
    bool overflow_ = false;
};

#endif  // NARSIL_HEAD_PROTOCOL_H_
