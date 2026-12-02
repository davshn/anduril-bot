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

static const char *LONG_LINE = "Una línea larga e inventada que no cabe en dos filas grandes";

static lyrics_page_t page_of(const lyrics_fonts_t *fonts, const char *cur, const char *next)
{
    lyrics_page_t page;
    lyrics_page_set(fonts, false, cur, next, &page);
    return page;
}

static void check_page_layout(const lyrics_fonts_t *fonts)
{
    const int max_width = SCREEN - 2 * LYRICS_MARGIN;
    lyrics_page_t page;

    // Short lines: the large font, the current line above the next one, both inside the band.
    page = page_of(fonts, "Hola", "Adiós");
    CHECK(page.cur_layout.font == 0 && page.next_layout.font == 0);
    CHECK(page.cur_layout.rows == 1 && page.next_layout.rows == 1);
    CHECK(!page.cur_layout.cut && !page.next_layout.cut && !page.note);
    CHECK(page.cur_y >= LYRICS_TOP && page.cur_y + page.cur_h <= page.next_y);
    CHECK(page.next_y + page.next_h <= LYRICS_BOTTOM);
    CHECK(page.next_y - (page.cur_y + page.cur_h) == LYRICS_BLOCK_GAP);
    // The pair is centered in the band.
    CHECK(abs((page.cur_y - LYRICS_TOP) - (LYRICS_BOTTOM - (page.next_y + page.next_h))) <= 1);

    // Two rows each still use the large font.
    page = page_of(fonts, "Primera línea inventada", "Segunda línea inventada");
    CHECK(page.cur_layout.font == 0 && page.next_layout.font == 0);
    CHECK(page.cur_layout.rows == 2 && page.next_layout.rows == 2);
    CHECK(page.cur_layout.row[1].end == strlen(page.cur));
    CHECK(page.next_y + page.next_h <= LYRICS_BOTTOM && page.cur_y >= LYRICS_TOP);

    // A current line that needs more than 2 rows moves both to the small font, so they keep one size.
    page = page_of(fonts, LONG_LINE, "Hola");
    CHECK(page.cur_layout.font == 1 && page.next_layout.font == 1);
    CHECK(page.cur_layout.rows > 2 && page.cur_layout.rows <= 3 && !page.cur_layout.cut);
    CHECK(page.next_layout.rows == 1);
    // Likewise when only the next line is long.
    page = page_of(fonts, "Hola", LONG_LINE);
    CHECK(page.cur_layout.font == 1 && page.next_layout.font == 1);
    CHECK(page.cur_layout.rows == 1 && page.next_layout.rows > 2 && !page.next_layout.cut);
    CHECK(page.next_y + page.next_h <= LYRICS_BOTTOM && page.cur_y >= LYRICS_TOP);

    // Too long even for 3 small rows: cut with "...", still inside the margins.
    char huge[201];
    for (int i = 0; i < 200; i++) {
        huge[i] = i % 7 == 6 ? ' ' : 'm';
    }
    huge[200] = '\0';
    page = page_of(fonts, huge, huge);
    CHECK(page.cur_layout.font == 1 && page.next_layout.font == 1);
    CHECK(page.cur_layout.rows == 3 && page.cur_layout.cut);
    CHECK(page.next_layout.rows == 3 && page.next_layout.cut);
    for (int r = 0; r < 3; r++) {
        CHECK(page.cur_layout.row[r].width <= max_width && page.next_layout.row[r].width <= max_width);
    }
    CHECK(page.cur_y >= LYRICS_TOP && page.next_y + page.next_h <= LYRICS_BOTTOM);
    page = page_of(fonts, "Hola", huge);
    CHECK(page.cur_layout.font == 1 && !page.cur_layout.cut && page.next_layout.cut);

    // No next line: the current one alone, centered.
    page = page_of(fonts, "Hola", "");
    CHECK(page.next_layout.rows == 0 && page.next_h == 0);
    CHECK(abs((page.cur_y - LYRICS_TOP) - (LYRICS_BOTTOM - (page.cur_y + page.cur_h))) <= 1);

    // The note takes the current line's place and the next line waits below it.
    lyrics_page_t note;
    lyrics_page_set(fonts, true, "", "Primera línea inventada", &note);
    CHECK(note.note && note.cur_layout.rows == 0 && note.cur_h == LYRICS_NOTE_H);
    CHECK(note.next_layout.font == 0 && note.next_layout.rows == 2);
    CHECK(note.cur_y >= LYRICS_TOP && note.cur_y + note.cur_h < note.next_y);
    CHECK(note.next_y + note.next_h <= LYRICS_BOTTOM);
    lyrics_page_set(fonts, true, "", LONG_LINE, &note);
    CHECK(note.next_layout.font == 1 && note.next_y + note.next_h <= LYRICS_BOTTOM);
    lyrics_page_set(fonts, true, "", "", &note);
    CHECK(note.note && note.next_h == 0);
    CHECK(abs((note.cur_y - LYRICS_TOP) - (LYRICS_BOTTOM - (note.cur_y + note.cur_h))) <= 1);

    // Following: the waiting line becomes the current one.
    lyrics_page_t old = page_of(fonts, "Primera", "Segunda");
    lyrics_page_t fresh = page_of(fonts, "Segunda", "Tercera");
    CHECK(lyrics_page_follows(&old, &fresh));
    fresh = page_of(fonts, "Otra", "Tercera");
    CHECK(!lyrics_page_follows(&old, &fresh));
    old = page_of(fonts, "Primera", "");
    fresh = page_of(fonts, "Segunda", "");
    CHECK(!lyrics_page_follows(&old, &fresh));
    // From the note, to the line that waited under it; never to a note.
    lyrics_page_set(fonts, true, "", "Segunda", &old);
    fresh = page_of(fonts, "Segunda", "Tercera");
    CHECK(lyrics_page_follows(&old, &fresh));
    lyrics_page_set(fonts, true, "", "", &fresh);
    CHECK(!lyrics_page_follows(&old, &fresh));
    old = page_of(fonts, "Primera", "Segunda");
    lyrics_page_set(fonts, true, "", "Segunda", &fresh);
    CHECK(!lyrics_page_follows(&old, &fresh));
    // A chorus line that repeats still follows.
    old = page_of(fonts, "La la", "La la");
    fresh = page_of(fonts, "La la", "Fin");
    CHECK(lyrics_page_follows(&old, &fresh));

    // Text beyond what the link carries is cut, never overrun.
    char longer[400];
    memset(longer, 'a', sizeof(longer) - 1);
    longer[sizeof(longer) - 1] = '\0';
    page = page_of(fonts, longer, longer);
    CHECK(strlen(page.cur) == LYRICS_TEXT_MAX && strlen(page.next) == LYRICS_TEXT_MAX);
}

