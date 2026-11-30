// Host-side tests for head/main/anduril.c, run from the repository root:
//
//   gcc -std=c11 -Wall -Wextra -Werror -Ihead/main -o t head/tools/test_anduril.c head/main/anduril.c -lm
//   ./t head/main/anduril.bin
//
// The argument is the committed art, so a bad regeneration fails here instead
// of leaving the head dark.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "anduril.h"

static int failures;

#define CHECK(cond)                                                \
    do {                                                           \
        if (!(cond)) {                                             \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                            \
        }                                                          \
    } while (0)

static uint8_t *put16(uint8_t *p, uint16_t v)
{
    p[0] = v & 0xFF;
    p[1] = v >> 8;
    return p + 2;
}

// A 4 x 4 sprite: base pixels 0x1234, a 2 x 1 blink patch 0x5678 at (1, 1),
// and one 2 x 2 gem at (2, 2) whose mask covers only its top-left pixel.
// The two bytes of each color differ, so a swapped byte order shows up.
static size_t make_art(uint8_t *buf)
{
    uint8_t *p = buf;
    memcpy(p, "ANDR", 4);
    p += 4;
    p = put16(p, 1);
    p = put16(p, 4);
    p = put16(p, 4);
    p = put16(p, 1);
    p = put16(p, 1);
    p = put16(p, 2);
    p = put16(p, 1);
    p = put16(p, 1);
    p = put16(p, 2);
    p = put16(p, 2);
    p = put16(p, 2);
    p = put16(p, 2);
    for (int i = 0; i < 16; i++) {
        *p++ = 0x12;
        *p++ = 0x34;
    }
    for (int i = 0; i < 2; i++) {
        *p++ = 0x56;
        *p++ = 0x78;
    }
    const uint8_t mask[4] = {1, 0, 0, 0};
    memcpy(p, mask, 4);
    p += 4;
    return (size_t)(p - buf);
}

// Loads a copy of the art with one 16-bit header field replaced.
static bool load_patched(const uint8_t *buf, size_t len, size_t at, uint16_t value)
{
    uint8_t copy[256];
    memcpy(copy, buf, len);
    put16(copy + at, value);
    anduril_art_t art;
    return anduril_load(&art, copy, len);
}

static void check_real_art(const char *path)
{
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f == NULL) {
        return;
    }
    static uint8_t data[512 * 1024];
    size_t len = fread(data, 1, sizeof(data), f);
    fclose(f);

    anduril_art_t art;
    bool loaded = anduril_load(&art, data, len);
    CHECK(loaded);
    if (!loaded) {
        return;
    }
    CHECK(art.gem_count == 2);
    static uint16_t frame[ANDURIL_SCREEN * ANDURIL_SCREEN];
    anduril_render(&art, 0, frame);
    int lit = 0;
    for (int i = 0; i < ANDURIL_SCREEN * ANDURIL_SCREEN; i++) {
        lit += frame[i] != 0;
    }
    CHECK(lit > ANDURIL_SCREEN * ANDURIL_SCREEN / 10);
}

// The panel takes RGB565 big-endian bytes: high byte first in memory.
static bool is_px(const uint16_t *px, uint8_t hi, uint8_t lo)
{
    const uint8_t *b = (const uint8_t *)px;
    return b[0] == hi && b[1] == lo;
}

static uint16_t *find_sprite(uint16_t *frame, int *x0, int *y0)
{
    for (int y = 0; y < ANDURIL_SCREEN; y++) {
        for (int x = 0; x < ANDURIL_SCREEN; x++) {
            if (frame[y * ANDURIL_SCREEN + x] != 0) {
                *x0 = x;
                *y0 = y;
                return &frame[y * ANDURIL_SCREEN + x];
            }
        }
    }
    return NULL;
}

