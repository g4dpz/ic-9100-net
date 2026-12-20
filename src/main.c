#include "board_config.h"
#include "audio/audio_codec_hal.h"
#include "audio/half_duplex_audio.h"
#include "audio/i2s_rp2040.h"
#include "civ/civ_bus.h"
#include "civ/civ_frame.h"
#include "civ/civ_uart_rp2040.h"
#include "civ/ic9100_civ.h"
#include "cli/usb_cli.h"
#include "common/spsc_ring.h"
#include "config/app_config.h"
#include "icom_lan/icom_lan_server.h"
#include "net/w5500_port.h"

#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Inter-Core Queues & Shared Atomic State (Core 0 <-> Core 1)
 * ============================================================================ */

typedef struct {
    civ_frame_t frame;
    uint8_t     preambles;
} civ_tx_item_t;

#define CIV_QUEUE_CAP    16u
#define AUDIO_QUEUE_CAP  8u

static civ_tx_item_t g_civ_to_radio_buf[CIV_QUEUE_CAP];
static civ_frame_t   g_civ_from_radio_buf[CIV_QUEUE_CAP];
static audio_frame_t g_aud_rx_to_net_buf[AUDIO_QUEUE_CAP];
static audio_frame_t g_aud_net_to_tx_buf[AUDIO_QUEUE_CAP];

static spsc_ring_t g_q_civ_to_radio;
static spsc_ring_t g_q_civ_from_radio;
static spsc_ring_t g_q_aud_rx_to_net;
static spsc_ring_t g_q_aud_net_to_tx;

static atomic_bool     g_link_up_atomic = false;
static atomic_bool     g_session_active_atomic = false;
static atomic_uint     g_force_unkey_req_seq = 0;       /* Core 0 -> Core 1 urgent unkey req */
static atomic_uint     g_force_unkey_ack_seq = 0;       /* Core 1 -> Core 0 ack after CI-V TX OK */
static atomic_bool     g_tx_actual_atomic = false;      /* Written only by Core 1 */
static atomic_uint     g_wdg_trip_seq_atomic = 0;       /* Core 1 -> Core 0 unkey sync */
static atomic_uint     g_hb_seq_atomic = 0;             /* Core 0 -> Core 1 monotonic heartbeat */

/* Core 0 objects */
static app_config_t      g_cfg;
static w5500_net_t       g_net;
static icom_lan_server_t g_lan;
static ic9100_state_t    g_radio_state;
static cli_state_t       g_cli;
static civ_parser_t      g_net_civ_parser;

typedef enum {
    UNKEY_IDLE = 0,
    UNKEY_SENDING_OFF,   /* Urgent 1C 00 00 (Set PTT OFF) in flight / retrying */
    UNKEY_QUERYING_PTT   /* Urgent 1C 00 (Read PTT) in flight / awaiting 1C 00 00 RX reply */
} c1_unkey_stage_t;

/* Core 1 objects */
static civ_uart_rp2040_t   g_civ_uart;
static civ_bus_t           g_civ_bus;
static i2s_rp2040_t        g_i2s;
static half_duplex_audio_t g_hdx;
static tx_watchdog_t       g_tx_wdg;
static uint8_t             g_active_radio_addr = CIV_DEFAULT_RADIO_ADDR;
static uint8_t             g_active_ctrl_addr = CIV_CONTROLLER_ADDR;
static bool                g_c1_obs_ptt_valid = false;
static bool                g_c1_obs_ptt_on = false;
static c1_unkey_stage_t    g_c1_unkey_stage = UNKEY_IDLE;
static bool                g_c1_unkey_confirm_needed = false;
static bool                g_c1_unkey_rx_confirmed = false;
static uint32_t            g_c1_unkey_last_sent_ms = 0;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static void set_hw_ptt(bool tx_on) {
    if (g_cfg.enable_hw_ptt) {
        gpio_put(RADIO_PIN_PTT_OUT, tx_on ? 1 : 0);
    } else {
        gpio_put(RADIO_PIN_PTT_OUT, 0);
    }
    audio_codec_set_dac_mute(!tx_on);
}

/* ============================================================================
 * Core 1: Real-Time I2S Audio, CI-V Bus PHY & TX Safety Watchdog
 * ============================================================================ */

