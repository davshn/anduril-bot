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

static uint8_t *fill(uint8_t *p, int pixels, uint8_t value)
{
    memset(p, value, (size_t)pixels * 2);
    return p + pixels * 2;
}

// A 4 x 4 sprite: base pixels 0x1111, a 2 x 1 blink patch 0x2222 at (1, 1),
// one 2 x 2 gem at (2, 2) whose mask covers only its top-left pixel, and three
// faces: happy, a patch 0x3333 at (0, 0) 2 x 1 that leaves the eyes alone and
// has no closed eyes of its own; sad, a patch 0x4444 at (1, 1) 1 x 1 with its
// own closed eyes 0x5555 at (1, 1) 2 x 1; and angry, a patch 0x6666 at (2, 1)
// 1 x 1 that redraws an eye and has no closed eyes of its own.
static size_t make_art(uint8_t *buf)
{
    uint8_t *p = buf;
    memcpy(p, "ANDR", 4);
    p += 4;
    const uint16_t header[] = {
        2, 4, 4,                             // version, width, height
        1, 1, 2, 1,                          // eyes
        1, 3,                                // gem count, face count
        2, 2, 2, 2,                          // gem
        0, 0, 2, 1, 0, 0, 0, 0,              // happy
        1, 1, 1, 1, 1, 1, 2, 1,              // sad
        2, 1, 1, 1, 0, 0, 0, 0,              // angry
    };
    for (size_t i = 0; i < sizeof(header) / sizeof(header[0]); i++) {
        p = put16(p, header[i]);
    }
    p = fill(p, 16, 0x11);
    p = fill(p, 2, 0x22);
    const uint8_t mask[4] = {1, 0, 0, 0};
    memcpy(p, mask, 4);
    p += 4;
    p = fill(p, 2, 0x33);
    p = fill(p, 1, 0x44);
    p = fill(p, 2, 0x55);
    p = fill(p, 1, 0x66);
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
    static uint8_t data[1024 * 1024];
    size_t len = fread(data, 1, sizeof(data), f);
    fclose(f);

    anduril_art_t art;
    bool loaded = anduril_load(&art, data, len);
    CHECK(loaded);
    if (!loaded) {
        return;
    }
    CHECK(art.gem_count == 2);
    CHECK(art.face_count == ANDURIL_FACES - 1);
    static uint16_t neutral[ANDURIL_SCREEN * ANDURIL_SCREEN];
    static uint16_t frame[ANDURIL_SCREEN * ANDURIL_SCREEN];
    anduril_render(&art, ANDURIL_NEUTRAL, 0, neutral);
    for (int face = ANDURIL_NEUTRAL; face < ANDURIL_FACES; face++) {
        anduril_render(&art, (anduril_face_t)face, 0, frame);
        int lit = 0, changed = 0;
        for (int i = 0; i < ANDURIL_SCREEN * ANDURIL_SCREEN; i++) {
            lit += frame[i] != 0;
            changed += frame[i] != neutral[i];
        }
        CHECK(lit > ANDURIL_SCREEN * ANDURIL_SCREEN / 10);
        CHECK(face == ANDURIL_NEUTRAL ? changed == 0 : changed > 100);
    }
    // Every face with open eyes blinks with its own closed eyes; happy and
    // sleepy already have theirs closed.
    for (int face = ANDURIL_HAPPY; face < ANDURIL_FACES; face++) {
        bool own = art.face_blinks[face - 1].w > 0;
        CHECK(own == (face != ANDURIL_HAPPY && face != ANDURIL_SLEEPY));
    }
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
    CHECK(art.face_count == 3 && art.faces[0].w == 2 && art.faces[1].x == 1 && art.faces[2].x == 2);
    CHECK(art.face_blinks[0].w == 0 && art.face_blinks[1].w == 2 && art.face_blinks[2].w == 0);

    CHECK(!anduril_load(&art, buf, len - 1));
    buf[0] = 'X';
    CHECK(!anduril_load(&art, buf, len));
    buf[0] = 'A';
    CHECK(!anduril_load(&art, buf, 10));
    CHECK(!anduril_load(&art, buf, len + 1));

    // Every header bound is enforced: these checks keep anduril_render in bounds.
    CHECK(!load_patched(buf, len, 4, 1));    // version 1 has no faces
    CHECK(!load_patched(buf, len, 6, 0));    // width
    CHECK(!load_patched(buf, len, 6, 241));  // width above the screen
    CHECK(!load_patched(buf, len, 8, 0));    // height
    CHECK(!load_patched(buf, len, 8, 241));  // height above the screen
    CHECK(!load_patched(buf, len, 10, 3));   // eyes stick out on the right
    CHECK(!load_patched(buf, len, 12, 4));   // eyes stick out at the bottom
    CHECK(!load_patched(buf, len, 14, 0));   // eyes with no width
    CHECK(!load_patched(buf, len, 18, 5));   // too many gems
    CHECK(!load_patched(buf, len, 20, 8));   // too many faces
    CHECK(!load_patched(buf, len, 22, 3));   // gem sticks out on the right
    CHECK(!load_patched(buf, len, 24, 3));   // gem sticks out at the bottom
    CHECK(!load_patched(buf, len, 28, 0));   // gem with no height
    CHECK(!load_patched(buf, len, 30, 3));   // face sticks out on the right
    CHECK(!load_patched(buf, len, 48, 4));   // face sticks out at the bottom
    CHECK(!load_patched(buf, len, 34, 0));   // face with no width
    CHECK(!load_patched(buf, len, 54, 3));   // face's closed eyes stick out on the right
    CHECK(!load_patched(buf, len, 42, 1));   // face's closed eyes with a width but no height

    // The belly's emotions, as the server names them, map onto her faces.
    CHECK(anduril_face_for_emotion("neutral") == ANDURIL_NEUTRAL);
    CHECK(anduril_face_for_emotion("happy") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("laughing") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("funny") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("winking") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("cool") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("relaxed") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("confident") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("delicious") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("silly") == ANDURIL_HAPPY);
    CHECK(anduril_face_for_emotion("sad") == ANDURIL_SAD);
    CHECK(anduril_face_for_emotion("crying") == ANDURIL_SAD);
    CHECK(anduril_face_for_emotion("angry") == ANDURIL_ANGRY);
    CHECK(anduril_face_for_emotion("surprised") == ANDURIL_SURPRISED);
    CHECK(anduril_face_for_emotion("shocked") == ANDURIL_SURPRISED);
    CHECK(anduril_face_for_emotion("thinking") == ANDURIL_THINKING);
    CHECK(anduril_face_for_emotion("confused") == ANDURIL_THINKING);
    CHECK(anduril_face_for_emotion("loving") == ANDURIL_LOVING);
    CHECK(anduril_face_for_emotion("kissy") == ANDURIL_LOVING);
    CHECK(anduril_face_for_emotion("embarrassed") == ANDURIL_LOVING);
    CHECK(anduril_face_for_emotion("sleepy") == ANDURIL_SLEEPY);
    CHECK(anduril_face_for_emotion("robot_2") == ANDURIL_NEUTRAL);
    CHECK(anduril_face_for_emotion("") == ANDURIL_NEUTRAL);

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
    anduril_render(&art, ANDURIL_NEUTRAL, open, frame);
    int x0 = -1, y0 = -1;
    uint16_t *s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(x0 == (ANDURIL_SCREEN - 4) / 2);
        CHECK(s[1 * ANDURIL_SCREEN + 1] == 0x1111);
        CHECK(s[2 * ANDURIL_SCREEN + 3] == 0x1111);
        CHECK(s[3 * ANDURIL_SCREEN + 3] == 0x1111);
    }

    // Eyes closed: the blink patch replaces the eye rectangle only.
    uint32_t closed = first_ms(true);
    CHECK(closed != UINT32_MAX);
    anduril_render(&art, ANDURIL_NEUTRAL, closed, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(s[1 * ANDURIL_SCREEN + 1] == 0x2222);
        CHECK(s[1 * ANDURIL_SCREEN + 2] == 0x2222);
        CHECK(s[1 * ANDURIL_SCREEN + 0] == 0x1111);
        CHECK(s[2 * ANDURIL_SCREEN + 1] == 0x1111);
    }

    // A face pastes its patch over the base; one that leaves the eyes alone
    // still blinks.
    anduril_render(&art, ANDURIL_HAPPY, closed, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(s[0] == 0x3333 && s[1] == 0x3333 && s[2] == 0x1111);
        CHECK(s[1 * ANDURIL_SCREEN + 1] == 0x2222);
    }

    // A face with its own closed eyes blinks with them, over its patch.
    anduril_render(&art, ANDURIL_SAD, open, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(s[1 * ANDURIL_SCREEN + 1] == 0x4444);
        CHECK(s[1 * ANDURIL_SCREEN + 2] == 0x1111);
    }
    anduril_render(&art, ANDURIL_SAD, closed, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(s[1 * ANDURIL_SCREEN + 1] == 0x5555);
        CHECK(s[1 * ANDURIL_SCREEN + 2] == 0x5555);
        CHECK(s[2 * ANDURIL_SCREEN + 1] == 0x1111);
    }

    // A face that redraws the neutral eyes and has no closed eyes of its own
    // never blinks.
    for (uint32_t at = 0; at < 2; at++) {
        anduril_render(&art, ANDURIL_ANGRY, at == 0 ? open : closed, frame);
        s = find_sprite(frame, &x0, &y0);
        CHECK(s != NULL);
        if (s != NULL) {
            CHECK(s[1 * ANDURIL_SCREEN + 1] == 0x1111);
            CHECK(s[1 * ANDURIL_SCREEN + 2] == 0x6666);
        }
    }

    // A face the art has no patch for is drawn neutral.
    anduril_render(&art, ANDURIL_SLEEPY, open, frame);
    s = find_sprite(frame, &x0, &y0);
    CHECK(s != NULL);
    if (s != NULL) {
        CHECK(s[0] == 0x1111 && s[1 * ANDURIL_SCREEN + 1] == 0x1111);
    }

    // Gems pulse: the masked pixel brightens over time, unmasked ones never change.
    uint16_t lo = 0xFFFF, hi = 0;
    for (uint32_t ms = 0; ms < 5000; ms += 50) {
        anduril_render(&art, ANDURIL_NEUTRAL, ms, frame);
        s = find_sprite(frame, &x0, &y0);
        if (s == NULL) {
            continue;
        }
        uint16_t gem = s[2 * ANDURIL_SCREEN + 2];
        lo = gem < lo ? gem : lo;
        hi = gem > hi ? gem : hi;
        CHECK(s[2 * ANDURIL_SCREEN + 3] == 0x1111);
    }
    CHECK(hi > lo);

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
