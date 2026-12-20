#ifndef IC9100_MOCK_TRANSCEIVER_H
#define IC9100_MOCK_TRANSCEIVER_H

#include "civ/civ_frame.h"
#include "civ/ic9100_civ.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MOCK_SET_MODE_SLOTS 32u

typedef struct {
    uint8_t group_bcd;
    uint8_t item_bcd;
    uint8_t len;
    uint8_t value[16];
    bool    used;
} mock_set_mode_entry_t;

typedef struct {
    ic9100_state_t        state;
    uint8_t               if_filter_width;
    uint8_t               agc_time;
    uint16_t              selected_mem;
    char                  last_cw_text[32];
    mock_set_mode_entry_t set_mode[MOCK_SET_MODE_SLOTS];

    /* Wire-level byte FIFO for testing single-wire civ_bus_t */
    civ_parser_t          parser;
    uint8_t               rx_fifo[1024];
    size_t                rx_head;
    size_t                rx_tail;
    bool                  echo_enabled;
    bool                  inject_next_collision;
} mock_ic9100_t;

void mock_ic9100_init(mock_ic9100_t *m, uint8_t radio_addr);

/* Direct frame-level handler: processes request frame and populates reply frame.
 * Returns true if a reply should be sent. */
bool mock_ic9100_handle_frame(mock_ic9100_t *m, const civ_frame_t *req, civ_frame_t *reply);

/* Wire-level PHY callbacks compatible with civ_bus_config_t */
size_t mock_ic9100_phy_write(void *ctx, const uint8_t *data, size_t len);
size_t mock_ic9100_phy_read(void *ctx, uint8_t *out, size_t max_len);

#endif /* IC9100_MOCK_TRANSCEIVER_H */
