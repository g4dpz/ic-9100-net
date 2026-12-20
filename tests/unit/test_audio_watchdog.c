#include "test_framework.h"
#include "audio/half_duplex_audio.h"
#include "cli/usb_cli.h"

static void test_tx_watchdog_safety_trips(void) {
    tx_watchdog_t wd;
    tx_watchdog_init(&wd, 10000u, 2000u);

    /* Must refuse TX when link is down or no session */
    TEST_ASSERT(!tx_watchdog_request_tx(&wd, true, 1000u));
    tx_watchdog_set_link(&wd, true);
    TEST_ASSERT(!tx_watchdog_request_tx(&wd, true, 1000u));

    /* Allow TX once link and session are active */
    tx_watchdog_set_session(&wd, true, 1000u);
    TEST_ASSERT(tx_watchdog_request_tx(&wd, true, 1000u));
    TEST_ASSERT_EQ(tx_watchdog_evaluate(&wd, 1500u), TX_UNKEY_NONE);

    /* Trip 1: Heartbeat loss (> 2000 ms) */
    TEST_ASSERT_EQ(tx_watchdog_evaluate(&wd, 3100u), TX_UNKEY_HEARTBEAT_LOST);
    TEST_ASSERT(!wd.tx_active);

    /* Trip 2: Ethernet link down */
    TEST_ASSERT(tx_watchdog_request_tx(&wd, true, 4000u));
    tx_watchdog_set_link(&wd, false);
    TEST_ASSERT_EQ(tx_watchdog_evaluate(&wd, 4050u), TX_UNKEY_LINK_DOWN);
    TEST_ASSERT(!wd.tx_active);

    /* Trip 3: Session closed */
    tx_watchdog_set_link(&wd, true);
    TEST_ASSERT(tx_watchdog_request_tx(&wd, true, 5000u));
    tx_watchdog_set_session(&wd, false, 5100u);
    TEST_ASSERT_EQ(tx_watchdog_evaluate(&wd, 5100u), TX_UNKEY_SESSION_CLOSED);
    TEST_ASSERT(!wd.tx_active);

    /* Trip 4: Max continuous TX Time-Out Timer (TOT = 10000 ms) */
    tx_watchdog_set_session(&wd, true, 6000u);
    TEST_ASSERT(tx_watchdog_request_tx(&wd, true, 6000u));
    for (uint32_t t = 7000u; t <= 15500u; t += 1000u) {
        tx_watchdog_heartbeat(&wd, t);
        TEST_ASSERT_EQ(tx_watchdog_evaluate(&wd, t), TX_UNKEY_NONE);
    }
    tx_watchdog_heartbeat(&wd, 16100u);
    TEST_ASSERT_EQ(tx_watchdog_evaluate(&wd, 16100u), TX_UNKEY_TOT);
    TEST_ASSERT(!wd.tx_active);
    TEST_ASSERT_EQ(wd.trip_count, 4u);
}

static void test_half_duplex_audio_and_jitter_buffer(void) {
    half_duplex_audio_t hdx;
    hdx_audio_init(&hdx, 3u, 256, 256, true);

    int16_t adc[AUDIO_FRAME_SAMPLES];
    int16_t dac[AUDIO_FRAME_SAMPLES];
    audio_frame_t rx_out;
    for (size_t i = 0; i < AUDIO_FRAME_SAMPLES; ++i) {
        adc[i] = 1000;
    }

    /* RX mode: produces RX network audio, keeps DAC silent */
    TEST_ASSERT(hdx_audio_process_frame(&hdx, adc, dac, &rx_out));
    TEST_ASSERT_EQ(rx_out.samples[100], 1000);
    TEST_ASSERT_EQ(dac[100], 0);

    /* Incoming TX audio while in RX mode must be ignored */
    TEST_ASSERT(!hdx_audio_push_net_tx(&hdx, adc, AUDIO_FRAME_SAMPLES));

    /* Switch to TX mode */
    hdx_audio_set_tx(&hdx, true);
    int16_t tx_tone[AUDIO_FRAME_SAMPLES];
    for (size_t i = 0; i < AUDIO_FRAME_SAMPLES; ++i) {
        tx_tone[i] = 2000;
    }

    /* Push 2 frames (< jitter_target=3): not yet primed -> DAC remains silent, RX muted */
    TEST_ASSERT(hdx_audio_push_net_tx(&hdx, tx_tone, AUDIO_FRAME_SAMPLES));
    TEST_ASSERT(hdx_audio_push_net_tx(&hdx, tx_tone, AUDIO_FRAME_SAMPLES));
    TEST_ASSERT(!hdx_audio_process_frame(&hdx, adc, dac, &rx_out));
    TEST_ASSERT_EQ(dac[200], 0);

    /* Push 3rd frame -> primed! Next frame ramps in smoothly and reaches full 2000 after ramp */
    TEST_ASSERT(hdx_audio_push_net_tx(&hdx, tx_tone, AUDIO_FRAME_SAMPLES));
    TEST_ASSERT(!hdx_audio_process_frame(&hdx, adc, dac, &rx_out));
    TEST_ASSERT_EQ(dac[0], 0);
    TEST_ASSERT(dac[40] > 500 && dac[40] < 1500);
    TEST_ASSERT_EQ(dac[AUDIO_RAMP_SAMPLES + 10], 2000);

    /* Drain remaining 2 frames then verify clean underrun handling */
    TEST_ASSERT(!hdx_audio_process_frame(&hdx, adc, dac, &rx_out));
    TEST_ASSERT(!hdx_audio_process_frame(&hdx, adc, dac, &rx_out));
    TEST_ASSERT(!hdx_audio_process_frame(&hdx, adc, dac, &rx_out));
    TEST_ASSERT_EQ(hdx.tx_underruns, 1u);
    TEST_ASSERT_EQ(dac[100], 0);

    /* Overrun test: pushing more than AUDIO_JITTER_MAX_FRAMES drops oldest cleanly */
    for (size_t i = 0; i < AUDIO_JITTER_MAX_FRAMES + 3u; ++i) {
        TEST_ASSERT(hdx_audio_push_net_tx(&hdx, tx_tone, AUDIO_FRAME_SAMPLES));
    }
    TEST_ASSERT_EQ(hdx.tx_overruns, 3u);
    TEST_ASSERT_EQ(hdx.tx_count, AUDIO_JITTER_MAX_FRAMES);
}

