// Host-side tests for head/main/lyrics_view.c, run from the repository root:
//
//   gcc -std=c11 -Wall -Wextra -Werror -Ihead/main -o t head/tools/test_lyrics.c head/main/lyrics_view.c head/main/anduril.c -lm
//   ./t head/main/lyrics_font.bin
//
// The argument is the committed font, so a bad regeneration fails here instead of leaving the
// lyrics blank. The lyrics are made up.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "anduril.h"
#include "lyrics_view.h"

#define SCREEN ANDURIL_SCREEN

static int failures;

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                \
        }                                                              \
    } while (0)

static uint8_t data[256 * 1024];
static size_t data_len;
static uint16_t frame[SCREEN * SCREEN];

typedef struct {
    int left, right, top, bottom, lit;
} extent_t;

static extent_t lit_extent(void)
{
    extent_t e = {SCREEN, -1, SCREEN, -1, 0};
    for (int y = 0; y < SCREEN; y++) {
        for (int x = 0; x < SCREEN; x++) {
            if (frame[y * SCREEN + x] != 0) {
                e.lit++;
                e.left = x < e.left ? x : e.left;
                e.right = x > e.right ? x : e.right;
                e.top = y < e.top ? y : e.top;
                e.bottom = y > e.bottom ? y : e.bottom;
            }
        }
    }
    return e;
}

static bool loads_with(size_t len)
{
    lyrics_fonts_t fonts;
    return lyrics_fonts_load(&fonts, data, len);
}

static bool loads_patched(size_t at, uint8_t value)
{
    uint8_t saved = data[at];
    data[at] = value;
    bool loaded = loads_with(data_len);
    data[at] = saved;
    return loaded;
}

static void check_loading(void)
{
    lyrics_fonts_t fonts;
    CHECK(lyrics_fonts_load(&fonts, data, data_len));
    CHECK(fonts.count == 2);
    CHECK(fonts.fonts[0].size == 30 && fonts.fonts[1].size == 20);
    CHECK(fonts.fonts[0].count == 190 && fonts.fonts[1].count == 190);

    // Every cut is caught, not only the obvious ones.
    bool any_truncated = false;
    for (size_t len = 0; len < data_len; len += len < 4096 ? 1 : 977) {
        any_truncated |= loads_with(len);
    }
    CHECK(!any_truncated);
    CHECK(!loads_with(data_len - 1));
    data[data_len] = 0;
    CHECK(!loads_with(data_len + 1));

    CHECK(!loads_patched(0, 'X'));
    CHECK(!loads_patched(4, 0));
    CHECK(!loads_patched(4, 3));
    // The first glyph of the large font: codepoint 0x20 at byte 10. A codepoint above the next
    // one breaks the sorted order.
    CHECK(!loads_patched(11, 0x01));
    // Its bitmap offset (bytes 18-21) far past the bitmaps.
    CHECK(!loads_patched(21, 0x7F));
    // Its height (byte 15) taller than the ascent.
    CHECK(!loads_patched(15, 200));
}

static void check_layout(const lyrics_fonts_t *fonts)
{
    lyrics_layout_t layout;
    const int max_width = SCREEN - 2 * LYRICS_MARGIN;

    lyrics_layout(fonts, "Hola", &layout);
    CHECK(layout.font == 0 && layout.rows == 1 && !layout.cut);
    CHECK(layout.row[0].start == 0 && layout.row[0].end == 4);
    CHECK(layout.row[0].width > 0 && layout.row[0].width < max_width);

    // Spaces at either end and between words do not count.
    lyrics_layout(fonts, "  Hola  ", &layout);
    CHECK(layout.rows == 1 && layout.row[0].start == 2 && layout.row[0].end == 6);

    // A line a little too long for one row wraps at a space, still in the large font.
    const char *two = "Primera línea inventada";
    lyrics_layout(fonts, two, &layout);
    CHECK(layout.font == 0 && layout.rows == 2 && !layout.cut);
    CHECK(two[layout.row[0].end] == ' ');
    CHECK(layout.row[1].end == strlen(two));

    // Too long for the large font: the small one.
    const char *long_line =
        "Una línea larga e inventada que no cabe en cuatro filas grandes de letras";
    lyrics_layout(fonts, long_line, &layout);
    CHECK(layout.font == 1 && !layout.cut);
    CHECK(layout.row[layout.rows - 1].end == strlen(long_line));
    for (int r = 0; r < layout.rows; r++) {
        CHECK(layout.row[r].width <= max_width);
        CHECK(r == layout.rows - 1 || long_line[layout.row[r].end] == ' ');
    }

    // Too long for both: cut, with "..." on the last row, still inside the margins.
    char huge[201];
    for (int i = 0; i < 200; i++) {
        huge[i] = i % 7 == 6 ? ' ' : 'm';
    }
    huge[200] = '\0';
    lyrics_layout(fonts, huge, &layout);
    CHECK(layout.font == 1 && layout.cut && layout.rows == LYRICS_MAX_ROWS);
    for (int r = 0; r < layout.rows; r++) {
        CHECK(layout.row[r].width <= max_width);
    }

    // A word wider than a row is split between characters, never inside one.
    char word[121];
    for (int i = 0; i < 60; i++) {
        memcpy(word + 2 * i, "ñ", 2);
    }
    word[120] = '\0';
    lyrics_layout(fonts, word, &layout);
    CHECK(layout.rows > 1);
    for (int r = 0; r < layout.rows; r++) {
        CHECK(layout.row[r].start % 2 == 0 && layout.row[r].end % 2 == 0);
        CHECK(layout.row[r].width <= max_width);
    }

    lyrics_layout(fonts, "", &layout);
    CHECK(layout.rows == 0 && !layout.cut);
    lyrics_layout(fonts, "   ", &layout);
    CHECK(layout.rows == 0 && !layout.cut);
}

