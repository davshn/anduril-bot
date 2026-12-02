#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The lyrics screen: the line being sung, word-wrapped and centered on black, or a music note
// between lines. Pure C, no ESP-IDF, so the same code runs in host-side tests.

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

typedef struct {
    uint8_t size;
    uint8_t ascent;   // pixels above the baseline
    uint8_t descent;  // pixels below it
    uint8_t max_rows;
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
    lyrics_row_t row[LYRICS_MAX_ROWS];
    bool cut;  // the text did not fit: the last row ends in "..."
} lyrics_layout_t;

// Parses lyrics_font.bin (see head/tools/make-lyrics-font.py). Returns false if it is truncated
// or malformed.
bool lyrics_fonts_load(lyrics_fonts_t *fonts, const uint8_t *data, size_t len);

// Wraps `text` (UTF-8) at spaces in the largest font whose rows fit, then in the smallest,
// cutting what does not fit.
void lyrics_layout(const lyrics_fonts_t *fonts, const char *text, lyrics_layout_t *layout);

// Draws the line into a 240 x 240 buffer of byte-swapped RGB565 pixels (the panel's order).
void lyrics_render(const lyrics_fonts_t *fonts, const char *text, uint16_t *frame);

// Draws the music note shown between lines, floating like Anduril does.
void lyrics_render_note(uint32_t ms, uint16_t *frame);
