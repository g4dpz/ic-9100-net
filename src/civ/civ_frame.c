#include "civ/civ_frame.h"

#include <string.h>

enum {
    PARSER_WAIT_FE1 = 0,
    PARSER_WAIT_FE2,
    PARSER_IN_FRAME
};

void civ_parser_init(civ_parser_t *p) {
    if (!p) {
        return;
    }
    p->state = PARSER_WAIT_FE1;
    p->len = 0;
}

void civ_parser_reset(civ_parser_t *p) {
    civ_parser_init(p);
}

civ_parse_result_t civ_parser_feed(civ_parser_t *p, uint8_t byte, civ_frame_t *out_frame) {
    if (!p || !out_frame) {
        return CIV_PARSE_ERROR;
    }

    if (byte == CIV_COLLISION_JAM) {
        civ_parser_reset(p);
        return CIV_PARSE_COLLISION;
    }

    switch (p->state) {
    case PARSER_WAIT_FE1:
        if (byte == CIV_PREAMBLE) {
            p->state = PARSER_WAIT_FE2;
        }
        return CIV_PARSE_NEED_MORE;

    case PARSER_WAIT_FE2:
        if (byte == CIV_PREAMBLE) {
            p->len = 0;
            p->state = PARSER_IN_FRAME;
        } else {
            p->state = PARSER_WAIT_FE1;
        }
        return CIV_PARSE_NEED_MORE;

    case PARSER_IN_FRAME:
        /* Absorb additional leading 0xFE bytes (e.g. wake-up preambles) */
        if (byte == CIV_PREAMBLE && p->len == 0) {
            return CIV_PARSE_NEED_MORE;
        }
        /* Unexpected 0xFE mid-frame indicates a new frame started after a truncated one */
        if (byte == CIV_PREAMBLE && p->len > 0) {
            p->len = 0;
            p->state = PARSER_WAIT_FE2;
            return CIV_PARSE_ERROR;
        }
        if (byte == CIV_EOM) {
            if (p->len < 3u) {
                civ_parser_reset(p);
                return CIV_PARSE_ERROR;
            }
            out_frame->to = p->buf[0];
            out_frame->from = p->buf[1];
            out_frame->cmd = p->buf[2];
            out_frame->data_len = (uint8_t)(p->len - 3u);
            if (out_frame->data_len > 0) {
                memcpy(out_frame->data, &p->buf[3], out_frame->data_len);
            }
            civ_parser_reset(p);
            return CIV_PARSE_FRAME_READY;
        }
        if (p->len >= 3u + CIV_MAX_DATA_LEN) {
            civ_parser_reset(p);
            return CIV_PARSE_ERROR;
        }
        p->buf[p->len++] = byte;
        return CIV_PARSE_NEED_MORE;

    default:
        civ_parser_reset(p);
        return CIV_PARSE_ERROR;
    }
}

size_t civ_frame_encode_with_preamble(const civ_frame_t *frame, uint8_t preamble_count,
                                      uint8_t *out, size_t out_cap) {
    if (!frame || !out || frame->data_len > CIV_MAX_DATA_LEN) {
        return 0;
    }
    if (preamble_count < 2u) {
        preamble_count = 2u;
    }
    size_t total = (size_t)preamble_count + 4u + (size_t)frame->data_len;
    if (total > out_cap) {
        return 0;
    }
    size_t pos = 0;
    for (uint8_t i = 0; i < preamble_count; ++i) {
        out[pos++] = CIV_PREAMBLE;
    }
    out[pos++] = frame->to;
    out[pos++] = frame->from;
    out[pos++] = frame->cmd;
    if (frame->data_len > 0) {
        memcpy(&out[pos], frame->data, frame->data_len);
        pos += frame->data_len;
    }
    out[pos++] = CIV_EOM;
    return pos;
}

size_t civ_frame_encode(const civ_frame_t *frame, uint8_t *out, size_t out_cap) {
    return civ_frame_encode_with_preamble(frame, 2u, out, out_cap);
}

static bool decode_bcd_byte(uint8_t b, uint8_t *out_val) {
    uint8_t hi = (uint8_t)((b >> 4) & 0x0Fu);
    uint8_t lo = (uint8_t)(b & 0x0Fu);
    if (hi > 9u || lo > 9u) {
        return false;
    }
    *out_val = (uint8_t)(hi * 10u + lo);
    return true;
}

static uint8_t encode_bcd_byte(uint8_t val) {
    return (uint8_t)(((val / 10u) << 4) | (val % 10u));
}

bool civ_bcd_encode_u8(uint8_t value, uint8_t *out) {
    if (!out || value > 99u) {
        return false;
    }
    *out = encode_bcd_byte(value);
    return true;
}

bool civ_bcd_decode_u8(uint8_t in, uint8_t *out_value) {
    if (!out_value) {
        return false;
    }
    return decode_bcd_byte(in, out_value);
}

bool civ_bcd_encode_u16(uint16_t value, uint8_t out[2]) {
    if (!out || value > 9999u) {
        return false;
    }
    out[0] = encode_bcd_byte((uint8_t)(value / 100u));
    out[1] = encode_bcd_byte((uint8_t)(value % 100u));
    return true;
}

