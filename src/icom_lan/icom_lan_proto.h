#ifndef IC9100_ICOM_LAN_PROTO_H
#define IC9100_ICOM_LAN_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ============================================================================
 * Icom Native LAN UDP Protocol Constants (wfview / RS-BA1 compatible)
 * ============================================================================ */

#define ICOM_HDR_SIZE              16u
#define ICOM_PKT_CONTROL_SIZE      0x10u  /* 16 B */
#define ICOM_PKT_PING_SIZE         0x15u  /* 21 B */
#define ICOM_PKT_OPENCLOSE_SIZE    0x16u  /* 22 B */
#define ICOM_PKT_RETRANSMIT_SIZE   0x18u  /* 24 B */
#define ICOM_PKT_CIV_HDR_SIZE      0x15u  /* 21 B + CI-V payload */
#define ICOM_PKT_AUDIO_HDR_SIZE    0x18u  /* 24 B + audio payload */
#define ICOM_PKT_TOKEN_SIZE        0x40u  /* 64 B */
#define ICOM_PKT_STATUS_SIZE       0x50u  /* 80 B */
#define ICOM_PKT_LOGIN_RESP_SIZE   0x60u  /* 96 B */
#define ICOM_PKT_LOGIN_SIZE        0x80u  /* 128 B */
#define ICOM_PKT_CONNINFO_SIZE     0x90u  /* 144 B */
#define ICOM_PKT_CAPABILITIES_SIZE 0xA8u  /* 168 B (single radio entry) */

#define ICOM_MAX_UDP_PACKET_SIZE   1024u

/* Outer header packet types */
typedef enum {
    ICOM_TYPE_DATA          = 0x0000,
    ICOM_TYPE_RETRANSMIT    = 0x0001,
    ICOM_TYPE_ARE_YOU_THERE = 0x0003,
    ICOM_TYPE_I_AM_HERE     = 0x0004,
    ICOM_TYPE_DISCONNECT    = 0x0005,
    ICOM_TYPE_ARE_YOU_READY = 0x0006,
    ICOM_TYPE_PING          = 0x0007
} icom_pkt_type_t;

/* Inner request types on Control port (50001) */
typedef enum {
    ICOM_REQ_LOGIN        = 0x00,
    ICOM_REQ_TOKEN_REMOVE = 0x01,
    ICOM_REQ_TOKEN_ACK    = 0x02,
    ICOM_REQ_CONNINFO     = 0x03,
    ICOM_REQ_TOKEN_RENEW  = 0x05
} icom_req_type_t;

/* Audio codec identifiers negotiated in ConnInfo */
typedef enum {
    ICOM_CODEC_ULAW_1CH   = 0x01, /* 8-bit G.711 u-law mono */
    ICOM_CODEC_PCM8_1CH   = 0x02, /* 8-bit linear PCM mono */
    ICOM_CODEC_PCM16_1CH  = 0x04  /* 16-bit signed LE PCM mono */
} icom_audio_codec_t;

/* CI-V serial tunnel command bytes (UDP 50002) */
#define ICOM_CIV_CMD_OPENCLOSE     0xC0u
#define ICOM_CIV_CMD_DATA          0xC1u
#define ICOM_CIV_MAGIC_OPEN        0x04u
#define ICOM_CIV_MAGIC_CLOSE       0x00u

/* Error status codes */
#define ICOM_ERR_OK                0x00000000u
#define ICOM_ERR_AUTH_FAILED       0xFEFFFFFFu

/* Common 16-byte header */
typedef struct {
    uint32_t len;
    uint16_t type;
    uint16_t seq;
    uint32_t sentid;
    uint32_t rcvdid;
} icom_hdr_t;

/* Unaligned-safe byte-order helpers (ARM Cortex-M0+ safe) */
uint16_t icom_rd_u16_le(const uint8_t *p);
uint32_t icom_rd_u32_le(const uint8_t *p);
uint16_t icom_rd_u16_be(const uint8_t *p);
uint32_t icom_rd_u32_be(const uint8_t *p);

void icom_wr_u16_le(uint8_t *p, uint16_t v);
void icom_wr_u32_le(uint8_t *p, uint32_t v);
void icom_wr_u16_be(uint8_t *p, uint16_t v);
void icom_wr_u32_be(uint8_t *p, uint32_t v);

bool icom_hdr_decode(const uint8_t *buf, size_t len, icom_hdr_t *out);
void icom_hdr_encode(uint8_t *buf, const icom_hdr_t *hdr);

/* Icom credential obfuscation (95-byte S-box used in Login 0x80 packets) */
void icom_encode_passcode(const char *plain, uint8_t out16[16]);
bool icom_verify_passcode(const uint8_t encoded16[16], const char *expected_plain);

/* G.711 u-law conversion helpers for compatibility with 8-bit u-law clients */
uint8_t icom_pcm16_to_ulaw(int16_t sample);
int16_t icom_ulaw_to_pcm16(uint8_t ulaw_byte);

#endif /* IC9100_ICOM_LAN_PROTO_H */