static void core1_on_civ_from_radio(void *ctx, const civ_frame_t *frame) {
    (void)ctx;
    bool ptt_on = false;
    /* Only observe PTT status frames originating from our configured radio */
    if (frame->from == g_active_radio_addr && ic9100_decode_ptt(frame, &ptt_on)) {
        g_c1_obs_ptt_valid = true;
        g_c1_obs_ptt_on = ptt_on;
    }
    spsc_ring_push(&g_q_civ_from_radio, frame);
}

static void core1_begin_unkey_sequence(uint32_t t_ms, bool require_radio_confirm) {
    g_c1_unkey_stage = UNKEY_SENDING_OFF;
    g_c1_unkey_rx_confirmed = false;
    g_c1_unkey_last_sent_ms = t_ms;
    if (require_radio_confirm) {
        g_c1_unkey_confirm_needed = true;
    }

    civ_frame_t unkey;
    ic9100_build_set_ptt(&unkey, g_active_radio_addr, g_active_ctrl_addr, false);
    (void)civ_bus_send_urgent(&g_civ_bus, &unkey, 2u, t_ms);
}

static void core1_force_emergency_unkey(uint32_t t_ms, bool notify_trip, bool require_radio_confirm) {
    bool was_tx = g_tx_wdg.tx_active;

    /* Immediately drop hardware PTT and mute TX audio */
    g_tx_wdg.tx_active = false;
    set_hw_ptt(false);
    hdx_audio_set_tx(&g_hdx, false);
    atomic_store_explicit(&g_tx_actual_atomic, false, memory_order_release);

    /* Consumer-only drain of queued CI-V commands (prevents a queued 1C 00 01 from re-keying) */
    civ_tx_item_t discard;
    while (spsc_ring_pop(&g_q_civ_to_radio, &discard)) {
    }

    core1_begin_unkey_sequence(t_ms, was_tx || require_radio_confirm);

    if (notify_trip) {
        atomic_fetch_add_explicit(&g_wdg_trip_seq_atomic, 1u, memory_order_release);
    }
}

