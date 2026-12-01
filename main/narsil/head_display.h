#ifndef NARSIL_HEAD_DISPLAY_H_
#define NARSIL_HEAD_DISPLAY_H_

#include "head_link.h"

// A display that also passes every emotion it shows to the head.
template <typename BaseDisplay>
class HeadMirroredDisplay : public BaseDisplay {
public:
    using BaseDisplay::BaseDisplay;

    bool SetEmotion(const char* emotion) override {
        HeadLinkSetEmotion(emotion);
        return BaseDisplay::SetEmotion(emotion);
    }
};

#endif  // NARSIL_HEAD_DISPLAY_H_
