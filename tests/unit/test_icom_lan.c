#include "test_framework.h"
#include "civ/civ_frame.h"
#include "civ/ic9100_civ.h"
#include "icom_lan/icom_lan_proto.h"
#include "icom_lan/icom_lan_server.h"
#include "mock_ic9100.h"

typedef struct {
    icom_lan_server_t *srv;
    mock_ic9100_t      radio;

    uint8_t            last_udp[3][ICOM_MAX_UDP_PACKET_SIZE];
    size_t             last_udp_len[3];
    uint32_t           udp_sent_count[3];

    uint8_t            last_civ_from_net[64];
    size_t             last_civ_len;

    int16_t            last_tx_audio[512];
    size_t             last_tx_samples;
    uint32_t           tx_audio_packets;

    bool               session_connected;
    uint32_t           session_events;
} lan_test_env_t;

static bool test_udp_send(void *ctx, icom_channel_id_t ch, const icom_endpoint_t *dst,
                          const uint8_t *data, size_t len) {
    (void)dst;
    lan_test_env_t *e = (lan_test_env_t *)ctx;
    if (len <= ICOM_MAX_UDP_PACKET_SIZE) {
        memcpy(e->last_udp[ch], data, len);
        e->last_udp_len[ch] = len;
    }
    e->udp_sent_count[ch]++;
    return true;
}

static void test_on_civ_rx(void *ctx, const uint8_t *raw, size_t len) {
    lan_test_env_t *e = (lan_test_env_t *)ctx;
    if (len <= sizeof(e->last_civ_from_net)) {
        memcpy(e->last_civ_from_net, raw, len);
        e->last_civ_len = len;
    }
    /* Feed straight to mock IC-9100 and send reply back over UDP 50002 */
    civ_parser_t p;
    civ_parser_init(&p);
    civ_frame_t req;
    for (size_t i = 0; i < len; ++i) {
        if (civ_parser_feed(&p, raw[i], &req) == CIV_PARSE_FRAME_READY) {
            civ_frame_t reply;
            if (mock_ic9100_handle_frame(&e->radio, &req, &reply)) {
                uint8_t wire[CIV_MAX_WIRE_LEN];
                size_t wlen = civ_frame_encode(&reply, wire, sizeof(wire));
                icom_lan_server_send_civ(e->srv, wire, wlen);
            }
        }
    }
}

static void test_on_audio_tx(void *ctx, const int16_t *pcm16, size_t samples) {
    lan_test_env_t *e = (lan_test_env_t *)ctx;
    if (samples <= 512u) {
        memcpy(e->last_tx_audio, pcm16, samples * sizeof(int16_t));
        e->last_tx_samples = samples;
    }
    e->tx_audio_packets++;
}

static void test_on_session(void *ctx, bool connected) {
    lan_test_env_t *e = (lan_test_env_t *)ctx;
    e->session_connected = connected;
    e->session_events++;
}

static void test_passcode_and_ulaw(void) {
    uint8_t enc[16];
    icom_encode_passcode("admin", enc);
    TEST_ASSERT(icom_verify_passcode(enc, "admin"));
    TEST_ASSERT(!icom_verify_passcode(enc, "wrong"));

    /* Check G.711 u-law approximate round-trip across dynamic range */
    const int16_t samples[] = { -20000, -4000, -200, 0, 200, 4000, 20000 };
    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i) {
        uint8_t u = icom_pcm16_to_ulaw(samples[i]);
        int16_t dec = icom_ulaw_to_pcm16(u);
        int diff = (int)dec - (int)samples[i];
        if (diff < 0) diff = -diff;
        int tol = (samples[i] == 0) ? 16 : (abs(samples[i]) / 16 + 32);
        TEST_ASSERT(diff <= tol);
    }
}

