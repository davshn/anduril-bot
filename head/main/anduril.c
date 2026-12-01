#include "anduril.h"
#include <math.h>
#include <string.h>

#define HEADER         22
#define RECT           8
#define FLOAT_PX       5
#define FLOAT_MS       3200
#define BLINK_MS       4300
#define BLINK_LEN_MS   150
#define BLINK_LEAD_MS  300  // the blink starts this long before the cycle ends
#define DOUBLE_GAP_MS  300  // in a double blink, the first one starts this much earlier
#define GEM_MS         2400
#define GEM_MAX_LIGHT  150  // out of 256: how close to white the gems get
#define PI             3.14159265f

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static bool inside(anduril_rect_t r, uint16_t w, uint16_t h)
{
    return r.w > 0 && r.h > 0 && r.x + r.w <= w && r.y + r.h <= h;
}

static anduril_rect_t read_rect(const uint8_t *p)
{
    return (anduril_rect_t){get16(p), get16(p + 2), get16(p + 4), get16(p + 6)};
}

bool anduril_load(anduril_art_t *art, const uint8_t *data, size_t len)
{
    if (len < HEADER || memcmp(data, "ANDR", 4) != 0 || get16(data + 4) != 2) {
        return false;
    }
    memset(art, 0, sizeof(*art));
    art->width = get16(data + 6);
    art->height = get16(data + 8);
    art->eyes = read_rect(data + 10);
    art->gem_count = get16(data + 18);
    art->face_count = get16(data + 20);
    if (art->width == 0 || art->height == 0 || art->width > ANDURIL_SCREEN ||
        art->height > ANDURIL_SCREEN || !inside(art->eyes, art->width, art->height) ||
        art->gem_count > ANDURIL_MAX_GEMS || art->face_count > ANDURIL_FACES - 1 ||
        len < HEADER + (size_t)(art->gem_count + 2 * art->face_count) * RECT) {
        return false;
    }

    const uint8_t *rects = data + HEADER;
    for (int i = 0; i < art->gem_count; i++, rects += RECT) {
        art->gems[i] = read_rect(rects);
        if (!inside(art->gems[i], art->width, art->height)) {
            return false;
        }
    }
    for (int i = 0; i < art->face_count; i++, rects += 2 * RECT) {
        art->faces[i] = read_rect(rects);
        art->face_blinks[i] = read_rect(rects + RECT);
        const anduril_rect_t *b = &art->face_blinks[i];
        bool no_blink = b->x == 0 && b->y == 0 && b->w == 0 && b->h == 0;
        if (!inside(art->faces[i], art->width, art->height) ||
            !(no_blink || inside(*b, art->width, art->height))) {
            return false;
        }
    }

    size_t need = (size_t)(rects - data);
    size_t base = need;
    need += (size_t)art->width * art->height * 2;
    size_t blink = need;
    need += (size_t)art->eyes.w * art->eyes.h * 2;
    size_t layers = need;
    for (int i = 0; i < art->gem_count; i++) {
        need += (size_t)art->gems[i].w * art->gems[i].h;
    }
    for (int i = 0; i < art->face_count; i++) {
        need += (size_t)art->faces[i].w * art->faces[i].h * 2;
        need += (size_t)art->face_blinks[i].w * art->face_blinks[i].h * 2;
    }
    if (len != need) {
        return false;
    }

    art->base = data + base;
    art->blink = data + blink;
    for (int i = 0; i < art->gem_count; i++) {
        art->gem_masks[i] = data + layers;
        layers += (size_t)art->gems[i].w * art->gems[i].h;
    }
    for (int i = 0; i < art->face_count; i++) {
        art->face_pixels[i] = data + layers;
        layers += (size_t)art->faces[i].w * art->faces[i].h * 2;
        art->face_blink_pixels[i] = data + layers;
        layers += (size_t)art->face_blinks[i].w * art->face_blinks[i].h * 2;
    }
    return true;
}

static const struct {
    const char *emotion;
    anduril_face_t face;
} EMOTIONS[] = {
    {"happy", ANDURIL_HAPPY},         {"laughing", ANDURIL_HAPPY},       {"funny", ANDURIL_HAPPY},
    {"winking", ANDURIL_HAPPY},       {"cool", ANDURIL_HAPPY},           {"relaxed", ANDURIL_HAPPY},
    {"confident", ANDURIL_HAPPY},     {"delicious", ANDURIL_HAPPY},      {"silly", ANDURIL_HAPPY},
    {"sad", ANDURIL_SAD},             {"crying", ANDURIL_SAD},           {"angry", ANDURIL_ANGRY},
    {"surprised", ANDURIL_SURPRISED}, {"shocked", ANDURIL_SURPRISED},    {"thinking", ANDURIL_THINKING},
    {"confused", ANDURIL_THINKING},   {"loving", ANDURIL_LOVING},        {"kissy", ANDURIL_LOVING},
    {"embarrassed", ANDURIL_LOVING},  {"sleepy", ANDURIL_SLEEPY},
};

