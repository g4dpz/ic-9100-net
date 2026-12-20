/*
 * Native Host Simulator for IC-9100 Ethernet Interface (macOS / Linux)
 *
 * Binds real UDP ports 50001 (Control), 50002 (CI-V), and 50003 (Audio)
 * backed by mock_ic9100 + icom_lan_server + half_duplex_audio + tx_watchdog.
 * Point wfview at 127.0.0.1 (user: admin, pass: ic9100net) to test live!
 */

#include "audio/half_duplex_audio.h"
#include "civ/civ_bus.h"
#include "civ/civ_frame.h"
#include "civ/ic9100_civ.h"
#include "config/app_config.h"
#include "icom_lan/icom_lan_server.h"
#include "mock_ic9100.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static volatile sig_atomic_t g_running = 1;

static void on_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

static uint32_t host_now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint32_t)((uint64_t)tv.tv_sec * 1000ULL + (uint64_t)tv.tv_usec / 1000ULL);
}

typedef struct {
    int                 socks[3];
    app_config_t        cfg;
    mock_ic9100_t       radio;
    civ_bus_t           civ_bus;
    civ_parser_t        net_parser;
    icom_lan_server_t   lan;
    half_duplex_audio_t hdx;
    tx_watchdog_t       wdg;
    uint32_t            tone_phase;
} sim_ctx_t;

