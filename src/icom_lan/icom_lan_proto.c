#include "icom_lan/icom_lan_proto.h"

#include <string.h>

/*
 * Icom LAN credential substitution table for ASCII 32 (' ') through 126 ('~').
 * Verified against wfview / kappanhang / icom-lan implementations.
 */
static const uint8_t ICOM_PASSCODE_TABLE[95] = {
    0x47, 0x5d, 0x4c, 0x42, 0x66, 0x20, 0x23, 0x46, 0x4e, 0x57, 0x45, 0x3d, 0x67, 0x76, 0x60, 0x41,
    0x62, 0x39, 0x59, 0x2d, 0x68, 0x7e, 0x7c, 0x65, 0x7d, 0x49, 0x29, 0x72, 0x73, 0x78, 0x21, 0x6e,
    0x5a, 0x5e, 0x4a, 0x3e, 0x71, 0x2c, 0x2a, 0x54, 0x3c, 0x3a, 0x63, 0x4f, 0x43, 0x75, 0x27, 0x79,
    0x5b, 0x35, 0x70, 0x48, 0x6b, 0x56, 0x6f, 0x34, 0x32, 0x6c, 0x30, 0x61, 0x6d, 0x7b, 0x2f, 0x4b,
    0x64, 0x38, 0x2b, 0x2e, 0x50, 0x40, 0x3f, 0x55, 0x33, 0x37, 0x25, 0x77, 0x24, 0x26, 0x74, 0x6a,
    0x28, 0x53, 0x4d, 0x69, 0x22, 0x5c, 0x44, 0x31, 0x36, 0x58, 0x3b, 0x7a, 0x51, 0x5f, 0x52
};

uint16_t icom_rd_u16_le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

uint32_t icom_rd_u32_le(const uint8_t *p) {
    return (uint32_t)p[0] |
           ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

uint16_t icom_rd_u16_be(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

uint32_t icom_rd_u32_be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

void icom_wr_u16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

void icom_wr_u32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

void icom_wr_u16_be(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

void icom_wr_u32_be(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

bool icom_hdr_decode(const uint8_t *buf, size_t len, icom_hdr_t *out) {
    if (!buf || !out || len < ICOM_HDR_SIZE) {
        return false;
    }
    out->len    = icom_rd_u32_le(&buf[0]);
    out->type   = icom_rd_u16_le(&buf[4]);
    out->seq    = icom_rd_u16_le(&buf[6]);
    out->sentid = icom_rd_u32_le(&buf[8]);
    out->rcvdid = icom_rd_u32_le(&buf[12]);
    return true;
}

void icom_hdr_encode(uint8_t *buf, const icom_hdr_t *hdr) {
    icom_wr_u32_le(&buf[0], hdr->len);
    icom_wr_u16_le(&buf[4], hdr->type);
    icom_wr_u16_le(&buf[6], hdr->seq);
    icom_wr_u32_le(&buf[8], hdr->sentid);
    icom_wr_u32_le(&buf[12], hdr->rcvdid);
}

void icom_encode_passcode(const char *plain, uint8_t out16[16]) {
    memset(out16, 0, 16);
    if (!plain) {
        return;
    }
    for (size_t i = 0; i < 16u && plain[i] != '\0'; ++i) {
        uint8_t ch = (uint8_t)plain[i];
        unsigned p = (unsigned)ch + (unsigned)i;
        if (p > 126u) {
            p = 32u + (p % 127u);
        }
        if (p >= 32u && p <= 126u) {
            out16[i] = ICOM_PASSCODE_TABLE[p - 32u];
        } else {
            out16[i] = 0u;
        }
    }
}

bool icom_verify_passcode(const uint8_t encoded16[16], const char *expected_plain) {
    uint8_t expected_enc[16];
    icom_encode_passcode(expected_plain, expected_enc);
    uint8_t diff = 0;
    for (size_t i = 0; i < 16u; ++i) {
        diff |= (uint8_t)(encoded16[i] ^ expected_enc[i]);
    }
    return diff == 0;
}

/* Standard ITU-T G.711 u-law compression/expansion */
uint8_t icom_pcm16_to_ulaw(int16_t sample) {
    const int BIAS = 0x84;
    const int CLIP = 32635;

    int sign = (sample < 0) ? 0x80 : 0x00;
    int mag = (sample < 0) ? -(int)sample : (int)sample;
    if (mag > CLIP) {
        mag = CLIP;
    }
    mag += BIAS;

    int exponent = 7;
    for (int exp_mask = 0x4000; (mag & exp_mask) == 0 && exponent > 0; --exponent, exp_mask >>= 1) {
    }
    int mantissa = (mag >> (exponent + 3)) & 0x0F;
    return (uint8_t)(~(sign | (exponent << 4) | mantissa));
}

int16_t icom_ulaw_to_pcm16(uint8_t ulaw_byte) {
    uint8_t u = (uint8_t)(~ulaw_byte);
    int sign = (u & 0x80u) ? -1 : 1;
    int exponent = (u >> 4) & 0x07;
    int mantissa = u & 0x0F;
    int mag = (((mantissa << 3) + 0x84) << exponent) - 0x84;
    return (int16_t)(sign * mag);
}
