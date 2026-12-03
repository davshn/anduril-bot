#ifndef NARSIL_HEAD_LINK_H_
#define NARSIL_HEAD_LINK_H_

#include <functional>
#include <string>

void StartHeadLink();

// Whether the belly's screen is on. The head stays lit while it is, or while it shows lyrics.
// Safe to call from any task.
void HeadLinkSetScreen(bool on);

// Runs `callback` on the head link task when the head's BOOT button asks for both screens.
// Safe to call from any task.
void HeadLinkOnWake(std::function<void()> callback);

// Records the emotion the belly's display shows, so the head can show it too.
// Safe to call from any task.
void HeadLinkSetEmotion(const char* emotion);

// Queues a light line body such as "N1,L,off" for the head, which carries it to the
// room light. Safe to call from any task. False when the queue is full.
bool HeadLinkSendLight(const std::string& body);

enum class HeadLyricsView { kOff, kNote, kLine };

// What the head shows of the song on the TV: Anduril's face (kOff), a music note, or a lyric
// line in place of the face. Safe to call from any task.
void HeadLinkShowLyrics(HeadLyricsView view, const std::string& text, const std::string& next = "");

#endif  // NARSIL_HEAD_LINK_H_
