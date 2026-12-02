#include "fastcon.h"

#include <string.h>

static const uint8_t DEFAULT_KEY[4] = {0x5e, 0x36, 0x7b, 0xc4};
static const uint8_t ADDRESS[3] = {0xc1, 0xc2, 0xc3};
static const uint8_t PREAMBLE[6] = {0x71, 0x0f, 0x55, 0xc3, 0xc2, 0xc1};

static uint8_t rev8(uint8_t value)
{
    uint8_t out = 0;
    for (int i = 0; i < 8; i++) {
        if (value & (1u << i)) {
            out |= (uint8_t)(1u << (7 - i));
        }
    }
    return out;
}

static void whitening(uint8_t *out, size_t n, int seed)
{
    int f0 = 1, f4 = (seed >> 5) & 1, f8 = (seed >> 4) & 1, fc = (seed >> 3) & 1, f10 = (seed >> 2) & 1,
        f14 = (seed >> 1) & 1, f18 = seed & 1;
    for (size_t i = 0; i < n; i++) {
        int c = fc, v14 = f14, v18 = f18, v10 = f10;
        int v8 = v14 ^ f8, v4 = v10 ^ f4, vv = v18 ^ c, v0 = vv ^ f0;
        out[i] = (uint8_t)(((v8 ^ v18) << 7) | (v0 << 6) | (v4 << 5) | (v8 << 4) | (vv << 3) | (v10 << 2) |
                           (v14 << 1) | v18);
        f8 = v4;
        fc = v8;
        f10 = v8 ^ c;
        f14 = v0 ^ v10;
        f18 = v4 ^ v14;
        f0 = v8 ^ v18;
        f4 = v0;
    }
}

static void crc_step(uint32_t *crc)
{
    for (int j = 0; j < 4; j++) {
        uint32_t t = (*crc << 1) & 0xffff;
        if (*crc & 0x8000) {
            t ^= 0x1021;
        }
        *crc = (t << 1) & 0xffff;
        if (t & 0x8000) {
            *crc ^= 0x1021;
        }
    }
}

static uint16_t crc16(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xffff;
    for (int i = 2; i >= 0; i--) {
        crc ^= (uint32_t)ADDRESS[i] << 8;
        crc_step(&crc);
    }
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)rev8(data[i]) << 8;
        crc_step(&crc);
    }
    uint32_t reversed = 0;
    for (int i = 0; i < 16; i++) {
        if (crc & (1u << i)) {
            reversed |= 1u << (15 - i);
        }
    }
    return (uint16_t)(~reversed & 0xffff);
}

static uint8_t level_for_percent(uint8_t percent)
{
    int level = (percent * FASTCON_LEVEL_MAX + 50) / 100;
    return (uint8_t)(level < 1 ? 1 : level);
}

size_t fastcon_light_data(const light_cmd_t *cmd, uint8_t *level, uint8_t out[6])
{
    memset(out, 0, 6);
    switch (cmd->kind) {
    case LIGHT_OFF:
        return 1;
    case LIGHT_BRIGHTNESS:
        if (cmd->percent == 0) {
            return 1;
        }
        /* The BRMesh app sends brightness as the bare level; with the on bit set the
         * bulbs take it as a plain "on" and keep their brightness. */
        *level = level_for_percent(cmd->percent);
        out[0] = *level;
        return 1;
    case LIGHT_ON:
        out[0] = 0x80 | *level;
        return 1;
    case LIGHT_RGB:
        out[0] = 0x80 | *level;
        out[1] = cmd->blue;
        out[2] = cmd->red;
        out[3] = cmd->green;
        return 6;
    case LIGHT_WHITE:
        out[0] = 0x80 | *level;
        out[4] = cmd->warm;
        out[5] = cmd->cool;
        return 6;
    default:
        return 0;
    }
}

size_t fastcon_group_inner(uint8_t group, const uint8_t *light, size_t light_len, uint8_t out[FASTCON_INNER_LEN])
{
    memset(out, 0, FASTCON_INNER_LEN);
    if (light_len > FASTCON_INNER_LEN - 4) {
        light_len = FASTCON_INNER_LEN - 4;
    }
    out[0] = (uint8_t)(((light_len + 3) << 4) | 3);
    out[1] = 0x2a;
    out[2] = 0xa8;
    out[3] = group;
    memcpy(&out[4], light, light_len);
    return 4 + light_len;
}

void fastcon_frame(const uint8_t key[FASTCON_KEY_LEN], uint8_t seq, const uint8_t *inner, size_t inner_len,
                   uint8_t out[FASTCON_FRAME_LEN])
{
    uint8_t data[FASTCON_INNER_LEN] = {0};
    memcpy(data, inner, inner_len > FASTCON_INNER_LEN ? FASTCON_INNER_LEN : inner_len);
    uint8_t header[4] = {0xd0, seq, key[3], 0};
    unsigned sum = header[0] + header[1] + header[2];
    for (int i = 0; i < FASTCON_INNER_LEN; i++) {
        sum += data[i];
    }
    header[3] = (uint8_t)sum;
    uint8_t raw[FASTCON_FRAME_LEN];
    for (int i = 0; i < 6; i++) {
        raw[i] = rev8(PREAMBLE[i]);
    }
    for (int i = 0; i < 4; i++) {
        raw[6 + i] = header[i] ^ DEFAULT_KEY[i];
    }
    for (int i = 0; i < FASTCON_INNER_LEN; i++) {
        raw[10 + i] = data[i] ^ key[i & 3];
    }
    uint16_t crc = crc16(raw + 6, 16);
    raw[22] = (uint8_t)(crc & 0xff);
    raw[23] = (uint8_t)(crc >> 8);
    uint8_t stream[15 + FASTCON_FRAME_LEN];
    whitening(stream, sizeof(stream), 0x25);
    for (int i = 0; i < FASTCON_FRAME_LEN; i++) {
        out[i] = raw[i] ^ stream[15 + i];
    }
}

size_t fastcon_adv_data(const uint8_t frame[FASTCON_FRAME_LEN], uint8_t out[FASTCON_ADV_LEN])
{
    size_t n = 0;
    out[n++] = 2;
    out[n++] = 0x01;
    out[n++] = 0x06;
    out[n++] = FASTCON_FRAME_LEN + 3;
    out[n++] = 0xff;
    out[n++] = 0xf0;
    out[n++] = 0xff;
    memcpy(&out[n], frame, FASTCON_FRAME_LEN);
    return n + FASTCON_FRAME_LEN;
}
