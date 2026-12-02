#include "lyrics_view.h"

#include <math.h>
#include <string.h>
#include "anduril.h"

#define SCREEN      ANDURIL_SCREEN
#define GLYPH_BYTES 12
#define ELLIPSIS    "..."
#define PI          3.14159265f
// The sung line fades out over the first rows of the band as it leaves.
#define LYRICS_FADE_PX 30

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t panel_color(uint32_t rgb)
{
    uint16_t c = (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
    return (uint16_t)((c >> 8) | (c << 8));
}

static uint32_t scale_rgb(uint32_t rgb, int level, int levels)
{
    uint32_t r = ((rgb >> 16) & 0xFF) * (uint32_t)level / (uint32_t)levels;
    uint32_t g = ((rgb >> 8) & 0xFF) * (uint32_t)level / (uint32_t)levels;
    uint32_t b = (rgb & 0xFF) * (uint32_t)level / (uint32_t)levels;
    return r << 16 | g << 8 | b;
}

bool lyrics_fonts_load(lyrics_fonts_t *fonts, const uint8_t *data, size_t len)
{
    memset(fonts, 0, sizeof(*fonts));
    if (len < 5 || memcmp(data, "LYF1", 4) != 0 || data[4] == 0 || data[4] > LYRICS_FONTS) {
        return false;
    }
    size_t at = 5;
    for (int f = 0; f < data[4]; f++) {
        lyrics_font_t *font = &fonts->fonts[f];
        if (len - at < 5) {
            return false;
        }
        font->size = data[at];
        font->ascent = data[at + 1];
        font->descent = data[at + 2];
        font->count = rd16(data + at + 3);
        at += 5;
        if (font->count == 0 || font->ascent == 0 || (len - at) / GLYPH_BYTES < font->count) {
            return false;
        }
        font->glyphs = data + at;
        at += (size_t)font->count * GLYPH_BYTES;
        if (len - at < 4) {
            return false;
        }
        font->bitmap_len = rd32(data + at);
        at += 4;
        if (len - at < font->bitmap_len) {
            return false;
        }
        font->bitmaps = data + at;
        at += font->bitmap_len;
        for (uint16_t i = 0; i < font->count; i++) {
            const uint8_t *g = font->glyphs + (size_t)i * GLYPH_BYTES;
            int w = g[4], h = g[5], ox = (int8_t)g[6], oy = (int8_t)g[7];
            uint32_t offset = rd32(g + 8);
            uint32_t bytes = ((uint32_t)w * (uint32_t)h + 1) / 2;
            if ((i > 0 && rd16(g) <= rd16(g - GLYPH_BYTES)) || offset > font->bitmap_len ||
                bytes > font->bitmap_len - offset || oy + h > font->ascent || -oy > font->descent || ox < -8 ||
                ox + w > SCREEN) {
                return false;
            }
        }
    }
    fonts->count = data[4];
    return at == len;
}

static const uint8_t *find_glyph(const lyrics_font_t *font, uint32_t cp)
{
    if (cp == 0xA0) {
        cp = ' ';
    }
    int low = 0, high = font->count - 1;
    while (low <= high) {
        int mid = (low + high) / 2;
        const uint8_t *g = font->glyphs + (size_t)mid * GLYPH_BYTES;
        uint16_t code = rd16(g);
        if (code == cp) {
            return g;
        }
        if (code < cp) {
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }
    return NULL;
}

// The codepoint at text[*i], moving *i past it; 0 for a malformed sequence, which moves one byte.
static uint32_t next_cp(const char *text, size_t len, size_t *i)
{
    const uint8_t *s = (const uint8_t *)text + *i;
    size_t left = len - *i;
    uint32_t c = s[0];
    size_t extra = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 9;
    if (extra == 9 || extra >= left) {
        *i += 1;
        return extra == 0 ? c : 0;
    }
    uint32_t cp = extra == 0 ? c : c & (0x3Fu >> extra);
    for (size_t k = 1; k <= extra; k++) {
        if ((s[k] & 0xC0) != 0x80) {
            *i += 1;
            return 0;
        }
        cp = cp << 6 | (s[k] & 0x3F);
    }
    *i += extra + 1;
    return cp;
}

static int advance16(const lyrics_font_t *font, uint32_t cp)
{
    const uint8_t *g = cp == 0 ? NULL : find_glyph(font, cp);
    return g == NULL ? 0 : rd16(g + 2);
}

static int measure16(const lyrics_font_t *font, const char *text, size_t start, size_t end)
{
    int width = 0;
    for (size_t i = start; i < end;) {
        width += advance16(font, next_cp(text, end, &i));
    }
    return width;
}

static size_t skip_spaces(const char *text, size_t i, size_t len)
{
    while (i < len && text[i] == ' ') {
        i++;
    }
    return i;
}

static size_t trim_spaces(const char *text, size_t start, size_t end)
{
    while (end > start && text[end - 1] == ' ') {
        end--;
    }
    return end;
}

// The start of the UTF-8 character that ends just before `end`.
static size_t previous_char(const char *text, size_t start, size_t end)
{
    size_t i = end - 1;
    while (i > start && ((uint8_t)text[i] & 0xC0) == 0x80) {
        i--;
    }
    return i;
}

static void set_row(const lyrics_font_t *font, const char *text, size_t start, size_t end, lyrics_row_t *row)
{
    row->start = (uint16_t)start;
    row->end = (uint16_t)end;
    row->width = (measure16(font, text, start, end) + 8) / 16;
}

// Wraps `text` in font `f` into at most `rows_limit` rows (0: as many as the band holds), with
// `row_gap` pixels between the rows.
static void wrap(const lyrics_fonts_t *fonts, int f, const char *text, int rows_limit, int row_gap,
                 lyrics_layout_t *layout)
{
    const lyrics_font_t *font = &fonts->fonts[f];
    const int max16 = (SCREEN - 2 * LYRICS_MARGIN) * 16;
    const int pitch = font->ascent + font->descent + row_gap;
    int max_rows = (LYRICS_BOTTOM - LYRICS_TOP + row_gap) / pitch;
    if (max_rows > LYRICS_MAX_ROWS) {
        max_rows = LYRICS_MAX_ROWS;
    }
    if (rows_limit > 0 && rows_limit < max_rows) {
        max_rows = rows_limit;
    }
    size_t len = strlen(text);
    memset(layout, 0, sizeof(*layout));
    layout->font = f;
    layout->pitch = pitch;
    size_t pos = skip_spaces(text, 0, len);
    while (pos < len && layout->rows < max_rows) {
        size_t i = pos, space = 0;
        int width = 0;
        while (i < len) {
            size_t next = i;
            uint32_t cp = next_cp(text, len, &next);
            if (cp == ' ') {
                space = i;
            } else if (width + advance16(font, cp) > max16) {
                break;
            }
            width += advance16(font, cp);
            i = next;
        }
        size_t end;
        if (i >= len) {
            end = len;
        } else if (space > pos) {
            end = space;
        } else if (i > pos) {
            end = i;
        } else {
            end = pos;
            next_cp(text, len, &end);
        }
        set_row(font, text, pos, trim_spaces(text, pos, end), &layout->row[layout->rows++]);
        pos = skip_spaces(text, end, len);
    }
    if (pos < len && layout->rows > 0) {
        layout->cut = true;
        lyrics_row_t *last = &layout->row[layout->rows - 1];
        int ellipsis = measure16(font, ELLIPSIS, 0, strlen(ELLIPSIS));
        size_t end = last->end;
        while (end > last->start && measure16(font, text, last->start, end) + ellipsis > max16) {
            end = previous_char(text, last->start, end);
        }
        set_row(font, text, last->start, trim_spaces(text, last->start, end), last);
        last->width += (ellipsis + 8) / 16;
    }
}

void lyrics_layout(const lyrics_fonts_t *fonts, const char *text, lyrics_layout_t *layout)
{
    memset(layout, 0, sizeof(*layout));
    for (int f = 0; f < fonts->count; f++) {
        wrap(fonts, f, text, 0, LYRICS_ROW_GAP, layout);
        if (!layout->cut) {
            return;
        }
    }
}

static void draw_glyph(const lyrics_font_t *font, const uint8_t *g, int x, int baseline, const uint16_t *palette,
                       uint16_t *frame)
{
    int w = g[4], h = g[5], ox = (int8_t)g[6], oy = (int8_t)g[7];
    const uint8_t *bits = font->bitmaps + rd32(g + 8);
    int top = baseline - oy - h;
    for (int yy = 0; yy < h; yy++) {
        int py = top + yy;
        if (py < LYRICS_TOP || py >= LYRICS_BOTTOM) {
            continue;
        }
        for (int xx = 0; xx < w; xx++) {
            int px = x + ox + xx;
            int index = yy * w + xx;
            uint8_t level = index & 1 ? bits[index / 2] & 0x0F : bits[index / 2] >> 4;
            if (level != 0 && px >= 0 && px < SCREEN) {
                frame[py * SCREEN + px] = palette[level];
            }
        }
    }
}

static int draw_run(const lyrics_font_t *font, const char *text, size_t start, size_t end, int x16, int baseline,
                    const uint16_t *palette, uint16_t *frame)
{
    for (size_t i = start; i < end;) {
        uint32_t cp = next_cp(text, end, &i);
        const uint8_t *g = cp == 0 ? NULL : find_glyph(font, cp);
        if (g != NULL) {
            draw_glyph(font, g, (x16 + 8) / 16, baseline, palette, frame);
            x16 += rd16(g + 2);
        }
    }
    return x16;
}

// The text color at `alpha` of 256, indexed by a glyph pixel's 4-bit coverage.
static void build_palette(uint16_t *palette, int alpha)
{
    for (int level = 0; level < 16; level++) {
        palette[level] = panel_color(scale_rgb(LYRICS_TEXT_RGB, (uint32_t)level * (uint32_t)alpha, 15 * 256));
    }
}

// Draws the rows of `layout` from row-top `y`. With `leaving`, each row fades towards the top
// of the band.
static void draw_block(const lyrics_fonts_t *fonts, const lyrics_layout_t *layout, const char *text, int y,
                       int alpha, bool leaving, uint16_t *frame)
{
    if (layout->rows == 0) {
        return;
    }
    const lyrics_font_t *font = &fonts->fonts[layout->font];
    int pitch = layout->pitch;
    uint16_t palette[16];
    int built = -1;
    for (int r = 0; r < layout->rows; r++, y += pitch) {
        if (y + pitch <= LYRICS_TOP || y >= LYRICS_BOTTOM) {
            continue;
        }
        int a = alpha;
        if (leaving) {
            int ramp = (y + (font->ascent + font->descent) / 2 - LYRICS_TOP) * 256 / LYRICS_FADE_PX;
            a = a * (ramp < 0 ? 0 : ramp > 256 ? 256 : ramp) / 256;
        }
        if (a <= 0) {
            continue;
        }
        if (a != built) {
            build_palette(palette, a);
            built = a;
        }
        const lyrics_row_t *row = &layout->row[r];
        int x16 = (SCREEN - row->width) / 2 * 16;
        int baseline = y + font->ascent;
        x16 = draw_run(font, text, row->start, row->end, x16, baseline, palette, frame);
        if (layout->cut && r == layout->rows - 1) {
            draw_run(font, ELLIPSIS, 0, strlen(ELLIPSIS), x16, baseline, palette, frame);
        }
    }
}

void lyrics_render(const lyrics_fonts_t *fonts, const char *text, uint16_t *frame)
{
    memset(frame, 0, SCREEN * SCREEN * 2);
    lyrics_layout_t layout;
    lyrics_layout(fonts, text, &layout);
    if (fonts->count == 0 || layout.rows == 0) {
        return;
    }
    int total = layout.rows * layout.pitch - LYRICS_ROW_GAP;
    draw_block(fonts, &layout, text, LYRICS_TOP + (LYRICS_BOTTOM - LYRICS_TOP - total) / 2, 256, false, frame);
}

static void fill_capsule(uint16_t *frame, float x0, float y0, float x1, float y1, float r, uint16_t c)
{
    float dx = x1 - x0, dy = y1 - y0;
    float length2 = dx * dx + dy * dy;
    int left = (int)floorf(fminf(x0, x1) - r), right = (int)ceilf(fmaxf(x0, x1) + r);
    int top = (int)floorf(fminf(y0, y1) - r), bottom = (int)ceilf(fmaxf(y0, y1) + r);
    for (int y = top; y <= bottom; y++) {
        for (int x = left; x <= right; x++) {
            if (x < 0 || x >= SCREEN || y < LYRICS_TOP || y >= LYRICS_BOTTOM) {
                continue;
            }
            float t = length2 > 0 ? ((x - x0) * dx + (y - y0) * dy) / length2 : 0;
            t = fminf(1, fmaxf(0, t));
            float ex = x - (x0 + t * dx), ey = y - (y0 + t * dy);
            if (ex * ex + ey * ey <= r * r) {
                frame[y * SCREEN + x] = c;
            }
        }
    }
}

static void fill_ellipse(uint16_t *frame, float cx, float cy, float rx, float ry, float angle, uint16_t c)
{
    float cs = cosf(angle), sn = sinf(angle);
    int reach = (int)ceilf(fmaxf(rx, ry));
    for (int y = (int)cy - reach; y <= (int)cy + reach; y++) {
        for (int x = (int)cx - reach; x <= (int)cx + reach; x++) {
            if (x < 0 || x >= SCREEN || y < LYRICS_TOP || y >= LYRICS_BOTTOM) {
                continue;
            }
            float u = ((x - cx) * cs + (y - cy) * sn) / rx;
            float v = (-(x - cx) * sn + (y - cy) * cs) / ry;
            if (u * u + v * v <= 1) {
                frame[y * SCREEN + x] = c;
            }
        }
    }
}

// The note centered on row `center`, floating with Anduril's timing, at `alpha` of 256.
static void draw_note(uint32_t ms, float center, int alpha, uint16_t *frame)
{
    if (alpha <= 0) {
        return;
    }
    uint16_t c = panel_color(scale_rgb(LYRICS_NOTE_RGB, (uint32_t)alpha, 256));
    float cx = SCREEN / 2.0f;
    float cy = center + (float)anduril_float_offset(ms);
    fill_ellipse(frame, cx - 9, cy + 30, 15, 11, -25 * PI / 180, c);
    fill_capsule(frame, cx + 4, cy + 28, cx + 4, cy - 36, 2.5f, c);
    fill_capsule(frame, cx + 4, cy - 36, cx + 22, cy - 20, 3, c);
    fill_capsule(frame, cx + 22, cy - 20, cx + 19, cy, 3, c);
}

void lyrics_render_note(uint32_t ms, uint16_t *frame)
{
    memset(frame, 0, SCREEN * SCREEN * 2);
    draw_note(ms, (LYRICS_TOP + LYRICS_BOTTOM) / 2.0f, 256, frame);
}

static void copy_text(char *to, const char *from)
{
    size_t len = strlen(from);
    if (len > LYRICS_TEXT_MAX) {
        len = LYRICS_TEXT_MAX;
        while (len > 0 && ((uint8_t)from[len] & 0xC0) == 0x80) {
            len--;
        }
    }
    memcpy(to, from, len);
    to[len] = '\0';
}

// Rows of font `f` that fit in `height` pixels. The band split in two gives the large font 2
// rows and the small one 3.
static int rows_for(const lyrics_fonts_t *fonts, int f, int height)
{
    const lyrics_font_t *font = &fonts->fonts[f];
    return height / (font->ascent + font->descent);
}

static int block_height(const lyrics_fonts_t *fonts, const lyrics_layout_t *layout)
{
    const lyrics_font_t *font = &fonts->fonts[layout->font];
    return layout->rows == 0 ? 0 : (layout->rows - 1) * layout->pitch + font->ascent + font->descent;
}

void lyrics_page_set(const lyrics_fonts_t *fonts, bool note, const char *cur, const char *next, lyrics_page_t *page)
{
    memset(page, 0, sizeof(*page));
    page->note = note;
    copy_text(page->cur, note ? "" : cur);
    copy_text(page->next, next);
    if (fonts->count == 0) {
        return;
    }
    const int band = LYRICS_BOTTOM - LYRICS_TOP;
    for (int f = 0; f < fonts->count; f++) {
        int cur_rows = rows_for(fonts, f, (band - LYRICS_BLOCK_GAP) / 2);
        int next_rows = note ? rows_for(fonts, f, band - LYRICS_NOTE_H - LYRICS_BLOCK_GAP) : cur_rows;
        wrap(fonts, f, page->cur, cur_rows, 0, &page->cur_layout);
        wrap(fonts, f, page->next, next_rows, 0, &page->next_layout);
        if (!page->cur_layout.cut && !page->next_layout.cut) {
            break;
        }
    }
    page->cur_h = note ? LYRICS_NOTE_H : block_height(fonts, &page->cur_layout);
    page->next_h = block_height(fonts, &page->next_layout);
    int gap = page->cur_h > 0 && page->next_h > 0 ? LYRICS_BLOCK_GAP : 0;
    int top = LYRICS_TOP + (band - (page->cur_h + gap + page->next_h)) / 2;
    page->cur_y = top > LYRICS_TOP ? top : LYRICS_TOP;
    page->next_y = page->cur_y + page->cur_h + gap;
}

bool lyrics_page_follows(const lyrics_page_t *old, const lyrics_page_t *page)
{
    return !page->note && old->next[0] != '\0' && strcmp(old->next, page->cur) == 0;
}

int lyrics_ease_out(uint32_t elapsed_ms)
{
    if (elapsed_ms >= LYRICS_SLIDE_MS) {
        return 1000;
    }
    int left = 1000 - (int)(elapsed_ms * 1000 / LYRICS_SLIDE_MS);
    return 1000 - left * left * left / 1000000;
}

int lyrics_scroll_offset(uint32_t elapsed_ms, int distance)
{
    return distance <= 0 ? 0 : (distance * lyrics_ease_out(elapsed_ms) + 500) / 1000;
}

#define DIM_ALPHA (256 * LYRICS_DIM_PERCENT / 100)

static void draw_current(const lyrics_fonts_t *fonts, const lyrics_page_t *page, int y, int alpha, bool leaving,
                         uint32_t ms, uint16_t *frame)
{
    if (page->note) {
        draw_note(ms, y + LYRICS_NOTE_H / 2.0f, alpha, frame);
    } else {
        draw_block(fonts, &page->cur_layout, page->cur, y, alpha, leaving, frame);
    }
}

void lyrics_render_page(const lyrics_fonts_t *fonts, const lyrics_page_t *page, uint32_t ms, uint16_t *frame)
{
    memset(frame, 0, SCREEN * SCREEN * 2);
    if (fonts->count == 0) {
        return;
    }
    draw_current(fonts, page, page->cur_y, 256, false, ms, frame);
    draw_block(fonts, &page->next_layout, page->next, page->next_y, DIM_ALPHA, false, frame);
}

void lyrics_render_slide(const lyrics_fonts_t *fonts, const lyrics_page_t *old, const lyrics_page_t *page,
                         uint32_t elapsed_ms, uint32_t ms, uint16_t *frame)
{
    // The waiting line travels from where it waited to where the current line goes.
    int distance = old->next_y - page->cur_y;
    if (distance < 1 || elapsed_ms >= LYRICS_SLIDE_MS) {
        lyrics_render_page(fonts, page, ms, frame);
        return;
    }
    memset(frame, 0, SCREEN * SCREEN * 2);
    if (fonts->count == 0) {
        return;
    }
    int ease = lyrics_ease_out(elapsed_ms);
    int moved = lyrics_scroll_offset(elapsed_ms, distance);
    int below = distance - moved;
    draw_current(fonts, old, old->cur_y - moved, 256 * (1000 - ease) / 1000, true, ms, frame);
    draw_block(fonts, &page->cur_layout, page->cur, page->cur_y + below, DIM_ALPHA + (256 - DIM_ALPHA) * ease / 1000,
               false, frame);
    draw_block(fonts, &page->next_layout, page->next, page->next_y + below, DIM_ALPHA, false, frame);
}
