#ifndef IC9100_CIV_FRAME_H
#define IC9100_CIV_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CIV_PREAMBLE         0xFEu
#define CIV_EOM              0xFDu
#define CIV_COLLISION_JAM    0xFCu
#define CIV_OK               0xFBu
#define CIV_NG               0xFAu
#define CIV_ADDR_BROADCAST   0x00u

#define CIV_MAX_DATA_LEN     128u
#define CIV_MAX_WIRE_LEN     (6u + CIV_MAX_DATA_LEN + 32u) /* extra headroom for wakeup preambles */

typedef struct {
    uint8_t to;
    uint8_t from;
    uint8_t cmd;
    uint8_t data_len;
    uint8_t data[CIV_MAX_DATA_LEN];
} civ_frame_t;

typedef enum {
    CIV_PARSE_NEED_MORE = 0,
    CIV_PARSE_FRAME_READY,
    CIV_PARSE_COLLISION,
    CIV_PARSE_ERROR
} civ_parse_result_t;

typedef struct {
    uint8_t state;
    uint8_t buf[CIV_MAX_DATA_LEN + 4u];
    size_t  len;
} civ_parser_t;

void civ_parser_init(civ_parser_t *p);
void civ_parser_reset(civ_parser_t *p);
civ_parse_result_t civ_parser_feed(civ_parser_t *p, uint8_t byte, civ_frame_t *out_frame);

/* Serialize frame to wire format: FE FE <to> <from> <cmd> [data...] FD.
 * Returns total encoded length, or 0 on error. */
size_t civ_frame_encode(const civ_frame_t *frame, uint8_t *out, size_t out_cap);

/* Serialize frame with extra leading 0xFE wake-up preambles (used for 0x18 0x01 Power On). */
size_t civ_frame_encode_with_preamble(const civ_frame_t *frame, uint8_t preamble_count,
                                      uint8_t *out, size_t out_cap);

/* Helper predicates */
static inline bool civ_frame_is_ok(const civ_frame_t *f) {
    return f && f->cmd == CIV_OK && f->data_len == 0;
}

static inline bool civ_frame_is_ng(const civ_frame_t *f) {
    return f && f->cmd == CIV_NG && f->data_len == 0;
}

/* ============================================================================
 * Icom BCD Encoding / Decoding Helpers
 * ============================================================================ */

/* 5-byte LSB-first BCD frequency (1 Hz resolution, 0 .. 9,999,999,999 Hz) */
bool civ_bcd_encode_freq(uint64_t freq_hz, uint8_t out[5]);
bool civ_bcd_decode_freq(const uint8_t in[5], uint64_t *out_freq_hz);

/* 2-byte big-endian BCD integer (0 .. 9999; used for 0x14 levels, 0x15 meters, memory ch) */
bool civ_bcd_encode_u16(uint16_t value, uint8_t out[2]);
bool civ_bcd_decode_u16(const uint8_t in[2], uint16_t *out_value);

/* 1-byte BCD integer (0 .. 99) */
bool civ_bcd_encode_u8(uint8_t value, uint8_t *out);
bool civ_bcd_decode_u8(uint8_t in, uint8_t *out_value);

/* 3-byte LSB-first BCD duplex offset in Hz (100 Hz resolution, 0 .. 99,999,900 Hz) */
bool civ_bcd_encode_offset(uint32_t offset_hz, uint8_t out[3]);
bool civ_bcd_decode_offset(const uint8_t in[3], uint32_t *out_offset_hz);

/* 3-byte big-endian BCD CTCSS/TSQL tone in 0.1 Hz units (e.g. 885 -> 00 08 85 = 88.5 Hz) */
bool civ_bcd_encode_tone(uint16_t tenths_hz, uint8_t out[3]);
bool civ_bcd_decode_tone(const uint8_t in[3], uint16_t *out_tenths_hz);

/* 3-byte DTCS code (0x1B 0x02): tx_inv/rx_inv in {0,1}, octal_code 0..777 (decimal digits 0..7) */
bool civ_bcd_encode_dtcs(uint8_t tx_inv, uint8_t rx_inv, uint16_t code_digits, uint8_t out[3]);
bool civ_bcd_decode_dtcs(const uint8_t in[3], uint8_t *tx_inv, uint8_t *rx_inv, uint16_t *code_digits);

#endif /* IC9100_CIV_FRAME_H */
