#pragma once

#include "link_proto.h"

/* Starts NimBLE, loads the FastCon key from NVS and listens on the USB console for
 * "LIGHTKEY <8 hex digits>" to store it. Call after nvs_flash_init(). */
void light_init(void);

/* Queues one light command for the bulbs. Never blocks. */
void light_send(const light_cmd_t *cmd);
