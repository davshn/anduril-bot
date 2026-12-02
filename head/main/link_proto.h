#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LINK_MAX_LINE 64
#define LINK_HELLO    "$N1,H*1B\n"
#define LINK_POSES    5
#define LINK_MAX_EMOTION 16

typedef enum {
    LIGHT_NONE = 0,
    LIGHT_OFF,
    LIGHT_ON,
    LIGHT_BRIGHTNESS,
    LIGHT_RGB,
    LIGHT_WHITE,
} light_kind_t;

typedef struct {
    light_kind_t kind;
    uint8_t percent;
    uint8_t red;
    uint8_t green;
    uint8_t blue;
    uint8_t warm;
    uint8_t cool;
} light_cmd_t;

typedef struct {
    char pose[16];
    int stage;
    char voice[12];
    char emotion[LINK_MAX_EMOTION];
    light_cmd_t light;
} head_state_t;

typedef struct {
    char line[LINK_MAX_LINE + 1];
    size_t len;
    bool overflow;
} link_reader_t;

extern const char *const LINK_POSE_NAMES[LINK_POSES];

void link_reader_reset(link_reader_t *reader);
bool link_reader_feed(link_reader_t *reader, uint8_t byte, head_state_t *state);
int link_pose_index(const char *pose);
