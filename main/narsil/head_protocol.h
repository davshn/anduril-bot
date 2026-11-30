#ifndef NARSIL_HEAD_PROTOCOL_H_
#define NARSIL_HEAD_PROTOCOL_H_

#include <cstddef>
#include <cstdint>
#include <string>

#include "device_state.h"

std::string HeadLine(const std::string& body);
std::string HeadPoseLine(const char* pose, int stage);
std::string HeadVoiceLine(const char* voice);

const char* HeadPoseForState(DeviceState state, const char* base_pose);
const char* HeadVoiceForState(DeviceState state);

class HeadHelloDetector {
public:
    bool Feed(uint8_t byte);

private:
    static constexpr size_t kMaxLine = 64;
    std::string line_;
    bool overflow_ = false;
};

#endif  // NARSIL_HEAD_PROTOCOL_H_
