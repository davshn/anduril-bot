#ifndef NARSIL_HEAD_LINK_H_
#define NARSIL_HEAD_LINK_H_

void StartHeadLink();

// Records the emotion the belly's display shows, so the head can show it too.
// Safe to call from any task.
void HeadLinkSetEmotion(const char* emotion);

#endif  // NARSIL_HEAD_LINK_H_
