#include "civ/civ_bus.h"

#include <string.h>

static uint32_t next_rand(uint32_t *state) {
    uint32_t x = *state ? *state : 0x9100BEEFu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void complete_tx_success(civ_bus_t *bus) {
    bool was_urgent = bus->tx_is_urgent;
    bus->tx_in_flight = false;
    bus->tx_is_urgent = false;
    bus->stats.tx_frames++;
    if (was_urgent && !bus->urgent_pending) {
        bus->urgent_status = CIV_URGENT_SUCCEEDED;
    }
}

static void complete_tx_failure(civ_bus_t *bus) {
    bool was_urgent = bus->tx_is_urgent;
    bus->tx_in_flight = false;
    bus->tx_is_urgent = false;
    bus->backoff_active = false;
    bus->stats.tx_failures++;
    if (was_urgent && !bus->urgent_pending) {
        bus->urgent_status = CIV_URGENT_FAILED;
    }
}

static void start_tx_now(civ_bus_t *bus, uint32_t now_ms) {
    bus->echo_idx = 0;
    bus->tx_start_ms = now_ms;
    bus->backoff_active = false;
    if (bus->cfg.write_fn) {
        size_t written = bus->cfg.write_fn(bus->cfg.phy_ctx, bus->tx_buf, bus->tx_len);
        if (written != bus->tx_len) {
            complete_tx_failure(bus);
            return;
        }
    }
    if (!bus->cfg.single_wire_echo) {
        complete_tx_success(bus);
    }
}

static void schedule_collision_retry(civ_bus_t *bus, uint32_t now_ms) {
    bus->stats.collisions++;
    civ_parser_reset(&bus->parser);

    if (bus->retry_count < CIV_BUS_MAX_RETRIES) {
        bus->retry_count++;
        bus->stats.retries++;
        uint32_t jitter = next_rand(&bus->prng_state) % 20u;
        bus->backoff_until_ms = now_ms + CIV_BUS_BACKOFF_BASE_MS * bus->retry_count + jitter;
        bus->backoff_active = true;
    } else {
        complete_tx_failure(bus);
    }
}

void civ_bus_init(civ_bus_t *bus, const civ_bus_config_t *cfg) {
    if (!bus || !cfg) {
        return;
    }
    memset(bus, 0, sizeof(*bus));
    bus->cfg = *cfg;
    bus->prng_state = 0x1C91007Cu;
    civ_parser_init(&bus->parser);
}

bool civ_bus_is_busy(const civ_bus_t *bus) {
    return bus && (bus->tx_in_flight || bus->backoff_active || bus->urgent_pending);
}

civ_urgent_status_t civ_bus_urgent_status(const civ_bus_t *bus) {
    return bus ? bus->urgent_status : CIV_URGENT_IDLE;
}

static bool begin_frame_tx(civ_bus_t *bus, const civ_frame_t *frame, uint8_t preamble_count,
                           bool is_urgent, uint32_t now_ms) {
    size_t len = civ_frame_encode_with_preamble(frame, preamble_count, bus->tx_buf, sizeof(bus->tx_buf));
    if (len == 0) {
        if (is_urgent) {
            bus->urgent_status = CIV_URGENT_FAILED;
        }
        return false;
    }
    bus->tx_len = len;
    bus->retry_count = 0;
    bus->tx_in_flight = true;
    bus->tx_is_urgent = is_urgent;
    start_tx_now(bus, now_ms);
    return true;
}

static void dispatch_urgent_if_idle(civ_bus_t *bus, uint32_t now_ms) {
    if (!bus->urgent_pending || bus->tx_in_flight || bus->backoff_active) {
        return;
    }
    civ_frame_t f = bus->urgent_frame;
    uint8_t pre = bus->urgent_preambles;
    bus->urgent_pending = false;
    (void)begin_frame_tx(bus, &f, pre, true, now_ms);
}

bool civ_bus_send_frame(civ_bus_t *bus, const civ_frame_t *frame, uint8_t preamble_count,
                        uint32_t now_ms) {
    if (!bus || !frame || civ_bus_is_busy(bus)) {
        return false;
    }
    return begin_frame_tx(bus, frame, preamble_count, false, now_ms);
}

bool civ_bus_send_urgent(civ_bus_t *bus, const civ_frame_t *frame, uint8_t preamble_count,
                         uint32_t now_ms) {
    if (!bus || !frame || frame->data_len > CIV_MAX_DATA_LEN) {
        return false;
    }
    uint8_t eff_pre = (preamble_count < 2u) ? 2u : preamble_count;
    size_t encoded_len = (size_t)eff_pre + 4u + (size_t)frame->data_len;
    if (encoded_len > sizeof(bus->tx_buf)) {
        return false;
    }
    bus->urgent_status = CIV_URGENT_PENDING;
    if (!bus->tx_in_flight && !bus->backoff_active) {
        bus->urgent_pending = false;
        return begin_frame_tx(bus, frame, eff_pre, true, now_ms);
    }
    bus->urgent_frame = *frame;
    bus->urgent_preambles = eff_pre;
    bus->urgent_pending = true;
    return true;
}

void civ_bus_poll(civ_bus_t *bus, uint32_t now_ms) {
    if (!bus) {
        return;
    }

    /* Handle pending collision retry backoff */
    if (bus->backoff_active) {
        if ((int32_t)(now_ms - bus->backoff_until_ms) >= 0) {
            start_tx_now(bus, now_ms);
        }
    }

    /* Read available bytes from PHY */
    uint8_t rx_chunk[64];
    size_t n = 0;
    if (bus->cfg.read_fn) {
        n = bus->cfg.read_fn(bus->cfg.phy_ctx, rx_chunk, sizeof(rx_chunk));
    }

    for (size_t i = 0; i < n; ++i) {
        uint8_t b = rx_chunk[i];

        /* Strip single-wire echo and detect bus collisions during active TX */
        if (bus->tx_in_flight && !bus->backoff_active && bus->cfg.single_wire_echo) {
            if (b == CIV_COLLISION_JAM || b != bus->tx_buf[bus->echo_idx]) {
                schedule_collision_retry(bus, now_ms);
                /* If the colliding byte wasn't a jam byte, feed it to parser in case
                 * another node started a valid frame */
                if (b != CIV_COLLISION_JAM) {
                    civ_frame_t f;
                    if (civ_parser_feed(&bus->parser, b, &f) == CIV_PARSE_FRAME_READY) {
                        bus->stats.rx_frames++;
                        if (bus->cfg.rx_cb) {
                            bus->cfg.rx_cb(bus->cfg.rx_ctx, &f);
                        }
                    }
                }
                continue;
            }

            bus->echo_idx++;
            bus->stats.echo_bytes_stripped++;
            if (bus->echo_idx >= bus->tx_len) {
                complete_tx_success(bus);
            }
            continue;
        }

        /* Normal RX byte -> frame parser */
        civ_frame_t frame;
        civ_parse_result_t res = civ_parser_feed(&bus->parser, b, &frame);
        if (res == CIV_PARSE_FRAME_READY) {
            bus->stats.rx_frames++;
            if (bus->cfg.rx_cb) {
                bus->cfg.rx_cb(bus->cfg.rx_ctx, &frame);
            }
        } else if (res == CIV_PARSE_COLLISION) {
            bus->stats.collisions++;
        } else if (res == CIV_PARSE_ERROR) {
            bus->stats.parse_errors++;
        }
    }

    /* Echo timeout watchdog (e.g., bus disconnected or shorted) */
    if (bus->tx_in_flight && !bus->backoff_active && bus->cfg.single_wire_echo) {
        if ((now_ms - bus->tx_start_ms) > CIV_BUS_ECHO_TIMEOUT_MS) {
            schedule_collision_retry(bus, now_ms);
        }
    }

    /* Immediately transmit any latched urgent frame (e.g. emergency PTT unkey) once idle */
    dispatch_urgent_if_idle(bus, now_ms);
}
