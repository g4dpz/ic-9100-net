#include "audio/half_duplex_audio.h"

#include <string.h>

static int16_t clamp_i16(int32_t v) {
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t)v;
}

static int16_t apply_gain_q8(int16_t s, int16_t gain_q8) {
    int32_t scaled = ((int32_t)s * (int32_t)gain_q8) >> 8;
    return clamp_i16(scaled);
}

/* ============================================================================
 * TX Safety Watchdog
 * ============================================================================ */

void tx_watchdog_init(tx_watchdog_t *wd, uint32_t tot_ms, uint32_t heartbeat_timeout_ms) {
    if (!wd) {
        return;
    }
    memset(wd, 0, sizeof(*wd));
    wd->tot_ms = tot_ms ? tot_ms : TX_DEFAULT_TOT_MS;
    wd->heartbeat_timeout_ms = heartbeat_timeout_ms ? heartbeat_timeout_ms : TX_DEFAULT_HEARTBEAT_MS;
}

void tx_watchdog_set_link(tx_watchdog_t *wd, bool link_up) {
    if (wd) {
        wd->link_up = link_up;
    }
}

void tx_watchdog_set_session(tx_watchdog_t *wd, bool session_active, uint32_t now_ms) {
    if (!wd) {
        return;
    }
    wd->session_active = session_active;
    if (session_active) {
        wd->last_heartbeat_ms = now_ms;
    }
}

void tx_watchdog_heartbeat(tx_watchdog_t *wd, uint32_t now_ms) {
    if (wd) {
        wd->last_heartbeat_ms = now_ms;
    }
}

bool tx_watchdog_request_tx(tx_watchdog_t *wd, bool tx_on, uint32_t now_ms) {
    if (!wd) {
        return false;
    }
    if (!tx_on) {
        wd->tx_active = false;
        return true;
    }
    /* Refuse TX if link is down or no active client session */
    if (!wd->link_up || !wd->session_active) {
        wd->tx_active = false;
        return false;
    }
    if (!wd->tx_active) {
        wd->tx_active = true;
        wd->tx_start_ms = now_ms;
        wd->last_heartbeat_ms = now_ms;
    }
    return true;
}

tx_unkey_reason_t tx_watchdog_evaluate(tx_watchdog_t *wd, uint32_t now_ms) {
    if (!wd || !wd->tx_active) {
        return TX_UNKEY_NONE;
    }

    tx_unkey_reason_t trip = TX_UNKEY_NONE;
    if (!wd->link_up) {
        trip = TX_UNKEY_LINK_DOWN;
    } else if (!wd->session_active) {
        trip = TX_UNKEY_SESSION_CLOSED;
    } else if ((now_ms - wd->last_heartbeat_ms) > wd->heartbeat_timeout_ms) {
        trip = TX_UNKEY_HEARTBEAT_LOST;
    } else if ((now_ms - wd->tx_start_ms) > wd->tot_ms) {
        trip = TX_UNKEY_TOT;
    }

    if (trip != TX_UNKEY_NONE) {
        wd->tx_active = false;
        wd->last_trip_reason = trip;
        wd->trip_count++;
    }
    return trip;
}

const char *tx_unkey_reason_str(tx_unkey_reason_t reason) {
    switch (reason) {
    case TX_UNKEY_NONE:           return "NONE";
    case TX_UNKEY_TOT:            return "TX_TIMEOUT_TOT";
    case TX_UNKEY_HEARTBEAT_LOST: return "HEARTBEAT_LOST";
    case TX_UNKEY_LINK_DOWN:      return "ETH_LINK_DOWN";
    case TX_UNKEY_SESSION_CLOSED: return "SESSION_CLOSED";
    default:                      return "UNKNOWN";
    }
}

/* ============================================================================
 * Half-Duplex Audio Engine
 * ============================================================================ */

void hdx_audio_init(half_duplex_audio_t *hdx, uint8_t jitter_target,
                    int16_t rx_gain_q8, int16_t tx_gain_q8, bool mute_rx_during_tx) {
    if (!hdx) {
        return;
    }
    memset(hdx, 0, sizeof(*hdx));
    if (jitter_target < 1u) jitter_target = 1u;
    if (jitter_target >= AUDIO_JITTER_MAX_FRAMES) jitter_target = AUDIO_JITTER_MAX_FRAMES - 1u;
    hdx->jitter_target = jitter_target;
    hdx->rx_gain_q8 = rx_gain_q8;
    hdx->tx_gain_q8 = tx_gain_q8;
    hdx->mute_rx_during_tx = mute_rx_during_tx;
}

void hdx_audio_set_tx(half_duplex_audio_t *hdx, bool tx_on) {
    if (!hdx || hdx->tx_mode == tx_on) {
        return;
    }
    hdx->tx_mode = tx_on;
    hdx->tx_head = 0;
    hdx->tx_tail = 0;
    hdx->tx_count = 0;
    hdx->tx_primed = false;
    hdx->ramp_remaining = AUDIO_RAMP_SAMPLES;
    hdx->ramp_in = true;
}

