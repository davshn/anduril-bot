#pragma once

#include <stdbool.h>

#include "link_proto.h"

void head_link_init(void);
bool head_link_poll(head_state_t *state, int timeout_ms);