static void core1_entry(void) {
    /* Allow Core 0 to pause Core 1 safely during flash config saves */
    multicore_lockout_victim_init();

    civ_uart_rp2040_init(&g_civ_uart, g_cfg.civ_baud);
    civ_bus_config_t bus_cfg = {
        .write_fn = civ_uart_rp2040_write,
        .read_fn = civ_uart_rp2040_read,
        .phy_ctx = &g_civ_uart,
        .rx_cb = core1_on_civ_from_radio,
        .rx_ctx = NULL,
        .single_wire_echo = true
    };
    civ_bus_init(&g_civ_bus, &bus_cfg);

    hdx_audio_init(&g_hdx, g_cfg.jitter_target_frames,
                   g_cfg.rx_gain_q8, g_cfg.tx_gain_q8, g_cfg.mute_rx_during_tx != 0);
    tx_watchdog_init(&g_tx_wdg, g_cfg.tx_tot_ms, g_cfg.tx_heartbeat_ms);
    i2s_rp2040_init(&g_i2s, g_cfg.audio_sample_rate);

    int16_t adc_buf[AUDIO_FRAME_SAMPLES];
    int16_t dac_buf[AUDIO_FRAME_SAMPLES];
    memset(dac_buf, 0, sizeof(dac_buf));

    unsigned last_hb_seq = 0;
    unsigned last_unkey_req_seq = 0;
    unsigned pending_unkey_ack_target = 0;
    bool fault_latched_off = false;

    while (true) {
        uint32_t t_ms = now_ms();

        /* 1. Sync link/session/heartbeat state and evaluate TX safety watchdog */
        bool link = atomic_load_explicit(&g_link_up_atomic, memory_order_acquire);
        bool sess = atomic_load_explicit(&g_session_active_atomic, memory_order_acquire);
        unsigned hb_seq = atomic_load_explicit(&g_hb_seq_atomic, memory_order_acquire);
        unsigned unkey_req_seq = atomic_load_explicit(&g_force_unkey_req_seq, memory_order_acquire);
        unsigned ack_seq = atomic_load_explicit(&g_force_unkey_ack_seq, memory_order_relaxed);

        tx_watchdog_set_link(&g_tx_wdg, link);
        if (sess != g_tx_wdg.session_active) {
            tx_watchdog_set_session(&g_tx_wdg, sess, t_ms);
        }
        if (hb_seq != last_hb_seq) {
            last_hb_seq = hb_seq;
            tx_watchdog_heartbeat(&g_tx_wdg, t_ms);
        }

        /* Handle urgent unkey requests from Core 0 (disconnect, CLI save/reboot, full queue).
         * Idle administrative requests drain queued traffic and send fail-safe PTT-OFF without
         * setting fault_latched_off; active TX or existing faults require radio RX confirmation. */
        if (unkey_req_seq != last_unkey_req_seq) {
            bool active_or_faulted = g_tx_wdg.tx_active || fault_latched_off ||
                                     (g_c1_unkey_stage != UNKEY_IDLE);
            last_unkey_req_seq = unkey_req_seq;
            pending_unkey_ack_target = unkey_req_seq;
            if (active_or_faulted) {
                fault_latched_off = true;
            }
            core1_force_emergency_unkey(t_ms, false, active_or_faulted);
        }

        tx_unkey_reason_t trip = tx_watchdog_evaluate(&g_tx_wdg, t_ms);
        if (trip != TX_UNKEY_NONE) {
            fault_latched_off = true;
            core1_force_emergency_unkey(t_ms, true, true);
        }

        /* 2. Drain network TX audio frames into jitter buffer */
        audio_frame_t net_tx_frame;
        while (spsc_ring_pop(&g_q_aud_net_to_tx, &net_tx_frame)) {
            hdx_audio_push_net_tx(&g_hdx, net_tx_frame.samples, net_tx_frame.count);
        }

        /* 3. Process 20 ms I2S DMA frame */
        if (i2s_rp2040_poll_frame(&g_i2s, adc_buf, dac_buf)) {
            audio_frame_t net_rx_frame;
            if (hdx_audio_process_frame(&g_hdx, adc_buf, dac_buf, &net_rx_frame)) {
                (void)spsc_ring_push(&g_q_aud_rx_to_net, &net_rx_frame);
            }
        }

        /* 4. Service single-wire CI-V bus (receives radio replies & dispatches urgent frames) */
        civ_bus_poll(&g_civ_bus, t_ms);

        /* 5. Process radio-observed PTT replies AFTER poll and BEFORE unkey ack / dequeue */
        if (g_c1_obs_ptt_valid) {
            bool obs_on = g_c1_obs_ptt_on;
            g_c1_obs_ptt_valid = false;
            if (obs_on) {
                if (fault_latched_off ||
                    g_c1_unkey_stage != UNKEY_IDLE ||
                    pending_unkey_ack_target != ack_seq ||
                    !tx_watchdog_request_tx(&g_tx_wdg, true, t_ms)) {
                    fault_latched_off = true;
                    core1_force_emergency_unkey(t_ms, true, true);
                } else {
                    set_hw_ptt(true);
                    hdx_audio_set_tx(&g_hdx, true);
                    atomic_store_explicit(&g_tx_actual_atomic, true, memory_order_release);
                }
            } else {
                /* Unambiguous 1C 00 00 RX status from our radio */
                if (g_c1_unkey_stage == UNKEY_QUERYING_PTT &&
                    civ_bus_urgent_status(&g_civ_bus) == CIV_URGENT_SUCCEEDED) {
                    g_c1_unkey_rx_confirmed = true;
                }
                if (g_c1_unkey_stage == UNKEY_IDLE &&
                    pending_unkey_ack_target == ack_seq &&
                    unkey_req_seq == last_unkey_req_seq) {
                    fault_latched_off = false;
                }
                (void)tx_watchdog_request_tx(&g_tx_wdg, false, t_ms);
                set_hw_ptt(false);
                hdx_audio_set_tx(&g_hdx, false);
                atomic_store_explicit(&g_tx_actual_atomic, false, memory_order_release);
            }
        }

        /* 6. Advance unkey confirmation state machine (Set PTT OFF -> Read PTT -> RX reply) */
        if (g_c1_unkey_stage == UNKEY_SENDING_OFF) {
            civ_urgent_status_t ustat = civ_bus_urgent_status(&g_civ_bus);
            if (ustat == CIV_URGENT_FAILED) {
                core1_begin_unkey_sequence(t_ms, g_c1_unkey_confirm_needed);
            } else if (ustat == CIV_URGENT_SUCCEEDED) {
                if (!g_c1_unkey_confirm_needed) {
                    g_c1_unkey_stage = UNKEY_IDLE;
                } else {
                    /* Send explicit 1C 00 Read PTT to confirm radio is actually in RX */
                    g_c1_unkey_stage = UNKEY_QUERYING_PTT;
                    g_c1_unkey_rx_confirmed = false;
                    g_c1_unkey_last_sent_ms = t_ms;
                    civ_frame_t read_ptt;
                    ic9100_build_read_ptt(&read_ptt, g_active_radio_addr, g_active_ctrl_addr);
                    (void)civ_bus_send_urgent(&g_civ_bus, &read_ptt, 2u, t_ms);
                }
            }
        } else if (g_c1_unkey_stage == UNKEY_QUERYING_PTT) {
            civ_urgent_status_t ustat = civ_bus_urgent_status(&g_civ_bus);
            if (g_c1_unkey_rx_confirmed) {
                g_c1_unkey_stage = UNKEY_IDLE;
                g_c1_unkey_confirm_needed = false;
                g_c1_unkey_rx_confirmed = false;
                fault_latched_off = false;
            } else if (ustat == CIV_URGENT_FAILED) {
                g_c1_unkey_last_sent_ms = t_ms;
                civ_frame_t read_ptt;
                ic9100_build_read_ptt(&read_ptt, g_active_radio_addr, g_active_ctrl_addr);
                (void)civ_bus_send_urgent(&g_civ_bus, &read_ptt, 2u, t_ms);
            } else if (ustat == CIV_URGENT_SUCCEEDED && (t_ms - g_c1_unkey_last_sent_ms) >= 120u) {
                /* No 1C 00 00 RX confirmation received within 120 ms -> re-send PTT OFF */
                core1_begin_unkey_sequence(t_ms, true);
            }
        }

        /* 7. Acknowledge Core 0 unkey request ONLY after observed-PTT & unkey confirmation settle */
        if (pending_unkey_ack_target != ack_seq &&
            g_c1_unkey_stage == UNKEY_IDLE &&
            !civ_bus_is_busy(&g_civ_bus) &&
            !g_tx_wdg.tx_active) {
            ack_seq = pending_unkey_ack_target;
            atomic_store_explicit(&g_force_unkey_ack_seq, ack_seq, memory_order_release);
        }

        /* 8. Forward normal queued CI-V commands only when bus is idle and unkey settled */
        if (!civ_bus_is_busy(&g_civ_bus) &&
            g_c1_unkey_stage == UNKEY_IDLE &&
            pending_unkey_ack_target == ack_seq) {
            civ_tx_item_t tx_item;
            if (spsc_ring_pop(&g_q_civ_to_radio, &tx_item)) {
                bool ptt_on = false;
                bool targets_our_radio = (tx_item.frame.to == g_active_radio_addr ||
                                          tx_item.frame.to == CIV_ADDR_BROADCAST);
                if (targets_our_radio && ic9100_decode_ptt(&tx_item.frame, &ptt_on)) {
                    if (ptt_on) {
                        /* Authoritative TX gate: never forward CI-V PTT-ON if latched off or denied */
                        if (fault_latched_off || !tx_watchdog_request_tx(&g_tx_wdg, true, t_ms)) {
                            fault_latched_off = true;
                            core1_force_emergency_unkey(t_ms, true, true);
                        } else {
                            set_hw_ptt(true);
                            hdx_audio_set_tx(&g_hdx, true);
                            atomic_store_explicit(&g_tx_actual_atomic, true, memory_order_release);
                            civ_bus_send_frame(&g_civ_bus, &tx_item.frame, tx_item.preambles, t_ms);
                        }
                    } else {
                        (void)tx_watchdog_request_tx(&g_tx_wdg, false, t_ms);
                        set_hw_ptt(false);
                        hdx_audio_set_tx(&g_hdx, false);
                        atomic_store_explicit(&g_tx_actual_atomic, false, memory_order_release);
                        /* Normal PTT-OFF also requires radio 1C 00 00 RX confirmation */
                        core1_begin_unkey_sequence(t_ms, true);
                    }
                } else {
                    civ_bus_send_frame(&g_civ_bus, &tx_item.frame, tx_item.preambles, t_ms);
                }
            }
        }
    }
}

