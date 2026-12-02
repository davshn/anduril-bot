#ifndef NARSIL_GITHUB_SCREEN_H_
#define NARSIL_GITHUB_SCREEN_H_

#include <lvgl.h>

#include "narsil/belly_tabs.h"

// The GitHub tab: the owner's open pull requests with their CI, a detail view with
// checks and comments, and merge or review behind a confirmation. It draws the client's
// snapshots and queues requests; it never waits on the network. Both functions run
// with the LVGL lock held.
void GitHubScreenCreate(lv_obj_t* page, const BellyTabStyle& style);
void GitHubScreenShown(bool shown);

#endif  // NARSIL_GITHUB_SCREEN_H_