static uint32_t first_ms(bool closed)
{
    for (uint32_t ms = 0; ms < 20000; ms += 10) {
        if (anduril_eyes_closed(ms) == closed) {
            return ms;
        }
    }
    return UINT32_MAX;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: test_anduril <anduril.bin>\n");
        return EXIT_FAILURE;
    }
    check_real_art(argv[1]);

    uint8_t buf[256];
    size_t len = make_art(buf);
    anduril_art_t art;

    CHECK(anduril_load(&art, buf, len));
    CHECK(art.width == 4 && art.height == 4);
    CHECK(art.eyes.x == 1 && art.eyes.w == 2 && art.eyes.h == 1);
    CHECK(art.gem_count == 1 && art.gems[0].x == 2 && art.gems[0].w == 2);

    CHECK(!anduril_load(&art, buf, len - 1));
    buf[0] = 'X';
    CHECK(!anduril_load(&art, buf, len));
    buf[0] = 'A';
    CHECK(!anduril_load(&art, buf, 10));
    CHECK(!anduril_load(&art, buf, len + 1));

    // Every header bound is enforced: these checks keep anduril_render in bounds.
    CHECK(!load_patched(buf, len, 4, 2));    // version
    CHECK(!load_patched(buf, len, 6, 0));    // width
    CHECK(!load_patched(buf, len, 6, 241));  // width above the screen
    CHECK(!load_patched(buf, len, 8, 0));    // height
    CHECK(!load_patched(buf, len, 8, 241));  // height above the screen
    CHECK(!load_patched(buf, len, 10, 3));   // eyes stick out on the right
    CHECK(!load_patched(buf, len, 12, 4));   // eyes stick out at the bottom
    CHECK(!load_patched(buf, len, 14, 0));   // eyes with no width
    CHECK(!load_patched(buf, len, 18, 5));   // too many gems
    CHECK(!load_patched(buf, len, 20, 3));   // gem sticks out on the right
    CHECK(!load_patched(buf, len, 22, 3));   // gem sticks out at the bottom
    CHECK(!load_patched(buf, len, 26, 0));   // gem with no height

    // Blink schedule: 150 ms closed starting 300 ms before each 4.3 s cycle
    // ends, plus an earlier one 300 ms before that in every third cycle.
    CHECK(!anduril_eyes_closed(3999));
    CHECK(anduril_eyes_closed(4000));
    CHECK(anduril_eyes_closed(4149));
    CHECK(!anduril_eyes_closed(4150));
    CHECK(!anduril_eyes_closed(3700));
    CHECK(!anduril_eyes_closed(2 * 4300 + 3699));
    CHECK(anduril_eyes_closed(2 * 4300 + 3700));
    CHECK(!anduril_eyes_closed(2 * 4300 + 3850));
    CHECK(anduril_eyes_closed(2 * 4300 + 4000));

    CHECK(anduril_load(&art, buf, len));
    static uint16_t frame[ANDURIL_SCREEN * ANDURIL_SCREEN];

    // Eyes open: every sprite pixel shows the base, except the glowing gem pixel.
    uint32_t open = first_ms(false);
    CHECK(open != UINT32_MAX);
    anduril_render(&art, open, frame);
    int x0 = -1, y0 = -1;
    uint16_t *s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(x0 == (ANDURIL_SCREEN - 4) / 2);
        CHECK(is_px(&s[1 * ANDURIL_SCREEN + 1], 0x12, 0x34));
        CHECK(is_px(&s[2 * ANDURIL_SCREEN + 3], 0x12, 0x34));
        CHECK(is_px(&s[3 * ANDURIL_SCREEN + 3], 0x12, 0x34));
    }

    // Eyes closed: the blink patch replaces the eye rectangle only.
    uint32_t closed = first_ms(true);
    CHECK(closed != UINT32_MAX);
    anduril_render(&art, closed, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(is_px(&s[1 * ANDURIL_SCREEN + 1], 0x56, 0x78));
        CHECK(is_px(&s[1 * ANDURIL_SCREEN + 2], 0x56, 0x78));
        CHECK(is_px(&s[1 * ANDURIL_SCREEN + 0], 0x12, 0x34));
        CHECK(is_px(&s[2 * ANDURIL_SCREEN + 1], 0x12, 0x34));
    }

    // Gems pulse: the masked pixel brightens over time, unmasked ones never change.
    uint16_t lo = 0xFFFF, hi = 0;
    for (uint32_t ms = 0; ms < 5000; ms += 50) {
        anduril_render(&art, ms, frame);
        s = find_sprite(frame, &x0, &y0);
        if (s == NULL) {
            continue;
        }
        uint16_t gem = s[2 * ANDURIL_SCREEN + 2];
        lo = gem < lo ? gem : lo;
        hi = gem > hi ? gem : hi;
        CHECK(is_px(&s[2 * ANDURIL_SCREEN + 3], 0x12, 0x34));
    }
    CHECK(hi > lo);

    // Gem light math: off at 0 ms; at the peak (1.2 s) each RGB565 channel of
    // 0x1234 (r 2, g 17, b 20) moves 150/256 of the way to white: r 18, g 43, b 26.
    anduril_render(&art, 0, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL && is_px(&s[2 * ANDURIL_SCREEN + 2], 0x12, 0x34));
    anduril_render(&art, 1200, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL && is_px(&s[2 * ANDURIL_SCREEN + 2], 0x95, 0x7A));

    // The face floats: the offset moves both ways and stays small.
    int min = 0, max = 0;
    for (uint32_t ms = 0; ms < 10000; ms += 20) {
        int off = anduril_float_offset(ms);
        min = off < min ? off : min;
        max = off > max ? off : max;
    }
    CHECK(min < 0 && max > 0);
    CHECK(min >= -8 && max <= 8);

    if (failures == 0) {
        printf("test_anduril: all checks passed\n");
    }
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