/* ============================================================================
 * Core 0: Network Callbacks, CLI & Main Loop
 * ============================================================================ */

static bool core0_request_safe_unkey_and_wait(uint32_t max_wait_ms) {
    g_radio_state.tx_active = false;
    unsigned target_seq = atomic_fetch_add_explicit(&g_force_unkey_req_seq, 1u, memory_order_acq_rel) + 1u;

    uint32_t start = now_ms();
    while ((now_ms() - start) < max_wait_ms) {
        watchdog_update();
        unsigned ack = atomic_load_explicit(&g_force_unkey_ack_seq, memory_order_acquire);
        bool tx_now = atomic_load_explicit(&g_tx_actual_atomic, memory_order_acquire);
        if (ack == target_seq && !tx_now) {
            return true;
        }
        sleep_ms(1);
    }
    return false;
}

static bool core0_queue_civ_to_radio(const civ_frame_t *frame, uint8_t preambles) {
    civ_tx_item_t item = { .frame = *frame, .preambles = preambles };
    if (!spsc_ring_push(&g_q_civ_to_radio, &item)) {
        /* If an unkey command for our radio arrived while the queue is full, never drop it */
        bool tx_on = false;
        bool targets_our_radio = (frame->to == g_active_radio_addr || frame->to == CIV_ADDR_BROADCAST);
        if (targets_our_radio && ic9100_decode_ptt(frame, &tx_on) && !tx_on) {
            g_radio_state.tx_active = false;
            atomic_fetch_add_explicit(&g_force_unkey_req_seq, 1u, memory_order_release);
            return true;
        }
        return false;
    }

    if (frame->to == g_active_radio_addr || frame->to == CIV_ADDR_BROADCAST) {
        ic9100_state_apply_frame(&g_radio_state, frame, NULL);
    }
    return true;
}

