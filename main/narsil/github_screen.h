#ifndef NARSIL_GITHUB_SCREEN_H_
#define NARSIL_GITHUB_SCREEN_H_

#include <lvgl.h>

// The GitHub tab, in the home screen's card style below the conversation strip: the owner's open
// pull requests as cards with their repository, number and CI; tapping one shows its title,
// checks and comments in place of the list, with merge or review behind a confirmation. It draws
// the client's snapshots and queues requests; it never waits on the network. Both functions run
// with the LVGL lock held.
void GitHubScreenCreate(lv_obj_t* page);
void GitHubScreenShown(bool shown);

#endif  // NARSIL_GITHUB_SCREEN_H_