static void test_full_wfview_handshake_civ_and_audio(void) {
    app_config_t cfg;
    app_config_set_defaults(&cfg);

    lan_test_env_t env;
    memset(&env, 0, sizeof(env));
    mock_ic9100_init(&env.radio, 0x7Cu);

    icom_lan_server_t srv;
    env.srv = &srv;

    icom_lan_callbacks_t cb = {
        .udp_send = test_udp_send,
        .on_civ_rx = test_on_civ_rx,
        .on_audio_tx = test_on_audio_tx,
        .on_session_change = test_on_session,
        .cb_ctx = &env
    };
    icom_lan_server_init(&srv, &cfg, &cb);

    icom_endpoint_t client = { .ip = {192, 168, 1, 50}, .port = 51001 };
    const uint32_t client_id = 0x12345678u;
    uint32_t now = 1000u;

    /* 1. Are You There -> I Am Here */
    uint8_t pkt[ICOM_MAX_UDP_PACKET_SIZE];
    memset(pkt, 0, sizeof(pkt));
    icom_hdr_t h = { .len = 16, .type = ICOM_TYPE_ARE_YOU_THERE, .seq = 0, .sentid = client_id, .rcvdid = 0 };
    h.len = 15;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, 16, now);
    TEST_ASSERT(!srv.ch[ICOM_CH_CONTROL].active);
    h.len = 17;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, 16, now);
    TEST_ASSERT(!srv.ch[ICOM_CH_CONTROL].active);
    h.len = 16;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, 16, now);

    icom_hdr_t resp_h;
    TEST_ASSERT(icom_hdr_decode(env.last_udp[ICOM_CH_CONTROL], env.last_udp_len[ICOM_CH_CONTROL], &resp_h));
    TEST_ASSERT_EQ(resp_h.type, ICOM_TYPE_I_AM_HERE);
    uint32_t server_id = resp_h.sentid;

    /* 2. Are You Ready -> I Am Ready */
    h.type = ICOM_TYPE_ARE_YOU_READY;
    h.rcvdid = server_id;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, 16, now + 10);
    TEST_ASSERT(icom_hdr_decode(env.last_udp[ICOM_CH_CONTROL], env.last_udp_len[ICOM_CH_CONTROL], &resp_h));
    TEST_ASSERT_EQ(resp_h.type, ICOM_TYPE_ARE_YOU_READY);

    /* 3. Bad Password -> Auth Failure */
    memset(pkt, 0, ICOM_PKT_LOGIN_SIZE);
    h.len = ICOM_PKT_LOGIN_SIZE;
    h.type = ICOM_TYPE_DATA;
    h.seq = 1;
    icom_hdr_encode(pkt, &h);
    icom_wr_u16_be(&pkt[22], 1u);
    icom_wr_u16_le(&pkt[26], 0xABCDu);
    icom_encode_passcode("admin", &pkt[64]);
    icom_encode_passcode("wrongpass", &pkt[80]);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, ICOM_PKT_LOGIN_SIZE, now + 20);
    TEST_ASSERT(!srv.logged_in);
    TEST_ASSERT_EQ(icom_rd_u32_le(&env.last_udp[ICOM_CH_CONTROL][48]), ICOM_ERR_AUTH_FAILED);

    /* 4. Valid Login -> Login OK + Capabilities */
    icom_encode_passcode("ic9100net", &pkt[80]);
    strcpy((char *)&pkt[96], "wfview-mac");
    h.seq = 2;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, ICOM_PKT_LOGIN_SIZE, now + 30);
    TEST_ASSERT(srv.logged_in);
    TEST_ASSERT(env.session_connected);
    /* Last packet sent is capabilities (0xA8) advertising IC-9100 & 0x7C */
    TEST_ASSERT_EQ(env.last_udp_len[ICOM_CH_CONTROL], ICOM_PKT_CAPABILITIES_SIZE);
    TEST_ASSERT_EQ(env.last_udp[ICOM_CH_CONTROL][148], 0x7Cu);
    TEST_ASSERT_EQ(strcmp((const char *)&env.last_udp[ICOM_CH_CONTROL][82], "IC-9100"), 0);

    /* 5. Token ACK (0x40) */
    memset(pkt, 0, ICOM_PKT_TOKEN_SIZE);
    h.len = ICOM_PKT_TOKEN_SIZE;
    h.seq = 3;
    icom_hdr_encode(pkt, &h);
    pkt[20] = 0x01u;
    pkt[21] = ICOM_REQ_TOKEN_ACK;
    icom_wr_u16_be(&pkt[22], 2u);
    icom_wr_u16_le(&pkt[26], srv.tok_request);
    icom_wr_u32_le(&pkt[28], srv.token);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, ICOM_PKT_TOKEN_SIZE, now + 40);
    TEST_ASSERT_EQ(env.last_udp_len[ICOM_CH_CONTROL], ICOM_PKT_TOKEN_SIZE);
    TEST_ASSERT_EQ(icom_rd_u32_le(&env.last_udp[ICOM_CH_CONTROL][48]), ICOM_ERR_OK);

    /* 6. ConnInfo (0x90) -> Status (0x50) */
    memset(pkt, 0, ICOM_PKT_CONNINFO_SIZE);
    h.len = ICOM_PKT_CONNINFO_SIZE;
    h.seq = 4;
    icom_hdr_encode(pkt, &h);
    pkt[20] = 0x01u;
    pkt[21] = ICOM_REQ_CONNINFO;
    icom_wr_u16_be(&pkt[22], 3u);
    icom_wr_u16_le(&pkt[26], srv.tok_request);
    icom_wr_u32_le(&pkt[28], srv.token);
    pkt[114] = 1; /* rxenable */
    pkt[115] = 1; /* txenable */
    pkt[116] = ICOM_CODEC_PCM16_1CH;
    pkt[117] = ICOM_CODEC_PCM16_1CH;
    icom_wr_u32_be(&pkt[118], 16000u);
    icom_wr_u32_be(&pkt[122], 16000u);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, ICOM_PKT_CONNINFO_SIZE, now + 50);
    TEST_ASSERT_EQ(env.last_udp_len[ICOM_CH_CONTROL], ICOM_PKT_STATUS_SIZE);
    TEST_ASSERT_EQ(icom_rd_u16_be(&env.last_udp[ICOM_CH_CONTROL][66]), 50002u);
    TEST_ASSERT_EQ(icom_rd_u16_be(&env.last_udp[ICOM_CH_CONTROL][70]), 50003u);

    /* 7. Open CI-V channel (UDP 50002) and send Set Frequency 14.074 MHz */
    icom_endpoint_t civ_ep = { .ip = {192, 168, 1, 50}, .port = 51002 };
    memset(pkt, 0, 16);
    h.len = 16; h.type = ICOM_TYPE_ARE_YOU_THERE; h.seq = 0; h.sentid = client_id + 1; h.rcvdid = 0;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CIV, &civ_ep, pkt, 16, now + 60);
    h.type = ICOM_TYPE_ARE_YOU_READY; h.rcvdid = srv.ch[ICOM_CH_CIV].server_id;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CIV, &civ_ep, pkt, 16, now + 65);

    memset(pkt, 0, ICOM_PKT_OPENCLOSE_SIZE);
    h.len = ICOM_PKT_OPENCLOSE_SIZE; h.type = ICOM_TYPE_DATA; h.seq = 1;
    icom_hdr_encode(pkt, &h);
    pkt[16] = ICOM_CIV_CMD_OPENCLOSE;
    pkt[21] = ICOM_CIV_MAGIC_OPEN;
    icom_lan_server_rx_udp(&srv, ICOM_CH_CIV, &civ_ep, pkt, ICOM_PKT_OPENCLOSE_SIZE, now + 70);
    TEST_ASSERT(srv.civ_stream_open);
    uint8_t dummy_civ = 0;
    TEST_ASSERT(!icom_lan_server_send_civ(&srv, &dummy_civ, SIZE_MAX));

    civ_frame_t set_f;
    TEST_ASSERT(ic9100_build_set_freq(&set_f, 0x7Cu, 0xE0u, 14074000ULL));
    uint8_t wire[CIV_MAX_WIRE_LEN];
    size_t wlen = civ_frame_encode(&set_f, wire, sizeof(wire));

    memset(pkt, 0, ICOM_PKT_CIV_HDR_SIZE + wlen);
    h.len = (uint32_t)(ICOM_PKT_CIV_HDR_SIZE + wlen); h.type = ICOM_TYPE_DATA; h.seq = 2;
    icom_hdr_encode(pkt, &h);
    pkt[16] = ICOM_CIV_CMD_DATA;
    icom_wr_u16_le(&pkt[17], (uint16_t)wlen);
    memcpy(&pkt[ICOM_PKT_CIV_HDR_SIZE], wire, wlen);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CIV, &civ_ep, pkt, ICOM_PKT_CIV_HDR_SIZE + wlen, now + 80);

    TEST_ASSERT_EQ(env.radio.state.band[0].freq_hz, 14074000ULL);
    /* Mock radio replied with FB (OK) over UDP 50002 */
    TEST_ASSERT_EQ(env.last_udp[ICOM_CH_CIV][16], ICOM_CIV_CMD_DATA);
    TEST_ASSERT_EQ(env.last_udp[ICOM_CH_CIV][ICOM_PKT_CIV_HDR_SIZE + 4], CIV_OK);

    /* 8. Retransmit request on Control channel */
    uint32_t retx_before = srv.stats.retx_served;
    memset(pkt, 0, 16);
    h.len = 16; h.type = ICOM_TYPE_RETRANSMIT; h.seq = 1; h.sentid = client_id; h.rcvdid = server_id;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_CONTROL, &client, pkt, 16, now + 90);
    TEST_ASSERT_EQ(srv.stats.retx_served, retx_before + 1u);

    /* 9. Audio channel (UDP 50003) RX & TX PCM16 streaming */
    icom_endpoint_t aud_ep = { .ip = {192, 168, 1, 50}, .port = 51003 };
    memset(pkt, 0, 16);
    h.len = 16; h.type = ICOM_TYPE_ARE_YOU_THERE; h.seq = 0; h.sentid = client_id + 2; h.rcvdid = 0;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_AUDIO, &aud_ep, pkt, 16, now + 100);
    h.type = ICOM_TYPE_ARE_YOU_READY; h.rcvdid = srv.ch[ICOM_CH_AUDIO].server_id;
    icom_hdr_encode(pkt, &h);
    icom_lan_server_rx_udp(&srv, ICOM_CH_AUDIO, &aud_ep, pkt, 16, now + 105);

    int16_t rx_pcm[320];
    for (int i = 0; i < 320; ++i) rx_pcm[i] = (int16_t)(i * 10 - 1600);
    TEST_ASSERT(!icom_lan_server_send_rx_audio(&srv, rx_pcm, SIZE_MAX / 2u + 1u));
    srv.rx_codec = ICOM_CODEC_ULAW_1CH;
    TEST_ASSERT(!icom_lan_server_send_rx_audio(&srv, rx_pcm, SIZE_MAX));
    srv.rx_codec = ICOM_CODEC_PCM16_1CH;
    TEST_ASSERT(icom_lan_server_send_rx_audio(&srv, rx_pcm, 320));
    TEST_ASSERT_EQ(env.last_udp_len[ICOM_CH_AUDIO], ICOM_PKT_AUDIO_HDR_SIZE + 640u);

    /* Feed that same audio packet back as TX audio from client -> server */
    icom_lan_server_rx_udp(&srv, ICOM_CH_AUDIO, &aud_ep,
                           env.last_udp[ICOM_CH_AUDIO], env.last_udp_len[ICOM_CH_AUDIO], now + 110);
    TEST_ASSERT_EQ(env.tx_audio_packets, 1u);
    TEST_ASSERT_EQ(env.last_tx_samples, 320u);
    TEST_ASSERT_MEM_EQ(env.last_tx_audio, rx_pcm, sizeof(rx_pcm));

    /* 10. Session idle timeout auto-disconnects */
    icom_lan_server_tick(&srv, now + 100 + ICOM_SESSION_TIMEOUT_MS + 100u);
    TEST_ASSERT(!srv.logged_in);
    TEST_ASSERT(!env.session_connected);
}

int main(void) {
    printf("Running Icom LAN UDP protocol unit tests...\n");
    RUN_TEST(test_passcode_and_ulaw);
    RUN_TEST(test_full_wfview_handshake_civ_and_audio);
    TEST_SUMMARY();
}
