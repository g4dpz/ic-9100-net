#include "test_framework.h"
#include "civ/civ_bus.h"
#include "civ/civ_frame.h"
#include "civ/ic9100_civ.h"
#include "mock_ic9100.h"

static void test_bcd_frequency_roundtrip(void) {
    const uint64_t freqs[] = {
        0ULL,
        1800000ULL,
        7074000ULL,
        14100500ULL,
        50313000ULL,
        144200000ULL,
        432100000ULL,
        1296100000ULL
    };
    for (size_t i = 0; i < sizeof(freqs) / sizeof(freqs[0]); ++i) {
        uint8_t bcd[5];
        uint64_t decoded = 0;
        TEST_ASSERT(civ_bcd_encode_freq(freqs[i], bcd));
        TEST_ASSERT(civ_bcd_decode_freq(bcd, &decoded));
        TEST_ASSERT_EQ(decoded, freqs[i]);
    }

    /* Known Icom wire vector: 14.10050 MHz -> 00 05 10 14 00 */
    uint8_t bcd_known[5];
    TEST_ASSERT(civ_bcd_encode_freq(14100500ULL, bcd_known));
    const uint8_t expected[5] = { 0x00, 0x05, 0x10, 0x14, 0x00 };
    TEST_ASSERT_MEM_EQ(bcd_known, expected, 5);

    /* Reject invalid BCD nibble */
    const uint8_t bad[5] = { 0x0A, 0x00, 0x00, 0x00, 0x00 };
    uint64_t dummy = 0;
    TEST_ASSERT(!civ_bcd_decode_freq(bad, &dummy));
}

static void test_bcd_levels_offsets_tones_dtcs(void) {
    uint8_t b2[2];
    uint16_t u16 = 0;
    TEST_ASSERT(civ_bcd_encode_u16(255u, b2));
    TEST_ASSERT_EQ(b2[0], 0x02);
    TEST_ASSERT_EQ(b2[1], 0x55);
    TEST_ASSERT(civ_bcd_decode_u16(b2, &u16));
    TEST_ASSERT_EQ(u16, 255u);

    /* 600 kHz repeater offset -> 00 60 00 */
    uint8_t off_bcd[3];
    uint32_t off_hz = 0;
    TEST_ASSERT(civ_bcd_encode_offset(600000u, off_bcd));
    TEST_ASSERT_EQ(off_bcd[0], 0x00);
    TEST_ASSERT_EQ(off_bcd[1], 0x60);
    TEST_ASSERT_EQ(off_bcd[2], 0x00);
    TEST_ASSERT(civ_bcd_decode_offset(off_bcd, &off_hz));
    TEST_ASSERT_EQ(off_hz, 600000u);

    /* 88.5 Hz CTCSS tone -> 00 08 85 */
    uint8_t tone_bcd[3];
    uint16_t tenths = 0;
    TEST_ASSERT(civ_bcd_encode_tone(885u, tone_bcd));
    TEST_ASSERT_EQ(tone_bcd[0], 0x00);
    TEST_ASSERT_EQ(tone_bcd[1], 0x08);
    TEST_ASSERT_EQ(tone_bcd[2], 0x85);
    TEST_ASSERT(civ_bcd_decode_tone(tone_bcd, &tenths));
    TEST_ASSERT_EQ(tenths, 885u);

    /* DTCS 023 with TX normal, RX inverted */
    uint8_t dtcs_bcd[3];
    uint8_t ti = 0, ri = 0;
    uint16_t code = 0;
    TEST_ASSERT(civ_bcd_encode_dtcs(0u, 1u, 23u, dtcs_bcd));
    TEST_ASSERT_EQ(dtcs_bcd[0], 0x01);
    TEST_ASSERT_EQ(dtcs_bcd[1], 0x00);
    TEST_ASSERT_EQ(dtcs_bcd[2], 0x23);
    TEST_ASSERT(civ_bcd_decode_dtcs(dtcs_bcd, &ti, &ri, &code));
    TEST_ASSERT_EQ(ti, 0u);
    TEST_ASSERT_EQ(ri, 1u);
    TEST_ASSERT_EQ(code, 23u);
}

