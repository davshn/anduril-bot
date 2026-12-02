#ifndef NARSIL_HEAD_LINK_H_
#define NARSIL_HEAD_LINK_H_

#include <string>

void StartHeadLink();

// Records the emotion the belly's display shows, so the head can show it too.
// Safe to call from any task.
void HeadLinkSetEmotion(const char* emotion);

// Queues a light line body such as "N1,L,off" for the head, which carries it to the
// room light. Safe to call from any task. False when the queue is full.
bool HeadLinkSendLight(const std::string& body);

#endif  // NARSIL_HEAD_LINK_H_
