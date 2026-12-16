#ifndef NARSIL_WAKE_PAUSE_H_
#define NARSIL_WAKE_PAUSE_H_

// Whether a wake word was said on purpose, without ESP-IDF. The owner says it after a
// pause and keeps it short ("Anduril", "Anduril, pon música"); a TV or people talking
// nearby go on without one. The voice activity of each audio frame builds the current
// stretch of speech: speech after a silence shorter than the pause continues it, so the
// stretch only restarts after a real pause. A wake word heard while that stretch has
// lasted longer than the limit is taken for background talk.
namespace narsil {

class WakePause {
public:
    WakePause(int pause_ms, int max_speech_ms);

    // Forget what was heard: a silence long enough for a pause is assumed before.
    void Reset();
    void Observe(bool is_speech, int duration_ms);

    // How long the current or last stretch of speech has lasted, its short gaps included.
    int SpeechMs() const { return speech_ms_; }
    bool IsOnPurpose() const { return speech_ms_ <= max_speech_ms_; }

private:
    int pause_ms_;
    int max_speech_ms_;
    int silence_ms_ = 0;
    int speech_ms_ = 0;
};

}  // namespace narsil

#endif