static void check_scroll(void)
{
    CHECK(lyrics_ease_out(0) == 0);
    CHECK(lyrics_ease_out(LYRICS_SLIDE_MS) == 1000);
    CHECK(lyrics_ease_out(LYRICS_SLIDE_MS + 1) == 1000);
    CHECK(lyrics_ease_out(100000) == 1000);

    CHECK(lyrics_scroll_offset(0, 80) == 0);
    CHECK(lyrics_scroll_offset(LYRICS_SLIDE_MS, 80) == 80);
    CHECK(lyrics_scroll_offset(LYRICS_SLIDE_MS + 250, 80) == 80);
    CHECK(lyrics_scroll_offset(4000000000u, 80) == 80);
    CHECK(lyrics_scroll_offset(100, 0) == 0);
    // Ease-out: at half the time it has moved the cubic curve's 7/8 of the way.
    CHECK(lyrics_scroll_offset(LYRICS_SLIDE_MS / 2, 80) == 70);
    // It never moves backwards and never overshoots.
    int last = 0;
    for (uint32_t ms = 0; ms <= LYRICS_SLIDE_MS + 100; ms++) {
        int offset = lyrics_scroll_offset(ms, 123);
        CHECK(offset >= last && offset <= 123);
        last = offset;
    }
    // The first steps are the fastest.
    CHECK(lyrics_scroll_offset(40, 100) - lyrics_scroll_offset(0, 100) >
          lyrics_scroll_offset(400, 100) - lyrics_scroll_offset(360, 100));
}

