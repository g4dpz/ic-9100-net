#ifndef IC9100_HALF_DUPLEX_AUDIO_H
#define IC9100_HALF_DUPLEX_AUDIO_H

#include "board_config.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int16_t samples[AUDIO_FRAME_SAMPLES];
    uint16_t count;
} audio_frame_t;

typedef enum {
    TX_UNKEY_NONE = 0,
    TX_UNKEY_TOT,
    TX_UNKEY_HEARTBEAT_LOST,
    TX_UNKEY_LINK_DOWN,
    TX_UNKEY_SESSION_CLOSED
} tx_unkey_reason_t;

typedef struct {
    bool              tx_active;
    bool              link_up;
    bool              session_active;
    uint32_t          tx_start_ms;
    uint32_t          last_heartbeat_ms;
    uint32_t          tot_ms;
    uint32_t          heartbeat_timeout_ms;
    tx_unkey_reason_t last_trip_reason;
    uint32_t          trip_count;
} tx_watchdog_t;

typedef struct {
    bool      tx_mode;
    bool      mute_rx_during_tx;
    int16_t   rx_gain_q8;
    int16_t   tx_gain_q8;
    uint8_t   jitter_target;

    /* TX jitter buffer (ring of 20 ms frames) */
    audio_frame_t tx_ring[AUDIO_JITTER_MAX_FRAMES];
    size_t        tx_head;
    size_t        tx_tail;
    size_t        tx_count;
    bool          tx_primed;

    /* Clickless turnaround ramp state */
    uint16_t  ramp_remaining;
    bool      ramp_in;

    /* Telemetry counters */
    uint32_t  rx_frames_out;
    uint32_t  tx_frames_played;
    uint32_t  tx_underruns;
    uint32_t  tx_overruns;
} half_duplex_audio_t;

/* ============================================================================
 * TX Safety Watchdog API
 * ============================================================================ */
void tx_watchdog_init(tx_watchdog_t *wd, uint32_t tot_ms, uint32_t heartbeat_timeout_ms);
void tx_watchdog_set_link(tx_watchdog_t *wd, bool link_up);
void tx_watchdog_set_session(tx_watchdog_t *wd, bool session_active, uint32_t now_ms);
void tx_watchdog_heartbeat(tx_watchdog_t *wd, uint32_t now_ms);
bool tx_watchdog_request_tx(tx_watchdog_t *wd, bool tx_on, uint32_t now_ms);
tx_unkey_reason_t tx_watchdog_evaluate(tx_watchdog_t *wd, uint32_t now_ms);
const char *tx_unkey_reason_str(tx_unkey_reason_t reason);

/* ============================================================================
 * Half-Duplex Audio Engine API
 * ============================================================================ */
void hdx_audio_init(half_duplex_audio_t *hdx, uint8_t jitter_target,
                    int16_t rx_gain_q8, int16_t tx_gain_q8, bool mute_rx_during_tx);

/* Switch between RX and TX modes with clickless fade ramp and buffer flush */
void hdx_audio_set_tx(half_duplex_audio_t *hdx, bool tx_on);

/* Enqueue incoming network TX audio samples into the TX jitter buffer */
bool hdx_audio_push_net_tx(half_duplex_audio_t *hdx, const int16_t *pcm16, size_t sample_count);

/* Process one 20 ms I2S DMA frame:
 *  - Reads captured ADC samples (adc_in) -> optionally produces a network RX frame (net_rx_out)
 *  - Produces DAC samples (dac_out) from TX jitter buffer (or silence in RX mode)
 * Returns true if net_rx_out contains a valid RX frame to transmit over UDP 50003. */
bool hdx_audio_process_frame(half_duplex_audio_t *hdx,
                             const int16_t adc_in[AUDIO_FRAME_SAMPLES],
                             int16_t dac_out[AUDIO_FRAME_SAMPLES],
                             audio_frame_t *net_rx_out);

#endif /* IC9100_HALF_DUPLEX_AUDIO_H */
