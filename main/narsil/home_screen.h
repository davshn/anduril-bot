#ifndef NARSIL_HOME_SCREEN_H_
#define NARSIL_HOME_SCREEN_H_

#include <lvgl.h>

// The belly's home tab, in the dark palette of anduril-proxy with Anduril's amber: the room
// light, the TV's power and volume, and YouTube's previous and next on the TV, below a strip with
// the last line of the conversation. Each control calls the code its voice tool calls and shows
// whether the command is on its way, went through or failed. Every function runs with the LVGL
// lock held; the setters do nothing before HomeScreenCreate.
void HomeScreenCreate(lv_obj_t* page);
void HomeScreenShown(bool shown);
void HomeScreenSetChat(const char* role, const char* content);
void HomeScreenSetStatus(const char* status);

#endif  // NARSIL_HOME_SCREEN_H_