static int max_green(int top, int bottom)
{
    int best = 0;
    for (int y = top; y < bottom; y++) {
        for (int x = 0; x < SCREEN; x++) {
            uint16_t p = frame[y * SCREEN + x];
            uint16_t c = (uint16_t)((p >> 8) | (p << 8));
            int green = (c >> 5) & 0x3F;
            best = green > best ? green : best;
        }
    }
    return best;
}

static void check_page_render(const lyrics_fonts_t *fonts)
{
    lyrics_page_t page = page_of(fonts, "Canción de prueba", "Línea que sigue");
    memset(frame, 0xAB, sizeof(frame));
    lyrics_render_page(fonts, &page, 0, frame);
    extent_t e = lit_extent();
    CHECK(e.lit > 400);
    CHECK(e.top >= LYRICS_TOP && e.bottom < LYRICS_BOTTOM);
    CHECK(e.left >= LYRICS_MARGIN && e.right < SCREEN - LYRICS_MARGIN);
    // The current line is bright, the next one dimmed to about 45 %, and both are drawn.
    int cur = max_green(page.cur_y, page.cur_y + page.cur_h);
    int next = max_green(page.next_y, page.next_y + page.next_h);
    CHECK(cur >= 58);
    CHECK(next > 0 && next * 100 >= cur * 40 && next * 100 <= cur * 50);
    // The gap between them is empty.
    CHECK(max_green(page.cur_y + page.cur_h, page.next_y) == 0);

    // A page without text draws nothing.
    page = page_of(fonts, "", "");
    lyrics_render_page(fonts, &page, 0, frame);
    CHECK(lit_extent().lit == 0);

    // The note with the next line below it: amber above, dim text below, all in the band.
    lyrics_page_t note;
    lyrics_page_set(fonts, true, "", "Primera línea inventada", &note);
    for (uint32_t ms = 0; ms < 3200; ms += 200) {
        lyrics_render_page(fonts, &note, ms, frame);
        e = lit_extent();
        CHECK(e.lit > 400 && e.top >= LYRICS_TOP && e.bottom < LYRICS_BOTTOM);
    }
    lyrics_render_page(fonts, &note, 0, frame);
    CHECK(max_green(note.next_y, note.next_y + note.next_h) > 0);
    CHECK(max_green(LYRICS_TOP, note.next_y - 1) > 0);
    // The note alone floats like Anduril.
    lyrics_page_set(fonts, true, "", "", &note);
    int low = 999, high = 0;
    for (uint32_t ms = 0; ms < 3200; ms += 100) {
        lyrics_render_page(fonts, &note, ms, frame);
        e = lit_extent();
        CHECK(e.top >= LYRICS_TOP && e.bottom < LYRICS_BOTTOM);
        low = e.top < low ? e.top : low;
        high = e.top > high ? e.top : high;
    }
    CHECK(high > low);

    // The longest text, large and small, stays inside the band.
    char huge[201];
    memset(huge, 'W', 200);
    huge[200] = '\0';
    page = page_of(fonts, huge, huge);
    lyrics_render_page(fonts, &page, 0, frame);
    e = lit_extent();
    CHECK(e.top >= LYRICS_TOP && e.bottom < LYRICS_BOTTOM);
    CHECK(e.left >= LYRICS_MARGIN && e.right < SCREEN - LYRICS_MARGIN);
}

