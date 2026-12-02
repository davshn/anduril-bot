#pragma once

#include <stddef.h>
#include <stdint.h>

#include "link_proto.h"

#define FASTCON_KEY_LEN   4
#define FASTCON_FRAME_LEN 24
#define FASTCON_ADV_LEN   31
#define FASTCON_INNER_LEN 12
#define FASTCON_LEVEL_MAX 127

/* Light data for a group command: on bit + 7-bit level, blue, red, green, warm, cool.
 * Brightness is the bare level without the on bit, as the BRMesh app sends it; it sets
 * *level (1-127), which on, colors and whites carry after the on bit. */
size_t fastcon_light_data(const light_cmd_t *cmd, uint8_t *level, uint8_t out[6]);

/* Inner payload of a group command (all bulbs: group 0). */
size_t fastcon_group_inner(uint8_t group, const uint8_t *light, size_t light_len, uint8_t out[FASTCON_INNER_LEN]);

/* The whitened 24-byte frame the bulbs read after the 0xFFF0 company ID. */
void fastcon_frame(const uint8_t key[FASTCON_KEY_LEN], uint8_t seq, const uint8_t *inner, size_t inner_len,
                   uint8_t out[FASTCON_FRAME_LEN]);

/* Legacy advertising data: flags, then manufacturer data 0xFFF0 + frame. */
size_t fastcon_adv_data(const uint8_t frame[FASTCON_FRAME_LEN], uint8_t out[FASTCON_ADV_LEN]);