static void check_render(const lyrics_fonts_t *fonts)
{
    memset(frame, 0xAB, sizeof(frame));
    lyrics_render(fonts, "", frame);
    CHECK(lit_extent().lit == 0);

    lyrics_render(fonts, "Canción de prueba", frame);
    extent_t e = lit_extent();
    CHECK(e.lit > 200);
    CHECK(e.top >= LYRICS_TOP && e.bottom < LYRICS_BOTTOM);
    CHECK(e.left >= LYRICS_MARGIN && e.right < SCREEN - LYRICS_MARGIN);
    // Centered: as much black on the left as on the right, and above as below.
    CHECK(abs(e.left - (SCREEN - 1 - e.right)) <= 3);
    CHECK(abs((e.top - LYRICS_TOP) - (LYRICS_BOTTOM - 1 - e.bottom)) <= 8);

    // Accents draw their marks: "á" reaches higher than "a".
    lyrics_render(fonts, "a", frame);
    int plain_top = lit_extent().top;
    lyrics_render(fonts, "á", frame);
    CHECK(lit_extent().top < plain_top);

    // Characters the font lacks and malformed UTF-8 are skipped.
    lyrics_render(fonts, "\xe2\x99\xaa\xff\xc3", frame);
    CHECK(lit_extent().lit == 0);

    // The longest text stays inside the band.
    char huge[201];
    memset(huge, 'W', 200);
    huge[200] = '\0';
    lyrics_render(fonts, huge, frame);
    e = lit_extent();
    CHECK(e.top >= LYRICS_TOP && e.bottom < LYRICS_BOTTOM);
    CHECK(e.left >= LYRICS_MARGIN && e.right < SCREEN - LYRICS_MARGIN);
}

static void check_note(void)
{
    lyrics_render_note(0, frame);
    extent_t still = lit_extent();
    CHECK(still.lit > 400);
    CHECK(still.top >= LYRICS_TOP && still.bottom < LYRICS_BOTTOM);
    CHECK(still.left > 80 && still.right < 160);
    // It floats with Anduril's timing.
    int lowest = still.top, highest = still.top;
    for (uint32_t ms = 0; ms < 10000; ms += 100) {
        lyrics_render_note(ms, frame);
        int top = lit_extent().top;
        lowest = top > lowest ? top : lowest;
        highest = top < highest ? top : highest;
    }
    CHECK(lowest > highest);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s head/main/lyrics_font.bin\n", argv[0]);
        return EXIT_FAILURE;
    }
    FILE *f = fopen(argv[1], "rb");
    if (f == NULL) {
        perror(argv[1]);
        return EXIT_FAILURE;
    }
    data_len = fread(data, 1, sizeof(data) - 1, f);
    fclose(f);

    check_loading();
    lyrics_fonts_t fonts;
    if (lyrics_fonts_load(&fonts, data, data_len)) {
        check_layout(&fonts);
        check_render(&fonts);
    }
    check_note();

    if (failures == 0) {
        printf("test_lyrics: all checks passed\n");
    }
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