static uint16_t other[SCREEN * SCREEN];

static void check_slide(const lyrics_fonts_t *fonts)
{
    lyrics_page_t old = page_of(fonts, "Primera línea inventada", "Segunda línea inventada");
    lyrics_page_t fresh = page_of(fonts, "Segunda línea inventada", "Tercera línea inventada");
    CHECK(lyrics_page_follows(&old, &fresh));

    // At the end it is the new page, pixel for pixel, with nothing of the sung line left.
    lyrics_render_page(fonts, &fresh, 0, other);
    lyrics_render_slide(fonts, &old, &fresh, LYRICS_SLIDE_MS, 0, frame);
    CHECK(memcmp(frame, other, sizeof(frame)) == 0);
    lyrics_render_slide(fonts, &old, &fresh, LYRICS_SLIDE_MS + 1000, 0, frame);
    CHECK(memcmp(frame, other, sizeof(frame)) == 0);

    // At the start the sung line is where it was, bright; the waiting one is dimmed in its place.
    lyrics_render_slide(fonts, &old, &fresh, 0, 0, frame);
    CHECK(max_green(old.cur_y, old.cur_y + old.cur_h) >= 58);
    int waiting = max_green(old.next_y, old.next_y + old.next_h);
    CHECK(waiting > 0 && waiting < 40);

    // Midway it is neither page, and the waiting line has brightened.
    lyrics_render_slide(fonts, &old, &fresh, LYRICS_SLIDE_MS / 2, 0, frame);
    CHECK(memcmp(frame, other, sizeof(frame)) != 0);
    CHECK(max_green(fresh.cur_y, fresh.cur_y + fresh.cur_h) >= 50);

    // Every frame of the slide, from a line, from the note, and with the long text, stays
    // inside the band.
    lyrics_page_t note;
    lyrics_page_set(fonts, true, "", "Segunda línea inventada", &note);
    char huge[201];
    memset(huge, 'W', 200);
    huge[200] = '\0';
    lyrics_page_t big_old = page_of(fonts, huge, "Una línea larga e inventada que no cabe en dos filas grandes");
    lyrics_page_t big_new = page_of(fonts, "Una línea larga e inventada que no cabe en dos filas grandes", huge);
    const lyrics_page_t *from[] = {&old, &note, &big_old};
    const lyrics_page_t *to[] = {&fresh, &fresh, &big_new};
    for (int pair = 0; pair < 3; pair++) {
        CHECK(lyrics_page_follows(from[pair], to[pair]));
        for (uint32_t t = 0; t <= LYRICS_SLIDE_MS; t += 10) {
            lyrics_render_slide(fonts, from[pair], to[pair], t, 700, frame);
            extent_t e = lit_extent();
            CHECK(e.lit > 0 && e.top >= LYRICS_TOP && e.bottom < LYRICS_BOTTOM);
        }
    }

    // The sung line fades as it leaves: its brightest pixel only gets dimmer.
    int previous = 64;
    for (uint32_t t = 0; t <= LYRICS_SLIDE_MS; t += 40) {
        lyrics_render_slide(fonts, &old, &fresh, t, 0, frame);
        int top = old.cur_y - lyrics_scroll_offset(t, old.next_y - fresh.cur_y);
        // Above the waiting line (which stays a gap below it) only the sung line is drawn.
        int leaving = max_green(LYRICS_TOP, top + old.cur_h > LYRICS_TOP ? top + old.cur_h : LYRICS_TOP);
        CHECK(leaving <= previous);
        previous = leaving;
    }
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
    if (lyrics_fonts_load(&fonts, data, data_len)) {
        check_page_layout(&fonts);
        check_scroll();
        check_page_render(&fonts);
        check_slide(&fonts);
    }

    if (failures == 0) {
        printf("test_lyrics: all checks passed\n");
    }
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