bool civ_bcd_decode_u16(const uint8_t in[2], uint16_t *out_value) {
    if (!in || !out_value) {
        return false;
    }
    uint8_t hi = 0, lo = 0;
    if (!decode_bcd_byte(in[0], &hi) || !decode_bcd_byte(in[1], &lo)) {
        return false;
    }
    *out_value = (uint16_t)(hi * 100u + lo);
    return true;
}

bool civ_bcd_encode_freq(uint64_t freq_hz, uint8_t out[5]) {
    if (!out || freq_hz > 9999999999ULL) {
        return false;
    }
    for (int i = 0; i < 5; ++i) {
        uint8_t pair = (uint8_t)(freq_hz % 100ULL);
        out[i] = encode_bcd_byte(pair);
        freq_hz /= 100ULL;
    }
    return true;
}

bool civ_bcd_decode_freq(const uint8_t in[5], uint64_t *out_freq_hz) {
    if (!in || !out_freq_hz) {
        return false;
    }
    uint64_t hz = 0;
    uint64_t mult = 1ULL;
    for (int i = 0; i < 5; ++i) {
        uint8_t pair = 0;
        if (!decode_bcd_byte(in[i], &pair)) {
            return false;
        }
        hz += (uint64_t)pair * mult;
        mult *= 100ULL;
    }
    *out_freq_hz = hz;
    return true;
}

bool civ_bcd_encode_offset(uint32_t offset_hz, uint8_t out[3]) {
    if (!out || offset_hz > 99999900u) {
        return false;
    }
    uint32_t units = offset_hz / 100u; /* 100 Hz resolution */
    for (int i = 0; i < 3; ++i) {
        uint8_t pair = (uint8_t)(units % 100u);
        out[i] = encode_bcd_byte(pair);
        units /= 100u;
    }
    return true;
}

bool civ_bcd_decode_offset(const uint8_t in[3], uint32_t *out_offset_hz) {
    if (!in || !out_offset_hz) {
        return false;
    }
    uint32_t units = 0;
    uint32_t mult = 1u;
    for (int i = 0; i < 3; ++i) {
        uint8_t pair = 0;
        if (!decode_bcd_byte(in[i], &pair)) {
            return false;
        }
        units += (uint32_t)pair * mult;
        mult *= 100u;
    }
    *out_offset_hz = units * 100u;
    return true;
}

bool civ_bcd_encode_tone(uint16_t tenths_hz, uint8_t out[3]) {
    if (!out || tenths_hz > 9999u) {
        return false;
    }
    out[0] = 0x00u;
    out[1] = encode_bcd_byte((uint8_t)(tenths_hz / 100u));
    out[2] = encode_bcd_byte((uint8_t)(tenths_hz % 100u));
    return true;
}

bool civ_bcd_decode_tone(const uint8_t in[3], uint16_t *out_tenths_hz) {
    if (!in || !out_tenths_hz) {
        return false;
    }
    uint8_t b0 = 0, b1 = 0, b2 = 0;
    if (!decode_bcd_byte(in[0], &b0) ||
        !decode_bcd_byte(in[1], &b1) ||
        !decode_bcd_byte(in[2], &b2)) {
        return false;
    }
    *out_tenths_hz = (uint16_t)(b0 * 10000u + b1 * 100u + b2);
    return true;
}

bool civ_bcd_encode_dtcs(uint8_t tx_inv, uint8_t rx_inv, uint16_t code_digits, uint8_t out[3]) {
    if (!out || tx_inv > 1u || rx_inv > 1u || code_digits > 777u) {
        return false;
    }
    uint8_t d2 = (uint8_t)((code_digits / 100u) % 10u);
    uint8_t d1 = (uint8_t)((code_digits / 10u) % 10u);
    uint8_t d0 = (uint8_t)(code_digits % 10u);
    if (d2 > 7u || d1 > 7u || d0 > 7u) {
        return false;
    }
    out[0] = (uint8_t)((tx_inv << 4) | rx_inv);
    out[1] = d2;
    out[2] = (uint8_t)((d1 << 4) | d0);
    return true;
}

bool civ_bcd_decode_dtcs(const uint8_t in[3], uint8_t *tx_inv, uint8_t *rx_inv, uint16_t *code_digits) {
    if (!in || !tx_inv || !rx_inv || !code_digits) {
        return false;
    }
    uint8_t ti = (uint8_t)((in[0] >> 4) & 0x0Fu);
    uint8_t ri = (uint8_t)(in[0] & 0x0Fu);
    uint8_t d2 = (uint8_t)(in[1] & 0x0Fu);
    uint8_t d1 = (uint8_t)((in[2] >> 4) & 0x0Fu);
    uint8_t d0 = (uint8_t)(in[2] & 0x0Fu);
    if (ti > 1u || ri > 1u || (in[1] & 0xF0u) != 0 || d2 > 7u || d1 > 7u || d0 > 7u) {
        return false;
    }
    *tx_inv = ti;
    *rx_inv = ri;
    *code_digits = (uint16_t)(d2 * 100u + d1 * 10u + d0);
    return true;
}