static void test_frame_parser_and_wakeup_preamble(void) {
    civ_frame_t tx;
    ic9100_build_power(&tx, 0x7Cu, 0xE0u, true);

    uint8_t wire[64];
    uint8_t pre = ic9100_power_on_preamble_count(19200u);
    size_t len = civ_frame_encode_with_preamble(&tx, pre, wire, sizeof(wire));
    TEST_ASSERT(len > 26u);

    civ_parser_t p;
    civ_parser_init(&p);
    civ_frame_t rx;
    civ_parse_result_t res = CIV_PARSE_NEED_MORE;
    for (size_t i = 0; i < len; ++i) {
        res = civ_parser_feed(&p, wire[i], &rx);
    }
    TEST_ASSERT_EQ(res, CIV_PARSE_FRAME_READY);
    TEST_ASSERT_EQ(rx.to, 0x7Cu);
    TEST_ASSERT_EQ(rx.from, 0xE0u);
    TEST_ASSERT_EQ(rx.cmd, IC9100_CMD_POWER);
    TEST_ASSERT_EQ(rx.data_len, 1u);
    TEST_ASSERT_EQ(rx.data[0], 0x01u);
}

static void test_frame_parser_payload_boundary(void) {
    civ_parser_t p;
    civ_frame_t rx;
    civ_parser_init(&p);
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        TEST_ASSERT_EQ(civ_parser_feed(&p, CIV_PREAMBLE, &rx), CIV_PARSE_NEED_MORE);
        TEST_ASSERT_EQ(civ_parser_feed(&p, CIV_PREAMBLE, &rx), CIV_PARSE_NEED_MORE);
        TEST_ASSERT_EQ(civ_parser_feed(&p, 0x7C, &rx), CIV_PARSE_NEED_MORE);
        TEST_ASSERT_EQ(civ_parser_feed(&p, 0xE0, &rx), CIV_PARSE_NEED_MORE);
        TEST_ASSERT_EQ(civ_parser_feed(&p, 0x14, &rx), CIV_PARSE_NEED_MORE);
        for (size_t i = 0; i < CIV_MAX_DATA_LEN; ++i) {
            TEST_ASSERT_EQ(civ_parser_feed(&p, 0x55, &rx), CIV_PARSE_NEED_MORE);
        }
        if (attempt == 0) {
            TEST_ASSERT_EQ(civ_parser_feed(&p, CIV_EOM, &rx), CIV_PARSE_FRAME_READY);
            TEST_ASSERT_EQ(rx.data_len, CIV_MAX_DATA_LEN);
            TEST_ASSERT_EQ(rx.data[CIV_MAX_DATA_LEN - 1u], 0x55);
        } else {
            TEST_ASSERT_EQ(civ_parser_feed(&p, 0x55, &rx), CIV_PARSE_ERROR);
        }
    }
}

typedef struct {
    ic9100_state_t state;
    civ_frame_t    last_rx;
    uint32_t       rx_count;
    uint32_t       ptt_transitions;
} bus_test_ctx_t;

static void on_civ_rx(void *ctx, const civ_frame_t *frame) {
    bus_test_ctx_t *t = (bus_test_ctx_t *)ctx;
    t->last_rx = *frame;
    t->rx_count++;
    bool ptt_changed = false;
    ic9100_state_apply_frame(&t->state, frame, &ptt_changed);
    if (ptt_changed) {
        t->ptt_transitions++;
    }
}

static void send_and_pump(civ_bus_t *bus, const civ_frame_t *f, uint32_t *now_ms) {
    TEST_ASSERT(civ_bus_send_frame(bus, f, 2u, *now_ms));
    for (int i = 0; i < 10; ++i) {
        *now_ms += 10u;
        civ_bus_poll(bus, *now_ms);
    }
}

