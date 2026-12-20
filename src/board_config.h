#ifndef IC9100_BOARD_CONFIG_H
#define IC9100_BOARD_CONFIG_H

#include <stdint.h>

/* ============================================================================
 * WIZnet W5500-EVB-Pico Hardwired Onboard Pins (SPI0)
 * ============================================================================ */
#define W5500_SPI_PORT       spi0
#define W5500_PIN_MISO       16
#define W5500_PIN_CS         17
#define W5500_PIN_SCK        18
#define W5500_PIN_MOSI       19
#define W5500_PIN_RST        20
#define W5500_PIN_INT        21
#define W5500_SPI_BAUDRATE   (31250 * 1000) /* 31.25 MHz */

/* ============================================================================
 * IC-9100 CI-V Interface (UART0 -> REMOTE 3.5mm open-collector TTL bus)
 * ============================================================================ */
#define CIV_UART_ID          uart0
#define CIV_PIN_TX           0
#define CIV_PIN_RX           1
#define CIV_DEFAULT_BAUD     19200u
#define CIV_DEFAULT_RADIO_ADDR  0x7Cu
#define CIV_CONTROLLER_ADDR     0xE0u

/* ============================================================================
 * External I2S Audio Codec (PIO0 + optional I2C1)
 * Note: BCLK and LRCLK MUST be consecutive pins for RP2040 PIO 2-bit side-set
 * ============================================================================ */
#define CODEC_I2C_ID         i2c1
#define CODEC_PIN_SDA        2
#define CODEC_PIN_SCL        3

#define I2S_PIN_MCLK         6
#define I2S_PIN_BCLK         7
#define I2S_PIN_LRCLK        8
#define I2S_PIN_DOUT         9   /* RP2040 -> DAC -> IC-9100 ACC MOD */
#define I2S_PIN_DIN          10  /* IC-9100 ACC AF OUT -> ADC -> RP2040 */

/* ============================================================================
 * Hardware Radio Control & Status Pins (ACC 13-pin DIN)
 * ============================================================================ */
#define RADIO_PIN_PTT_OUT    11  /* Active-HIGH drives open-collector ACC PTT */
#define RADIO_PIN_SQL_IN     12  /* Optional ACC Pin 6 SQL sense */
#define RADIO_PIN_SEND_IN    13  /* Optional ACC Pin 3 SEND sense */
#define BOARD_PIN_LED        25  /* Onboard status LED */

/* ============================================================================
 * W5500 Socket Assignments & Buffer Sizes (Total: 16 KB TX + 16 KB RX)
 * ============================================================================ */
#define W5500_SOCK_CTRL      0   /* UDP 50001: Icom LAN Control */
#define W5500_SOCK_CIV       1   /* UDP 50002: Icom LAN CI-V Serial */
#define W5500_SOCK_AUDIO     2   /* UDP 50003: Icom LAN Audio */
#define W5500_SOCK_DHCP      3   /* UDP 68:    DHCP Client */
#define W5500_SOCK_RAW_CIV   4   /* TCP 50004: Optional Raw CI-V / Diagnostics */

#define W5500_TX_BUF_SIZES   { 2, 2, 8, 2, 2, 0, 0, 0 }
#define W5500_RX_BUF_SIZES   { 2, 2, 8, 2, 2, 0, 0, 0 }

/* ============================================================================
 * Icom Native LAN Protocol Defaults
 * ============================================================================ */
#define ICOM_LAN_DEFAULT_CTRL_PORT   50001u
#define ICOM_LAN_DEFAULT_CIV_PORT    50002u
#define ICOM_LAN_DEFAULT_AUDIO_PORT  50003u
#define ICOM_LAN_DEFAULT_RAW_PORT    50004u

/* ============================================================================
 * Half-Duplex Audio & TX Safety Watchdog Defaults
 * ============================================================================ */
#define AUDIO_SAMPLE_RATE_HZ         16000u
#define AUDIO_FRAME_MS               20u
#define AUDIO_FRAME_SAMPLES          ((AUDIO_SAMPLE_RATE_HZ * AUDIO_FRAME_MS) / 1000u) /* 320 */
#define AUDIO_FRAME_BYTES            (AUDIO_FRAME_SAMPLES * 2u)                        /* 640 */
#define AUDIO_JITTER_TARGET_FRAMES   3u      /* 60 ms default TX jitter buffer */
#define AUDIO_JITTER_MAX_FRAMES      12u     /* 240 ms ring capacity */
#define AUDIO_RAMP_SAMPLES           80u     /* 5 ms fade ramp @ 16 kHz */

#define TX_DEFAULT_TOT_MS            180000u /* 3-minute max continuous TX */
#define TX_DEFAULT_HEARTBEAT_MS      2000u   /* Unkey after 2s network silence */
#define TX_MIN_TOT_MS                5000u
#define TX_MAX_TOT_MS                600000u

#endif /* IC9100_BOARD_CONFIG_H */
