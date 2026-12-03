#include "link_proto.h"

#include <string.h>

#define MAX_FIELDS 5

const char *const LINK_POSE_NAMES[LINK_POSES] = {"parada", "trabajando", "necesita", "terminado", "error"};

static const char *const VOICES[] = {"idle", "listening", "speaking"};

void link_reader_reset(link_reader_t *reader)
{
    reader->len = 0;
    reader->overflow = false;
}

int link_pose_index(const char *pose)
{
    for (int i = 0; i < LINK_POSES; i++) {
        if (strcmp(pose, LINK_POSE_NAMES[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static bool valid_emotion(const char *emotion)
{
    size_t len = strlen(emotion);
    if (len == 0 || len >= LINK_MAX_EMOTION) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        char c = emotion[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

static bool known_voice(const char *voice)
{
    for (size_t i = 0; i < sizeof(VOICES) / sizeof(VOICES[0]); i++) {
        if (strcmp(voice, VOICES[i]) == 0) {
            return true;
        }
    }
    return false;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int parse_byte_dec(const char *text, int max)
{
    size_t len = strlen(text);
    if (len == 0 || len > 3) {
        return -1;
    }
    int value = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return -1;
        }
        value = value * 10 + (text[i] - '0');
    }
    return value <= max ? value : -1;
}

static bool parse_rgb(const char *text, light_cmd_t *cmd)
{
    if (strlen(text) != 6) {
        return false;
    }
    uint8_t channels[3];
    for (int i = 0; i < 3; i++) {
        int high = hex_digit(text[2 * i]);
        int low = hex_digit(text[2 * i + 1]);
        if (high < 0 || low < 0) {
            return false;
        }
        channels[i] = (uint8_t)(high << 4 | low);
    }
    cmd->red = channels[0];
    cmd->green = channels[1];
    cmd->blue = channels[2];
    return true;
}

static bool parse_light(char **fields, int count, light_cmd_t *out)
{
    light_cmd_t cmd = {0};
    const char *name = fields[2];
    if (strcmp(name, "off") == 0 && count == 3) {
        cmd.kind = LIGHT_OFF;
    } else if (strcmp(name, "on") == 0 && count == 3) {
        cmd.kind = LIGHT_ON;
    } else if (strcmp(name, "bri") == 0 && count == 4) {
        int percent = parse_byte_dec(fields[3], 100);
        if (percent < 0) {
            return false;
        }
        cmd.kind = LIGHT_BRIGHTNESS;
        cmd.percent = (uint8_t)percent;
    } else if (strcmp(name, "rgb") == 0 && count == 4) {
        if (!parse_rgb(fields[3], &cmd)) {
            return false;
        }
        cmd.kind = LIGHT_RGB;
    } else if (strcmp(name, "white") == 0 && count == 5) {
        int warm = parse_byte_dec(fields[3], 255);
        int cool = parse_byte_dec(fields[4], 255);
        if (warm < 0 || cool < 0) {
            return false;
        }
        cmd.kind = LIGHT_WHITE;
        cmd.warm = (uint8_t)warm;
        cmd.cool = (uint8_t)cool;
    } else {
        return false;
    }
    *out = cmd;
    return true;
}

static bool lyric_seq_char(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z');
}

typedef struct {
    char seq;
    int part;   // 0-based
    int count;
    const char *text;
    size_t len;
} lyric_part_t;

// "<seq>,<k><n>,<text>": part k of the n parts of lyric view seq.
static bool parse_lyric_part(const char *rest, lyric_part_t *out)
{
    if (!lyric_seq_char(rest[0]) || rest[1] != ',' || rest[2] < '1' || rest[3] < rest[2] ||
        rest[3] > '0' + LINK_LYRIC_PARTS || rest[4] != ',') {
        return false;
    }
    const char *text = rest + 5;
    size_t len = strlen(text);
    if (len > LINK_LYRIC_PART) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        if ((uint8_t)text[i] < 0x20 || text[i] == 0x7F) {
            return false;
        }
    }
    out->seq = rest[0];
    out->part = rest[2] - '1';
    out->count = rest[3] - '0';
    out->text = text;
    out->len = len;
    return true;
}

// Adds a part; once every part of the line arrived, joins them into `text` and forgets them,
// since the belly reuses seq values.
static bool add_lyric_part(lyric_assembly_t *assembly, const lyric_part_t *part, char *text)
{
    if (assembly->seq != part->seq || assembly->count != part->count) {
        assembly->seq = part->seq;
        assembly->count = (uint8_t)part->count;
        assembly->have = 0;
    }
    memcpy(assembly->parts[part->part], part->text, part->len + 1);
    assembly->have |= (uint8_t)(1u << part->part);
    if (assembly->have != (1u << part->count) - 1) {
        return false;
    }
    text[0] = '\0';
    for (int i = 0; i < part->count; i++) {
        strcat(text, assembly->parts[i]);
    }
    assembly->have = 0;
    return true;
}

// "off", or "<seq>,<k><n>,<text>": a part of lyric view seq. The view changes once every part
// of it arrived; the belly repeats it, so a lost part comes again.
static bool apply_lyrics(const char *rest, link_reader_t *reader, head_state_t *state)
{
    if (strcmp(rest, "off") == 0) {
        reader->lyric.seq = '\0';
        reader->lyric_view = '\0';
        reader->next.have = 0;
        state->lyrics = LYRICS_OFF;
        state->lyrics_text[0] = '\0';
        state->lyrics_next[0] = '\0';
        return true;
    }
    lyric_part_t part;
    if (!parse_lyric_part(rest, &part)) {
        return false;
    }
    if (add_lyric_part(&reader->lyric, &part, state->lyrics_text)) {
        state->lyrics = state->lyrics_text[0] == '\0' ? LYRICS_NOTE : LYRICS_LINE;
        if (reader->lyric_view != part.seq) {
            // A new view has no next line until its own U lines arrive. The belly's repeat of
            // the same view keeps it.
            reader->lyric_view = part.seq;
            reader->next.have = 0;
            state->lyrics_next[0] = '\0';
            state->lyrics_views++;
        }
    }
    return true;
}

// "<seq>,<k><n>,<text>": a part of the line after the one of lyric view seq. It shows once all
// its parts arrived for the view on screen; a line for another view is dropped.
static bool apply_next(const char *rest, link_reader_t *reader, head_state_t *state)
{
    lyric_part_t part;
    if (!parse_lyric_part(rest, &part)) {
        return false;
    }
    char text[LINK_LYRIC_TEXT + 1];
    if (add_lyric_part(&reader->next, &part, text) && part.seq == reader->lyric_view) {
        memcpy(state->lyrics_next, text, sizeof(text));
    }
    return true;
}

static int split(char *body, char **fields)
{
    int count = 0;
    char *p = body;
    while (true) {
        if (count == MAX_FIELDS) {
            return -1;
        }
        fields[count++] = p;
        char *comma = strchr(p, ',');
        if (comma == NULL) {
            return count;
        }
        *comma = '\0';
        p = comma + 1;
    }
}

static bool apply(char *body, link_reader_t *reader, head_state_t *state)
{
    if (strncmp(body, "N1,Y,", 5) == 0) {
        return apply_lyrics(body + 5, reader, state);
    }
    if (strncmp(body, "N1,U,", 5) == 0) {
        return apply_next(body + 5, reader, state);
    }
    char *fields[MAX_FIELDS];
    int count = split(body, fields);
    if (count < 2 || strcmp(fields[0], "N1") != 0) {
        return false;
    }
    if (strcmp(fields[1], "P") == 0 && count == 4) {
        const char *stage = fields[3];
        if (link_pose_index(fields[2]) < 0 || strlen(stage) != 1 || stage[0] < '1' || stage[0] > '5') {
            return false;
        }
        strcpy(state->pose, fields[2]);
        state->stage = stage[0] - '0';
        return true;
    }
    if (strcmp(fields[1], "V") == 0 && count == 3) {
        if (!known_voice(fields[2])) {
            return false;
        }
        strcpy(state->voice, fields[2]);
        return true;
    }
    if (strcmp(fields[1], "E") == 0 && count == 3) {
        if (!valid_emotion(fields[2])) {
            return false;
        }
        strcpy(state->emotion, fields[2]);
        return true;
    }
    if (strcmp(fields[1], "L") == 0 && count >= 3) {
        return parse_light(fields, count, &state->light);
    }
    if (strcmp(fields[1], "S") == 0 && count == 3) {
        if (strcmp(fields[2], "on") == 0 || strcmp(fields[2], "off") == 0) {
            state->screen_off = strcmp(fields[2], "off") == 0;
            return true;
        }
        return false;
    }
    return false;
}

int link_backlight_percent(bool screen_off, bool belly_silent)
{
    if (belly_silent) {
        return LINK_DIM_PERCENT;
    }
    return screen_off ? 0 : 100;
}

static bool parse_line(char *line, size_t len, link_reader_t *reader, head_state_t *state)
{
    if (len < 4 || line[0] != '$' || line[len - 3] != '*') {
        return false;
    }
    int high = hex_digit(line[len - 2]);
    int low = hex_digit(line[len - 1]);
    if (high < 0 || low < 0) {
        return false;
    }
    uint8_t sum = 0;
    for (size_t i = 1; i < len - 3; i++) {
        sum ^= (uint8_t)line[i];
    }
    if (sum != (uint8_t)(high << 4 | low)) {
        return false;
    }
    line[len - 3] = '\0';
    return apply(line + 1, reader, state);
}

bool link_reader_feed(link_reader_t *reader, uint8_t byte, head_state_t *state)
{
    if (byte == '$') {
        link_reader_reset(reader);
    }
    if (byte == '\r') {
        return false;
    }
    if (byte != '\n') {
        if (reader->len < LINK_MAX_LINE) {
            reader->line[reader->len++] = (char)byte;
        } else {
            reader->overflow = true;
        }
        return false;
    }
    bool complete = !reader->overflow;
    size_t len = reader->len;
    reader->line[len] = '\0';
    link_reader_reset(reader);
    return complete && strlen(reader->line) == len && parse_line(reader->line, len, reader, state);
}