static void test_bus_echo_stripping_and_collision_retry(void) {
    mock_ic9100_t radio;
    mock_ic9100_init(&radio, 0x7Cu);

    bus_test_ctx_t rx_ctx;
    memset(&rx_ctx, 0, sizeof(rx_ctx));
    ic9100_state_init(&rx_ctx.state, 0x7Cu, 0xE0u);

    civ_bus_t bus;
    civ_bus_config_t cfg = {
        .write_fn = mock_ic9100_phy_write,
        .read_fn = mock_ic9100_phy_read,
        .phy_ctx = &radio,
        .rx_cb = on_civ_rx,
        .rx_ctx = &rx_ctx,
        .single_wire_echo = true
    };
    civ_bus_init(&bus, &cfg);

    uint32_t now = 100u;

    /* Normal read frequency with single-wire echo stripped cleanly */
    civ_frame_t req;
    ic9100_build_read_freq(&req, 0x7Cu, 0xE0u);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.rx_count, 1u);
    TEST_ASSERT_EQ(rx_ctx.state.band[0].freq_hz, 14200000ULL);
    TEST_ASSERT(bus.stats.echo_bytes_stripped > 0u);
    TEST_ASSERT_EQ(bus.stats.collisions, 0u);

    /* Inject collision on next TX; verify bus detects jam, backs off, retries, and succeeds */
    radio.inject_next_collision = true;
    TEST_ASSERT(ic9100_build_set_freq(&req, 0x7Cu, 0xE0u, 7074000ULL));
    TEST_ASSERT(civ_bus_send_frame(&bus, &req, 2u, now));
    for (int i = 0; i < 20; ++i) {
        now += 10u;
        civ_bus_poll(&bus, now);
    }
    TEST_ASSERT_EQ(bus.stats.collisions, 1u);
    TEST_ASSERT_EQ(bus.stats.retries, 1u);
    TEST_ASSERT(civ_frame_is_ok(&rx_ctx.last_rx));
    TEST_ASSERT_EQ(radio.state.band[0].freq_hz, 7074000ULL);
}

static void test_bus_urgent_unkey_while_busy_and_colliding(void) {
    mock_ic9100_t radio;
    mock_ic9100_init(&radio, 0x7Cu);

    bus_test_ctx_t rx_ctx;
    memset(&rx_ctx, 0, sizeof(rx_ctx));
    ic9100_state_init(&rx_ctx.state, 0x7Cu, 0xE0u);

    civ_bus_t bus;
    civ_bus_config_t cfg = {
        .write_fn = mock_ic9100_phy_write,
        .read_fn = mock_ic9100_phy_read,
        .phy_ctx = &radio,
        .rx_cb = on_civ_rx,
        .rx_ctx = &rx_ctx,
        .single_wire_echo = true
    };
    civ_bus_init(&bus, &cfg);

    uint32_t now = 500u;

    /* Put mock radio into TX first */
    civ_frame_t ptt_on;
    ic9100_build_set_ptt(&ptt_on, 0x7Cu, 0xE0u, true);
    send_and_pump(&bus, &ptt_on, &now);
    TEST_ASSERT(radio.state.tx_active);

    /* Start a normal command that collides (leaving bus busy in backoff) */
    radio.inject_next_collision = true;
    civ_frame_t read_s;
    ic9100_build_read_meter(&read_s, 0x7Cu, 0xE0u, IC9100_MTR_S_METER);
    TEST_ASSERT(civ_bus_send_frame(&bus, &read_s, 2u, now));
    TEST_ASSERT(civ_bus_is_busy(&bus));

    /* Queue an urgent emergency PTT unkey while bus is busy (and normal send would fail) */
    civ_frame_t unkey;
    ic9100_build_set_ptt(&unkey, 0x7Cu, 0xE0u, false);
    TEST_ASSERT(!civ_bus_send_frame(&bus, &unkey, 2u, now));
    TEST_ASSERT(civ_bus_send_urgent(&bus, &unkey, 2u, now));
    TEST_ASSERT_EQ(civ_bus_urgent_status(&bus), CIV_URGENT_PENDING);

    /* Pump bus through collision backoff + normal completion + urgent dispatch */
    for (int i = 0; i < 30; ++i) {
        now += 10u;
        civ_bus_poll(&bus, now);
    }

    /* Radio MUST be unkeyed even though bus was busy & colliding when unkey fired */
    TEST_ASSERT(!radio.state.tx_active);
    TEST_ASSERT(!civ_bus_is_busy(&bus));
    TEST_ASSERT_EQ(civ_bus_urgent_status(&bus), CIV_URGENT_SUCCEEDED);

    /* Verify urgent failure status when all retries fail (e.g. shorted/disconnected bus) */
    radio.echo_enabled = false;
    TEST_ASSERT(civ_bus_send_urgent(&bus, &unkey, 2u, now));
    TEST_ASSERT_EQ(civ_bus_urgent_status(&bus), CIV_URGENT_PENDING);
    for (int i = 0; i < 60; ++i) {
        now += 20u;
        civ_bus_poll(&bus, now);
    }
    TEST_ASSERT_EQ(civ_bus_urgent_status(&bus), CIV_URGENT_FAILED);
    radio.echo_enabled = true;

    /* Oversized urgent frames (preambles + header + max payload > CIV_MAX_WIRE_LEN) must be
     * rejected consistently both when idle and while busy. */
    civ_frame_t oversized;
    memset(&oversized, 0, sizeof(oversized));
    oversized.to = 0x7Cu;
    oversized.from = 0xE0u;
    oversized.cmd = 0x1A;
    oversized.data_len = CIV_MAX_DATA_LEN;
    TEST_ASSERT(!civ_bus_send_urgent(&bus, &oversized, 40u, now));

    radio.inject_next_collision = true;
    TEST_ASSERT(civ_bus_send_frame(&bus, &read_s, 2u, now));
    TEST_ASSERT(civ_bus_is_busy(&bus));
    TEST_ASSERT(!civ_bus_send_urgent(&bus, &oversized, 40u, now));
    for (int i = 0; i < 30; ++i) {
        now += 10u;
        civ_bus_poll(&bus, now);
    }
    TEST_ASSERT(!civ_bus_is_busy(&bus));
}

