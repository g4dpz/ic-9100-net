#ifndef IC9100_CIV_BUS_H
#define IC9100_CIV_BUS_H

#include "civ/civ_frame.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CIV_BUS_MAX_RETRIES      3u
#define CIV_BUS_ECHO_TIMEOUT_MS  50u
#define CIV_BUS_BACKOFF_BASE_MS  12u

typedef size_t (*civ_phy_write_fn)(void *ctx, const uint8_t *data, size_t len);
typedef size_t (*civ_phy_read_fn)(void *ctx, uint8_t *out, size_t max_len);
typedef void (*civ_rx_frame_cb)(void *ctx, const civ_frame_t *frame);

typedef struct {
    civ_phy_write_fn write_fn;
    civ_phy_read_fn  read_fn;
    void            *phy_ctx;

    civ_rx_frame_cb  rx_cb;
    void            *rx_ctx;

    bool             single_wire_echo; /* true on REMOTE 3.5mm bus */
} civ_bus_config_t;

typedef struct {
    uint32_t tx_frames;
    uint32_t rx_frames;
    uint32_t echo_bytes_stripped;
    uint32_t collisions;
    uint32_t retries;
    uint32_t parse_errors;
    uint32_t tx_failures;
} civ_bus_stats_t;

typedef enum {
    CIV_URGENT_IDLE = 0,
    CIV_URGENT_PENDING,
    CIV_URGENT_SUCCEEDED,
    CIV_URGENT_FAILED
} civ_urgent_status_t;

typedef struct {
    civ_bus_config_t cfg;
    civ_parser_t     parser;
    civ_bus_stats_t  stats;

    /* Active TX echo-tracking & retry state */
    bool             tx_in_flight;
    bool             tx_is_urgent;
    bool             backoff_active;
    uint8_t          tx_buf[CIV_MAX_WIRE_LEN];
    size_t           tx_len;
    size_t           echo_idx;
    uint8_t          retry_count;
    uint32_t         tx_start_ms;
    uint32_t         backoff_until_ms;
    uint32_t         prng_state;

    /* Priority urgent frame slot (e.g. emergency PTT unkey 1C 00 00) */
    bool                urgent_pending;
    civ_urgent_status_t urgent_status;
    civ_frame_t         urgent_frame;
    uint8_t             urgent_preambles;
} civ_bus_t;

void civ_bus_init(civ_bus_t *bus, const civ_bus_config_t *cfg);
bool civ_bus_is_busy(const civ_bus_t *bus);
civ_urgent_status_t civ_bus_urgent_status(const civ_bus_t *bus);

/* Queue a single frame onto the single-wire CI-V bus. Returns false if busy or invalid. */
bool civ_bus_send_frame(civ_bus_t *bus, const civ_frame_t *frame, uint8_t preamble_count,
                        uint32_t now_ms);

/* Send a priority frame immediately if idle, or latch it into the urgent slot so it is
 * dispatched as soon as the current bus transaction completes (never dropped when busy). */
bool civ_bus_send_urgent(civ_bus_t *bus, const civ_frame_t *frame, uint8_t preamble_count,
                         uint32_t now_ms);

/* Poll RX bytes, strip single-wire echoes, handle collisions/retries, and dispatch frames. */
void civ_bus_poll(civ_bus_t *bus, uint32_t now_ms);

#endif /* IC9100_CIV_BUS_H */