typedef struct {
    char        out[1024];
    civ_frame_t last_civ;
    uint8_t     last_preambles;
    bool        civ_sent;
    bool        saved;
} cli_test_ctx_t;

static void test_cli_print(void *ctx, const char *text) {
    cli_test_ctx_t *t = (cli_test_ctx_t *)ctx;
    size_t cur = strlen(t->out);
    snprintf(t->out + cur, sizeof(t->out) - cur, "%s", text);
}

static bool test_cli_send_civ(void *ctx, const civ_frame_t *f, uint8_t pre) {
    cli_test_ctx_t *t = (cli_test_ctx_t *)ctx;
    t->last_civ = *f;
    t->last_preambles = pre;
    t->civ_sent = true;
    return true;
}

static bool test_cli_save(void *ctx, const app_config_t *cfg) {
    cli_test_ctx_t *t = (cli_test_ctx_t *)ctx;
    t->saved = app_config_validate(cfg);
    return t->saved;
}

static void test_usb_cli_commands(void) {
    app_config_t cfg;
    app_config_set_defaults(&cfg);
    ic9100_state_t st;
    ic9100_state_init(&st, 0x7Cu, 0xE0u);

    cli_test_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));

    bool link = true;
    cli_env_t env = {
        .cfg = &cfg,
        .radio_state = &st,
        .lan_srv = NULL,
        .active_ip = cfg.ip,
        .link_up = &link,
        .print_fn = test_cli_print,
        .send_civ_fn = test_cli_send_civ,
        .save_cfg_fn = test_cli_save,
        .reboot_fn = NULL,
        .cb_ctx = &ctx
    };

    cli_state_t cli;
    cli_init(&cli, &env);

    cli_exec_line(&cli, "set ip 10.0.0.91");
    TEST_ASSERT_EQ(cfg.ip[0], 10);
    TEST_ASSERT_EQ(cfg.ip[3], 91);

    app_config_t valid = cfg;
    const char *invalid_sets[] = {
        "set ip 10.0.0.1junk", "set ip 10.0.0.1.2",
        "set ip 999999999999999999999.0.0.1",
        "set civ_baud 0", "set civ_baud 19200junk",
        "set civ_addr 100", "set dhcp -1", "set tot 4294968",
        "set rx_gain 32768", "set tx_gain -32769"
    };
    for (size_t i = 0; i < sizeof(invalid_sets) / sizeof(invalid_sets[0]); ++i) {
        cli_exec_line(&cli, invalid_sets[i]);
        TEST_ASSERT_MEM_EQ(&cfg, &valid, sizeof(cfg));
    }
    cli_exec_line(&cli, "set rx_gain -128");
    TEST_ASSERT_EQ(cfg.rx_gain_q8, -128);
    TEST_ASSERT(app_config_validate(&cfg));

    cli_exec_line(&cli, "save");
    TEST_ASSERT(ctx.saved);

    cli_exec_line(&cli, "civ freq 14074000");
    TEST_ASSERT(ctx.civ_sent);
    uint64_t hz = 0;
    TEST_ASSERT(ic9100_decode_freq(&ctx.last_civ, &hz));
    TEST_ASSERT_EQ(hz, 14074000ULL);

    cli_exec_line(&cli, "civ power 1");
    TEST_ASSERT_EQ(ctx.last_civ.cmd, IC9100_CMD_POWER);
    TEST_ASSERT(ctx.last_preambles >= 20u);

    cli_exec_line(&cli, "status");
    TEST_ASSERT(strstr(ctx.out, "10.0.0.91") != NULL);
}

int main(void) {
    printf("Running audio, TX watchdog & CLI unit tests...\n");
    RUN_TEST(test_tx_watchdog_safety_trips);
    RUN_TEST(test_half_duplex_audio_and_jitter_buffer);
    RUN_TEST(test_usb_cli_commands);
    TEST_SUMMARY();
}
