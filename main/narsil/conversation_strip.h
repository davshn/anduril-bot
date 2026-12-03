#ifndef NARSIL_CONVERSATION_STRIP_H_
#define NARSIL_CONVERSATION_STRIP_H_

#include <lvgl.h>

// The strip above every tab: the last line of the conversation and the voice status. It lives on
// the screen, over the tabs' pages, so talking to Anduril never changes the tab on screen. Every
// function runs with the LVGL lock held; the setters do nothing before ConversationStripCreate.
constexpr int kConversationStripTop = 12;
constexpr int kConversationStripHeight = 46;
// Where a tab's content starts, below the strip and its gap.
constexpr int kConversationStripBottom = kConversationStripTop + kConversationStripHeight + 12;

void ConversationStripCreate(lv_obj_t* screen, int x, int width);
void ConversationStripSetChat(const char* role, const char* content);
void ConversationStripSetStatus(const char* status);

#endif  // NARSIL_CONVERSATION_STRIP_H_
