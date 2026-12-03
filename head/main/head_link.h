#pragma once

#include <stdbool.h>

#include "link_proto.h"

void head_link_init(void);
bool head_link_poll(head_state_t *state, int timeout_ms);
// Asks the belly to light both screens. Drives TX only while the line goes out, like the hello.
void head_link_send_wake(void);