static void test_full_ic9100_command_coverage(void) {
    mock_ic9100_t radio;
    mock_ic9100_init(&radio, 0x7Cu);

    bus_test_ctx_t rx_ctx;
    memset(&rx_ctx, 0, sizeof(rx_ctx));
    ic9100_state_init(&rx_ctx.state, 0x7Cu, 0xE0u);

    civ_bus_t bus;
    civ_bus_config_t cfg = {
        .write_fn = mock_ic9100_phy_write,
        .read_fn = mock_ic9100_phy_read,
        .phy_ctx = &radio,
        .rx_cb = on_civ_rx,
        .rx_ctx = &rx_ctx,
        .single_wire_echo = true
    };
    civ_bus_init(&bus, &cfg);

    uint32_t now = 1000u;
    civ_frame_t req;

    /* Mode + Filter */
    ic9100_build_set_mode(&req, 0x7Cu, 0xE0u, IC9100_MODE_CW, IC9100_FIL_2);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT(civ_frame_is_ok(&rx_ctx.last_rx));
    ic9100_build_read_mode(&req, 0x7Cu, 0xE0u);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.state.band[0].mode, IC9100_MODE_CW);
    TEST_ASSERT_EQ(rx_ctx.state.band[0].filter, IC9100_FIL_2);

    /* Main/Sub band selection + independent frequency on Sub band (2m) */
    ic9100_build_vfo_op(&req, 0x7Cu, 0xE0u, IC9100_VFO_SELECT_SUB);
    ic9100_state_apply_frame(&rx_ctx.state, &req, NULL);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT(ic9100_build_set_freq(&req, 0x7Cu, 0xE0u, 144174000ULL));
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_freq(&req, 0x7Cu, 0xE0u);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.state.band[1].freq_hz, 144174000ULL);

    /* Switch back to Main band */
    ic9100_build_vfo_op(&req, 0x7Cu, 0xE0u, IC9100_VFO_SELECT_MAIN);
    ic9100_state_apply_frame(&rx_ctx.state, &req, NULL);
    send_and_pump(&bus, &req, &now);

    /* Levels (0x14) */
    TEST_ASSERT(ic9100_build_set_level(&req, 0x7Cu, 0xE0u, IC9100_LVL_RF_POWER, 200u));
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_level(&req, 0x7Cu, 0xE0u, IC9100_LVL_RF_POWER);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.state.levels[IC9100_LVL_RF_POWER], 200u);

    /* Meters (0x15) */
    ic9100_build_read_meter(&req, 0x7Cu, 0xE0u, IC9100_MTR_S_METER);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.state.s_meter, 120u);

    /* Functions (0x16): Satellite Mode & Preamp */
    ic9100_build_set_func(&req, 0x7Cu, 0xE0u, IC9100_FUNC_SATELLITE_MODE, 1u);
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_func(&req, 0x7Cu, 0xE0u, IC9100_FUNC_SATELLITE_MODE);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT(rx_ctx.state.satellite_mode);

    /* CW Keyer (0x17) */
    TEST_ASSERT(ic9100_build_send_cw(&req, 0x7Cu, 0xE0u, "CQ DE IC9100 K"));
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(strcmp(radio.last_cw_text, "CQ DE IC9100 K"), 0);

    /* Extended Set Mode (0x1A 0x05) */
    const uint8_t acc_lvl[2] = { 0x01, 0x28 };
    TEST_ASSERT(ic9100_build_write_set_mode(&req, 0x7Cu, 0xE0u, 0x00, 0x52, acc_lvl, 2));
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT(ic9100_build_read_set_mode(&req, 0x7Cu, 0xE0u, 0x00, 0x52));
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.last_rx.data_len, 5u);
    TEST_ASSERT_MEM_EQ(&rx_ctx.last_rx.data[3], acc_lvl, 2);

    /* Tones & DTCS (0x1B) */
    TEST_ASSERT(ic9100_build_set_tone(&req, 0x7Cu, 0xE0u, IC9100_TONE_REPEATER, 1230u));
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_tone(&req, 0x7Cu, 0xE0u, IC9100_TONE_REPEATER);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.state.band[0].tone_tenths_hz, 1230u);

    TEST_ASSERT(ic9100_build_set_dtcs(&req, 0x7Cu, 0xE0u, 1u, 0u, 114u));
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_tone(&req, 0x7Cu, 0xE0u, IC9100_TONE_DTCS);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.state.band[0].dtcs_tx_inv, 1u);
    TEST_ASSERT_EQ(rx_ctx.state.band[0].dtcs_code, 114u);

    /* PTT (0x1C 0x00) + ATU (0x1C 0x01) */
    ic9100_build_set_ptt(&req, 0x7Cu, 0xE0u, true);
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_ptt(&req, 0x7Cu, 0xE0u);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT(rx_ctx.state.tx_active);
    TEST_ASSERT_EQ(rx_ctx.ptt_transitions, 1u);

    ic9100_build_set_atu(&req, 0x7Cu, 0xE0u, IC9100_ATU_TUNE);
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_atu(&req, 0x7Cu, 0xE0u);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.state.atu_state, IC9100_ATU_TUNE);

    ic9100_build_set_ptt(&req, 0x7Cu, 0xE0u, false);
    send_and_pump(&bus, &req, &now);
    ic9100_build_read_ptt(&req, 0x7Cu, 0xE0u);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT(!rx_ctx.state.tx_active);
    TEST_ASSERT_EQ(rx_ctx.ptt_transitions, 2u);

    /* Transceiver ID (0x19 0x00) */
    ic9100_build_read_id(&req, 0x7Cu, 0xE0u);
    send_and_pump(&bus, &req, &now);
    TEST_ASSERT_EQ(rx_ctx.last_rx.cmd, IC9100_CMD_READ_ID);
    TEST_ASSERT_EQ(rx_ctx.last_rx.data[1], 0x7Cu);
}

int main(void) {
    printf("Running IC-9100 CI-V unit tests...\n");
    RUN_TEST(test_bcd_frequency_roundtrip);
    RUN_TEST(test_bcd_levels_offsets_tones_dtcs);
    RUN_TEST(test_frame_parser_and_wakeup_preamble);
    RUN_TEST(test_frame_parser_payload_boundary);
    RUN_TEST(test_bus_echo_stripping_and_collision_retry);
    RUN_TEST(test_bus_urgent_unkey_while_busy_and_colliding);
    RUN_TEST(test_full_ic9100_command_coverage);
    TEST_SUMMARY();
}