static int open_udp_socket(uint16_t port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    int reuse = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool sim_udp_send(void *ctx, icom_channel_id_t ch, const icom_endpoint_t *dst,
                         const uint8_t *data, size_t len) {
    sim_ctx_t *s = (sim_ctx_t *)ctx;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    memcpy(&addr.sin_addr.s_addr, dst->ip, 4);
    addr.sin_port = htons(dst->port);
    ssize_t n = sendto(s->socks[ch], data, len, 0, (struct sockaddr *)&addr, sizeof(addr));
    return n == (ssize_t)len;
}

static void sim_on_civ_from_radio(void *ctx, const civ_frame_t *frame) {
    sim_ctx_t *s = (sim_ctx_t *)ctx;
    uint8_t wire[CIV_MAX_WIRE_LEN];
    size_t wlen = civ_frame_encode(frame, wire, sizeof(wire));
    if (wlen > 0) {
        icom_lan_server_send_civ(&s->lan, wire, wlen);
    }
}

static void sim_on_civ_from_net(void *ctx, const uint8_t *raw, size_t len) {
    sim_ctx_t *s = (sim_ctx_t *)ctx;
    uint32_t now = host_now_ms();
    for (size_t i = 0; i < len; ++i) {
        civ_frame_t f;
        if (civ_parser_feed(&s->net_parser, raw[i], &f) == CIV_PARSE_FRAME_READY) {
            bool tx_on = false;
            if (ic9100_decode_ptt(&f, &tx_on)) {
                if (tx_watchdog_request_tx(&s->wdg, tx_on, now)) {
                    hdx_audio_set_tx(&s->hdx, s->wdg.tx_active);
                    printf("[SIM] PTT -> %s\n", s->wdg.tx_active ? "TX" : "RX");
                }
            }
            civ_bus_send_frame(&s->civ_bus, &f, 2u, now);
        }
    }
}

static void sim_on_audio_tx(void *ctx, const int16_t *pcm16, size_t samples) {
    sim_ctx_t *s = (sim_ctx_t *)ctx;
    tx_watchdog_heartbeat(&s->wdg, host_now_ms());
    hdx_audio_push_net_tx(&s->hdx, pcm16, samples);
}

static void sim_on_session(void *ctx, bool connected) {
    sim_ctx_t *s = (sim_ctx_t *)ctx;
    tx_watchdog_set_session(&s->wdg, connected, host_now_ms());
    if (!connected) {
        hdx_audio_set_tx(&s->hdx, false);
    }
    printf("[SIM] Client session %s\n", connected ? "CONNECTED" : "DISCONNECTED");
}

int main(void) {
    signal(SIGINT, on_sigint);

    sim_ctx_t sim;
    memset(&sim, 0, sizeof(sim));
    app_config_set_defaults(&sim.cfg);
    mock_ic9100_init(&sim.radio, sim.cfg.civ_radio_addr);
    civ_parser_init(&sim.net_parser);

    civ_bus_config_t bus_cfg = {
        .write_fn = mock_ic9100_phy_write,
        .read_fn = mock_ic9100_phy_read,
        .phy_ctx = &sim.radio,
        .rx_cb = sim_on_civ_from_radio,
        .rx_ctx = &sim,
        .single_wire_echo = true
    };
    civ_bus_init(&sim.civ_bus, &bus_cfg);

    hdx_audio_init(&sim.hdx, sim.cfg.jitter_target_frames, 256, 256, true);
    tx_watchdog_init(&sim.wdg, sim.cfg.tx_tot_ms, sim.cfg.tx_heartbeat_ms);
    tx_watchdog_set_link(&sim.wdg, true);

    const uint16_t ports[3] = { sim.cfg.ctrl_port, sim.cfg.civ_port, sim.cfg.audio_port };
    for (int i = 0; i < 3; ++i) {
        sim.socks[i] = open_udp_socket(ports[i]);
        if (sim.socks[i] < 0) {
            fprintf(stderr, "Failed to bind UDP port %u: %s\n", ports[i], strerror(errno));
            return 1;
        }
    }

    icom_lan_callbacks_t cb = {
        .udp_send = sim_udp_send,
        .on_civ_rx = sim_on_civ_from_net,
        .on_audio_tx = sim_on_audio_tx,
        .on_session_change = sim_on_session,
        .cb_ctx = &sim
    };
    icom_lan_server_init(&sim.lan, &sim.cfg, &cb);

    printf("IC-9100 Ethernet Simulator listening on UDP %u (Ctrl), %u (CI-V), %u (Audio)\n",
           ports[0], ports[1], ports[2]);
    printf("Credentials: user='%s' pass='%s' | CI-V addr=0x%02X | Ctrl-C to stop.\n",
           sim.cfg.username, sim.cfg.password, sim.cfg.civ_radio_addr);

    uint32_t last_aud_ms = host_now_ms();
    uint8_t buf[ICOM_MAX_UDP_PACKET_SIZE];

    while (g_running) {
        fd_set rfds;
        FD_ZERO(&rfds);
        int maxfd = 0;
        for (int i = 0; i < 3; ++i) {
            FD_SET(sim.socks[i], &rfds);
            if (sim.socks[i] > maxfd) maxfd = sim.socks[i];
        }
        struct timeval tv = { .tv_sec = 0, .tv_usec = 5000 };
        select(maxfd + 1, &rfds, NULL, NULL, &tv);

        uint32_t now = host_now_ms();

        for (int i = 0; i < 3; ++i) {
            if (!FD_ISSET(sim.socks[i], &rfds)) continue;
            struct sockaddr_in from;
            socklen_t flen = sizeof(from);
            ssize_t n = recvfrom(sim.socks[i], buf, sizeof(buf), 0, (struct sockaddr *)&from, &flen);
            if (n > 0) {
                icom_endpoint_t ep;
                memcpy(ep.ip, &from.sin_addr.s_addr, 4);
                ep.port = ntohs(from.sin_port);
                icom_lan_server_rx_udp(&sim.lan, (icom_channel_id_t)i, &ep, buf, (size_t)n, now);
                if (sim.lan.logged_in) {
                    tx_watchdog_heartbeat(&sim.wdg, now);
                }
            }
        }

        civ_bus_poll(&sim.civ_bus, now);
        icom_lan_server_tick(&sim.lan, now);

        tx_unkey_reason_t trip = tx_watchdog_evaluate(&sim.wdg, now);
        if (trip != TX_UNKEY_NONE) {
            printf("[SIM] WATCHDOG UNKEY (%s)\n", tx_unkey_reason_str(trip));
            hdx_audio_set_tx(&sim.hdx, false);
            civ_frame_t unkey;
            ic9100_build_set_ptt(&unkey, sim.cfg.civ_radio_addr, sim.cfg.civ_ctrl_addr, false);
            civ_bus_send_urgent(&sim.civ_bus, &unkey, 2u, now);
        }

        /* Emit a 700 Hz synthetic RX test tone every 20 ms when in RX mode */
        if ((now - last_aud_ms) >= AUDIO_FRAME_MS) {
            last_aud_ms += AUDIO_FRAME_MS;
            int16_t adc[AUDIO_FRAME_SAMPLES];
            int16_t dac[AUDIO_FRAME_SAMPLES];
            for (size_t k = 0; k < AUDIO_FRAME_SAMPLES; ++k) {
                double phase = 2.0 * 3.141592653589793 * 700.0 * (double)(sim.tone_phase++) / 16000.0;
                adc[k] = (int16_t)(sin(phase) * 4000.0);
            }
            audio_frame_t rx_frame;
            if (hdx_audio_process_frame(&sim.hdx, adc, dac, &rx_frame)) {
                icom_lan_server_send_rx_audio(&sim.lan, rx_frame.samples, rx_frame.count);
            }
        }
    }

    for (int i = 0; i < 3; ++i) close(sim.socks[i]);
    printf("Simulator stopped.\n");
    return 0;
}