bool hdx_audio_push_net_tx(half_duplex_audio_t *hdx, const int16_t *pcm16, size_t sample_count) {
    if (!hdx || !pcm16 || sample_count == 0) {
        return false;
    }
    /* Discard incoming TX audio when in RX mode to keep turnaround crisp */
    if (!hdx->tx_mode) {
        return false;
    }
    if (hdx->tx_count >= AUDIO_JITTER_MAX_FRAMES) {
        /* Drop oldest frame to bound latency */
        hdx->tx_tail = (hdx->tx_tail + 1u) % AUDIO_JITTER_MAX_FRAMES;
        hdx->tx_count--;
        hdx->tx_overruns++;
    }

    audio_frame_t *slot = &hdx->tx_ring[hdx->tx_head];
    size_t copy_n = sample_count;
    if (copy_n > AUDIO_FRAME_SAMPLES) {
        copy_n = AUDIO_FRAME_SAMPLES;
    }
    memcpy(slot->samples, pcm16, copy_n * sizeof(int16_t));
    if (copy_n < AUDIO_FRAME_SAMPLES) {
        memset(&slot->samples[copy_n], 0, (AUDIO_FRAME_SAMPLES - copy_n) * sizeof(int16_t));
    }
    slot->count = AUDIO_FRAME_SAMPLES;

    hdx->tx_head = (hdx->tx_head + 1u) % AUDIO_JITTER_MAX_FRAMES;
    hdx->tx_count++;

    if (!hdx->tx_primed && hdx->tx_count >= hdx->jitter_target) {
        hdx->tx_primed = true;
    }
    return true;
}

bool hdx_audio_process_frame(half_duplex_audio_t *hdx,
                             const int16_t adc_in[AUDIO_FRAME_SAMPLES],
                             int16_t dac_out[AUDIO_FRAME_SAMPLES],
                             audio_frame_t *net_rx_out) {
    if (!hdx || !adc_in || !dac_out) {
        return false;
    }

    if (!hdx->tx_mode) {
        /* RX mode: silence DAC, forward scaled ADC audio to network */
        memset(dac_out, 0, AUDIO_FRAME_SAMPLES * sizeof(int16_t));
        if (net_rx_out) {
            for (size_t i = 0; i < AUDIO_FRAME_SAMPLES; ++i) {
                int16_t s = apply_gain_q8(adc_in[i], hdx->rx_gain_q8);
                if (hdx->ramp_remaining > 0) {
                    int32_t prog = (int32_t)(AUDIO_RAMP_SAMPLES - hdx->ramp_remaining);
                    s = (int16_t)((s * prog) / (int32_t)AUDIO_RAMP_SAMPLES);
                    hdx->ramp_remaining--;
                }
                net_rx_out->samples[i] = s;
            }
            net_rx_out->count = AUDIO_FRAME_SAMPLES;
            hdx->rx_frames_out++;
            return true;
        }
        return false;
    }

    /* TX mode: play buffered network TX audio to DAC */
    if (!hdx->tx_primed || hdx->tx_count == 0) {
        memset(dac_out, 0, AUDIO_FRAME_SAMPLES * sizeof(int16_t));
        if (hdx->tx_primed) {
            hdx->tx_underruns++;
            hdx->tx_primed = false;
            hdx->ramp_remaining = AUDIO_RAMP_SAMPLES;
        }
    } else {
        const audio_frame_t *slot = &hdx->tx_ring[hdx->tx_tail];
        for (size_t i = 0; i < AUDIO_FRAME_SAMPLES; ++i) {
            int16_t s = apply_gain_q8(slot->samples[i], hdx->tx_gain_q8);
            if (hdx->ramp_remaining > 0) {
                int32_t prog = (int32_t)(AUDIO_RAMP_SAMPLES - hdx->ramp_remaining);
                s = (int16_t)((s * prog) / (int32_t)AUDIO_RAMP_SAMPLES);
                hdx->ramp_remaining--;
            }
            dac_out[i] = s;
        }
        hdx->tx_tail = (hdx->tx_tail + 1u) % AUDIO_JITTER_MAX_FRAMES;
        hdx->tx_count--;
        hdx->tx_frames_played++;
    }

    if (hdx->mute_rx_during_tx || !net_rx_out) {
        return false;
    }
    /* Optional: emit silent RX frames while transmitting if client expects continuous clock */
    memset(net_rx_out->samples, 0, AUDIO_FRAME_SAMPLES * sizeof(int16_t));
    net_rx_out->count = AUDIO_FRAME_SAMPLES;
    hdx->rx_frames_out++;
    return true;
}
