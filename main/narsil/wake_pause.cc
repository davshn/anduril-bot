#include "narsil/wake_pause.h"

#include <algorithm>
#include <climits>

namespace narsil {

WakePause::WakePause(int pause_ms, int max_speech_ms)
    : pause_ms_(std::max(pause_ms, 0)), max_speech_ms_(std::max(max_speech_ms, 0)) {
    Reset();
}

void WakePause::Reset() {
    silence_ms_ = pause_ms_;
    speech_ms_ = 0;
}

void WakePause::Observe(bool is_speech, int duration_ms) {
    if (duration_ms <= 0) {
        return;
    }
    if (!is_speech) {
        silence_ms_ = std::min(silence_ms_, INT_MAX - duration_ms) + duration_ms;
        return;
    }
    if (silence_ms_ >= pause_ms_) {
        speech_ms_ = 0;
    } else {
        speech_ms_ = std::min(speech_ms_, INT_MAX - silence_ms_) + silence_ms_;
    }
    silence_ms_ = 0;
    speech_ms_ = std::min(speech_ms_, INT_MAX - duration_ms) + duration_ms;
}

}  // namespace narsil