anduril_face_t anduril_face_for_emotion(const char *emotion)
{
    for (size_t i = 0; i < sizeof(EMOTIONS) / sizeof(EMOTIONS[0]); i++) {
        if (strcmp(emotion, EMOTIONS[i].emotion) == 0) {
            return EMOTIONS[i].face;
        }
    }
    return ANDURIL_NEUTRAL;
}
int anduril_float_offset(uint32_t ms)
{
    return (int)lroundf(FLOAT_PX * sinf(2 * PI * (float)(ms % FLOAT_MS) / FLOAT_MS));
}

bool anduril_eyes_closed(uint32_t ms)
{
    uint32_t cycle = ms / BLINK_MS;
    uint32_t phase = ms % BLINK_MS;
    uint32_t blink = BLINK_MS - BLINK_LEAD_MS;
    uint32_t first = blink - DOUBLE_GAP_MS;
    bool closed = phase >= blink && phase < blink + BLINK_LEN_MS;
    // Every third blink is a double blink.
    bool double_blink = cycle % 3 == 2 && phase >= first && phase < first + BLINK_LEN_MS;
    return closed || double_blink;
}

static int gem_light(uint32_t ms)
{
    float k = (1 - cosf(2 * PI * (float)(ms % GEM_MS) / GEM_MS)) / 2;
    return (int)(k * GEM_MAX_LIGHT);
}

// Pixels are stored as RGB565 big-endian bytes; the panel wants that same
// byte order in memory, so rows are copied as-is.
// Pixels are stored as RGB565 big-endian bytes; the panel wants that same
// byte order in memory, so rows are copied as-is.
static void put_row(uint16_t *dst, const uint8_t *src, int count)
{
    memcpy(dst, src, (size_t)count * 2);
}

static void lighten(uint16_t *pixel, int light)
{
    uint8_t bytes[2];
    memcpy(bytes, pixel, 2);
    uint16_t c = (uint16_t)(bytes[0] << 8 | bytes[1]);
    int r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
    r += (31 - r) * light / 256;
    g += (63 - g) * light / 256;
    b += (31 - b) * light / 256;
    c = (uint16_t)(r << 11 | g << 5 | b);
    bytes[0] = (uint8_t)(c >> 8);
    bytes[1] = (uint8_t)c;
    memcpy(pixel, bytes, 2);
}

static bool overlaps(const anduril_rect_t *a, const anduril_rect_t *b)
{
    return a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h;
}

void anduril_render(const anduril_art_t *art, anduril_face_t face, uint32_t ms, uint16_t *frame)
{
    memset(frame, 0, ANDURIL_SCREEN * ANDURIL_SCREEN * 2);
    int x0 = (ANDURIL_SCREEN - art->width) / 2;
    int y0 = (ANDURIL_SCREEN - art->height) / 2 + anduril_float_offset(ms);
    const anduril_rect_t *e = &art->eyes;
    const uint8_t *eyes_closed = art->blink;
    const anduril_rect_t *p = NULL;
    const uint8_t *patch = NULL;
    if (face > ANDURIL_NEUTRAL && face < ANDURIL_FACES && (int)face <= art->face_count) {
        p = &art->faces[face - 1];
        patch = art->face_pixels[face - 1];
        // A face blinks with its own closed eyes. Without them it can borrow
        // the neutral ones only if it leaves the neutral eyes as they are.
        if (art->face_blinks[face - 1].w > 0) {
            e = &art->face_blinks[face - 1];
            eyes_closed = art->face_blink_pixels[face - 1];
        } else if (overlaps(p, e)) {
            e = NULL;
        }
    }
    bool closed = e != NULL && anduril_eyes_closed(ms);
    int light = gem_light(ms);

    for (int y = 0; y < art->height; y++) {
        int sy = y0 + y;
        if (sy < 0 || sy >= ANDURIL_SCREEN) {
            continue;
        }
        uint16_t *row = &frame[sy * ANDURIL_SCREEN + x0];
        put_row(row, art->base + (size_t)y * art->width * 2, art->width);
        if (p != NULL && y >= p->y && y < p->y + p->h) {
            put_row(row + p->x, patch + (size_t)(y - p->y) * p->w * 2, p->w);
        }
        if (closed && y >= e->y && y < e->y + e->h) {
            put_row(row + e->x, eyes_closed + (size_t)(y - e->y) * e->w * 2, e->w);
        }
        for (int i = 0; i < art->gem_count; i++) {
            const anduril_rect_t *g = &art->gems[i];
            if (y < g->y || y >= g->y + g->h) {
                continue;
            }
            const uint8_t *mask = art->gem_masks[i] + (size_t)(y - g->y) * g->w;
            for (int x = 0; x < g->w; x++) {
                if (mask[x]) {
                    lighten(&row[g->x + x], light);
                }
            }
        }
    }
}
