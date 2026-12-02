#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The lyrics screen: the line being sung, bright, with the next one dimmed below it, both
// word-wrapped and centered on black; a music note takes the place of the line between lines.
// When the next line comes due everything slides up. Pure C, no ESP-IDF, so the same code
// runs in host-side tests.

#define LYRICS_FONTS    2
#define LYRICS_MAX_ROWS 5
// The band the text is centered in: below the voice dot and above the bottom rows the prism
// cube does not show.
#define LYRICS_TOP      34
#define LYRICS_BOTTOM   196
#define LYRICS_MARGIN   10
#define LYRICS_ROW_GAP  3
#define LYRICS_TEXT_RGB 0xFFF1D6
#define LYRICS_NOTE_RGB 0xFFB347
// The longest line a page holds (the link carries 4 parts of 50 bytes).
#define LYRICS_TEXT_MAX 200
// The space between the current line and the next one.
#define LYRICS_BLOCK_GAP 8
// The height the floating note takes where the current line goes.
#define LYRICS_NOTE_H 76
// How long the slide to the next line takes, and how bright the waiting line is, in percent.
#define LYRICS_SLIDE_MS    400
#define LYRICS_DIM_PERCENT 45

typedef struct {
    uint8_t size;
    uint8_t ascent;   // pixels above the baseline
    uint8_t descent;  // pixels below it
    uint16_t count;
    const uint8_t *glyphs;  // count entries, sorted by codepoint
    const uint8_t *bitmaps;
    uint32_t bitmap_len;
} lyrics_font_t;

typedef struct {
    uint8_t count;
    lyrics_font_t fonts[LYRICS_FONTS];  // largest first
} lyrics_fonts_t;

typedef struct {
    uint16_t start, end;  // byte range of the text on this row
    int width;            // in pixels
} lyrics_row_t;

typedef struct {
    int font;  // index in lyrics_fonts_t
    int rows;
    int pitch;  // from the top of a row to the top of the next
    lyrics_row_t row[LYRICS_MAX_ROWS];
    bool cut;  // the text did not fit: the last row ends in "..."
} lyrics_layout_t;

// Parses lyrics_font.bin (see head/tools/make-lyrics-font.py). Returns false if it is truncated
// or malformed.
bool lyrics_fonts_load(lyrics_fonts_t *fonts, const uint8_t *data, size_t len);

// Wraps `text` (UTF-8) at spaces in the largest font whose rows fit, then in the smallest,
// cutting what does not fit.
void lyrics_layout(const lyrics_fonts_t *fonts, const char *text, lyrics_layout_t *layout);

// A screen of lyrics, laid out once when the view changes so each frame only moves it.
typedef struct {
    bool note;  // the floating note takes the current line's place
    char cur[LYRICS_TEXT_MAX + 1];
    char next[LYRICS_TEXT_MAX + 1];
    // Both lines use the same font: the large one if each fits in 2 rows, else the small one with
    // up to 3 rows each, cutting what is left with "...".
    lyrics_layout_t cur_layout, next_layout;
    int cur_y, cur_h;    // top row and height of the current line (or the note)
    int next_y, next_h;  // the same for the next line
} lyrics_page_t;

// Lays out `cur` (or the note) and `next` (may be empty) in the band.
void lyrics_page_set(const lyrics_fonts_t *fonts, bool note, const char *cur, const char *next,
                     lyrics_page_t *page);

// True if `page` is a line and is the line `old` had waiting: the screen slides instead of
// switching.
bool lyrics_page_follows(const lyrics_page_t *old, const lyrics_page_t *page);

// The ease-out curve of the slide: 0 to 1000 for `elapsed_ms` from 0 to LYRICS_SLIDE_MS (cubic,
// then 1000).
int lyrics_ease_out(uint32_t elapsed_ms);

// How many of `distance` pixels the slide has moved up after `elapsed_ms`.
int lyrics_scroll_offset(uint32_t elapsed_ms, int distance);

// Draws the page into a 240 x 240 buffer of byte-swapped RGB565 pixels (the panel's order).
// `ms` times the floating note.
void lyrics_render_page(const lyrics_fonts_t *fonts, const lyrics_page_t *page, uint32_t ms, uint16_t *frame);

// Draws the slide from `old` to `page` (see lyrics_page_follows) `elapsed_ms` after it began:
// the sung line moves up and fades near the top of the band, the waiting line moves into its
// place and brightens, and the new next line rises below it. At LYRICS_SLIDE_MS it equals
// lyrics_render_page.
void lyrics_render_slide(const lyrics_fonts_t *fonts, const lyrics_page_t *old, const lyrics_page_t *page,
                         uint32_t elapsed_ms, uint32_t ms, uint16_t *frame);

// Draws the line into a 240 x 240 buffer of byte-swapped RGB565 pixels (the panel's order).
void lyrics_render(const lyrics_fonts_t *fonts, const char *text, uint16_t *frame);

// Draws the music note shown between lines, floating like Anduril does.
void lyrics_render_note(uint32_t ms, uint16_t *frame);