static void core0_on_civ_from_net(void *ctx, const uint8_t *raw_civ, size_t len) {
    (void)ctx;
    for (size_t i = 0; i < len; ++i) {
        civ_frame_t f;
        if (civ_parser_feed(&g_net_civ_parser, raw_civ[i], &f) == CIV_PARSE_FRAME_READY) {
            uint8_t pre = 2u;
            if (f.cmd == IC9100_CMD_POWER && f.data_len >= 1u && f.data[0] == 0x01u) {
                pre = ic9100_power_on_preamble_count(g_cfg.civ_baud);
            }
            core0_queue_civ_to_radio(&f, pre);
        }
    }
}

static void core0_on_audio_from_net(void *ctx, const int16_t *pcm16, size_t sample_count) {
    (void)ctx;
    audio_frame_t f;
    size_t n = sample_count > AUDIO_FRAME_SAMPLES ? AUDIO_FRAME_SAMPLES : sample_count;
    memcpy(f.samples, pcm16, n * sizeof(int16_t));
    if (n < AUDIO_FRAME_SAMPLES) {
        memset(&f.samples[n], 0, (AUDIO_FRAME_SAMPLES - n) * sizeof(int16_t));
    }
    f.count = AUDIO_FRAME_SAMPLES;
    (void)spsc_ring_push(&g_q_aud_net_to_tx, &f);
}

static void core0_on_session_change(void *ctx, bool connected) {
    (void)ctx;
    atomic_store_explicit(&g_session_active_atomic, connected, memory_order_release);
    if (!connected) {
        g_radio_state.tx_active = false;
        atomic_fetch_add_explicit(&g_force_unkey_req_seq, 1u, memory_order_release);
    }
}

/* CLI callbacks */
static void cli_print_usb(void *ctx, const char *text) {
    (void)ctx;
    fputs(text, stdout);
}

static bool cli_send_civ(void *ctx, const civ_frame_t *frame, uint8_t preambles) {
    (void)ctx;
    return core0_queue_civ_to_radio(frame, preambles);
}

static bool cli_save_cfg(void *ctx, const app_config_t *cfg) {
    (void)ctx;
    /* Wait for HW PTT/DAC shutdown AND completed CI-V unkey before pausing Core 1 for flash */
    if (!core0_request_safe_unkey_and_wait(500u)) {
        return false;
    }
    multicore_lockout_start_blocking();
    gpio_put(RADIO_PIN_PTT_OUT, 0);
    bool ok = app_config_save(cfg);
    multicore_lockout_end_blocking();
    return ok;
}

static void cli_reboot(void *ctx) {
    (void)ctx;
    if (!core0_request_safe_unkey_and_wait(500u)) {
        fputs("ERROR: timed out waiting for CI-V unkey; aborting reboot\r\n", stdout);
        return;
    }
    multicore_lockout_start_blocking();
    gpio_put(RADIO_PIN_PTT_OUT, 0);
    watchdog_reboot(0, 0, 50);
    while (true) {
        tight_loop_contents();
    }
}

int main(void) {
    /* Fail-safe: de-assert hardware PTT immediately on boot */
    gpio_init(RADIO_PIN_PTT_OUT);
    gpio_put(RADIO_PIN_PTT_OUT, 0);
    gpio_set_dir(RADIO_PIN_PTT_OUT, GPIO_OUT);

    gpio_init(RADIO_PIN_SQL_IN);
    gpio_set_dir(RADIO_PIN_SQL_IN, GPIO_IN);
    gpio_pull_up(RADIO_PIN_SQL_IN);

    gpio_init(RADIO_PIN_SEND_IN);
    gpio_set_dir(RADIO_PIN_SEND_IN, GPIO_IN);
    gpio_pull_up(RADIO_PIN_SEND_IN);

    gpio_init(BOARD_PIN_LED);
    gpio_set_dir(BOARD_PIN_LED, GPIO_OUT);

    stdio_init_all();

    app_config_load(&g_cfg);

    /* Latch active CI-V addresses once at boot so Core 0 CLI and Core 1 stay in lockstep
     * until reboot even if 'set civ_addr' is edited for flash persistence. */
    g_active_radio_addr = g_cfg.civ_radio_addr;
    g_active_ctrl_addr = g_cfg.civ_ctrl_addr;

    spsc_ring_init(&g_q_civ_to_radio, g_civ_to_radio_buf, sizeof(civ_tx_item_t), CIV_QUEUE_CAP);
    spsc_ring_init(&g_q_civ_from_radio, g_civ_from_radio_buf, sizeof(civ_frame_t), CIV_QUEUE_CAP);
    spsc_ring_init(&g_q_aud_rx_to_net, g_aud_rx_to_net_buf, sizeof(audio_frame_t), AUDIO_QUEUE_CAP);
    spsc_ring_init(&g_q_aud_net_to_tx, g_aud_net_to_tx_buf, sizeof(audio_frame_t), AUDIO_QUEUE_CAP);

    ic9100_state_init(&g_radio_state, g_active_radio_addr, g_active_ctrl_addr);
    civ_parser_init(&g_net_civ_parser);

    w5500_net_init(&g_net, &g_cfg);

    icom_lan_callbacks_t lan_cb = {
        .udp_send = w5500_net_udp_send,
        .on_civ_rx = core0_on_civ_from_net,
        .on_audio_tx = core0_on_audio_from_net,
        .on_session_change = core0_on_session_change,
        .cb_ctx = &g_net
    };
    icom_lan_server_init(&g_lan, &g_cfg, &lan_cb);

    cli_env_t cli_env = {
        .cfg = &g_cfg,
        .radio_state = &g_radio_state,
        .lan_srv = &g_lan,
        .active_ip = g_net.active_ip,
        .link_up = &g_net.link_up,
        .active_civ_addr = g_active_radio_addr,
        .active_ctrl_addr = g_active_ctrl_addr,
        .print_fn = cli_print_usb,
        .send_civ_fn = cli_send_civ,
        .save_cfg_fn = cli_save_cfg,
        .reboot_fn = cli_reboot,
        .cb_ctx = NULL
    };
    cli_init(&g_cli, &cli_env);

    /* Launch Core 1 for deterministic audio + CI-V PHY + TX safety watchdog */
    multicore_launch_core1(core1_entry);

    /* Enable RP2040 hardware watchdog (4 s) */
    watchdog_enable(4000, true);

    uint32_t last_led_ms = 0;
    bool led_state = false;
    unsigned last_wdg_trip_seq = 0;
    uint32_t last_ctrl_hb_ms = 0;
    uint32_t last_aud_hb_ms = 0;

    while (true) {
        uint32_t t_ms = now_ms();
        watchdog_update();

        /* Sync Core 0 cached PTT state if Core 1 TX watchdog tripped */
        unsigned trip_seq = atomic_load_explicit(&g_wdg_trip_seq_atomic, memory_order_acquire);
        if (trip_seq != last_wdg_trip_seq) {
            last_wdg_trip_seq = trip_seq;
            g_radio_state.tx_active = false;
        }

        /* 1. Poll W5500 Ethernet, DHCP, Icom LAN UDP (50001-50003) & optional raw TCP */
        w5500_net_poll(&g_net, &g_lan, t_ms);
        w5500_net_poll_raw_tcp(&g_net, core0_on_civ_from_net, NULL);
        icom_lan_server_tick(&g_lan, t_ms);

        /* Update atomic link & monotonic heartbeat sequence for Core 1 TX watchdog */
        atomic_store_explicit(&g_link_up_atomic, g_net.link_up, memory_order_release);
        if (g_lan.logged_in) {
            uint32_t ctrl_ms = g_lan.ch[ICOM_CH_CONTROL].last_rx_ms;
            uint32_t aud_ms = g_lan.ch[ICOM_CH_AUDIO].active ? g_lan.ch[ICOM_CH_AUDIO].last_rx_ms : last_aud_hb_ms;
            if (ctrl_ms != last_ctrl_hb_ms || aud_ms != last_aud_hb_ms) {
                last_ctrl_hb_ms = ctrl_ms;
                last_aud_hb_ms = aud_ms;
                atomic_fetch_add_explicit(&g_hb_seq_atomic, 1u, memory_order_release);
            }
        }

        /* 2. Forward CI-V replies/transceive frames from IC-9100 -> UDP 50002 & raw TCP */
        civ_frame_t rx_frame;
        while (spsc_ring_pop(&g_q_civ_from_radio, &rx_frame)) {
            ic9100_state_apply_frame(&g_radio_state, &rx_frame, NULL);
            uint8_t wire[CIV_MAX_WIRE_LEN];
            size_t wlen = civ_frame_encode(&rx_frame, wire, sizeof(wire));
            if (wlen > 0) {
                icom_lan_server_send_civ(&g_lan, wire, wlen);
                w5500_net_send_raw_tcp(&g_net, wire, wlen);
            }
        }

        /* 3. Forward captured RX audio frames from Core 1 -> UDP 50003 */
        audio_frame_t rx_aud;
        while (spsc_ring_pop(&g_q_aud_rx_to_net, &rx_aud)) {
            icom_lan_server_send_rx_audio(&g_lan, rx_aud.samples, rx_aud.count);
        }

        /* 4. Service USB-CDC diagnostics & configuration CLI (non-blocking) */
        int ch = getchar_timeout_us(0);
        while (ch != PICO_ERROR_TIMEOUT) {
            cli_feed_char(&g_cli, (char)ch);
            ch = getchar_timeout_us(0);
        }

        /* 5. Status LED: solid on TX, fast blink when session active, slow blink on link up */
        bool tx_now = atomic_load_explicit(&g_tx_actual_atomic, memory_order_acquire);
        if (tx_now) {
            gpio_put(BOARD_PIN_LED, 1);
        } else {
            uint32_t period = g_lan.logged_in ? 150u : (g_net.link_up ? 500u : 1500u);
            if ((t_ms - last_led_ms) >= period) {
                last_led_ms = t_ms;
                led_state = !led_state;
                gpio_put(BOARD_PIN_LED, led_state ? 1 : 0);
            }
        }
    }
    return 0;
}
