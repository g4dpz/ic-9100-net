#include "icom_lan/icom_lan_server.h"
#include "board_config.h"

#include <string.h>

static void store_retx(icom_channel_t *c, uint16_t seq, const uint8_t *pkt, size_t len) {
    if (len > ICOM_RETX_MAX_PKT_LEN) {
        return;
    }
    icom_retx_slot_t *slot = &c->history[seq % ICOM_RETX_SLOTS];
    slot->seq = seq;
    slot->len = (uint16_t)len;
    slot->valid = true;
    memcpy(slot->data, pkt, len);
}

static bool send_packet(icom_lan_server_t *srv, icom_channel_id_t ch_id,
                        const uint8_t *pkt, size_t len, bool save_for_retx) {
    icom_channel_t *c = &srv->ch[ch_id];
    if (!srv->cb.udp_send || !c->active) {
        return false;
    }
    if (save_for_retx && len >= ICOM_HDR_SIZE) {
        uint16_t seq = icom_rd_u16_le(&pkt[6]);
        store_retx(c, seq, pkt, len);
    }
    bool ok = srv->cb.udp_send(srv->cb.cb_ctx, ch_id, &c->peer, pkt, len);
    if (ok) {
        if (ch_id == ICOM_CH_CONTROL) srv->stats.ctrl_tx++;
        else if (ch_id == ICOM_CH_CIV) srv->stats.civ_tx++;
        else srv->stats.audio_tx++;
    }
    return ok;
}

static void handle_retransmit_req(icom_lan_server_t *srv, icom_channel_id_t ch_id,
                                  const uint8_t *data, size_t len) {
    icom_channel_t *c = &srv->ch[ch_id];
    if (len == ICOM_PKT_CONTROL_SIZE) {
        uint16_t req_seq = icom_rd_u16_le(&data[6]);
        icom_retx_slot_t *slot = &c->history[req_seq % ICOM_RETX_SLOTS];
        if (slot->valid && slot->seq == req_seq) {
            send_packet(srv, ch_id, slot->data, slot->len, false);
            srv->stats.retx_served++;
        }
    } else if (len >= ICOM_PKT_RETRANSMIT_SIZE) {
        /* Multi-packet retransmit request: pairs of 16-bit LE sequence numbers at offset 16+ */
        for (size_t off = ICOM_HDR_SIZE; off + 2u <= len; off += 2u) {
            uint16_t req_seq = icom_rd_u16_le(&data[off]);
            icom_retx_slot_t *slot = &c->history[req_seq % ICOM_RETX_SLOTS];
            if (slot->valid && slot->seq == req_seq) {
                send_packet(srv, ch_id, slot->data, slot->len, false);
                srv->stats.retx_served++;
            }
        }
    }
}

static void send_simple_ctrl(icom_lan_server_t *srv, icom_channel_id_t ch_id,
                             icom_pkt_type_t type, uint16_t seq) {
    icom_channel_t *c = &srv->ch[ch_id];
    uint8_t pkt[ICOM_PKT_CONTROL_SIZE];
    memset(pkt, 0, sizeof(pkt));
    icom_hdr_t h = {
        .len = ICOM_PKT_CONTROL_SIZE,
        .type = (uint16_t)type,
        .seq = seq,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    send_packet(srv, ch_id, pkt, sizeof(pkt), false);
}

static void send_ping(icom_lan_server_t *srv, icom_channel_id_t ch_id,
                      bool is_reply, uint16_t seq, uint32_t ping_time) {
    icom_channel_t *c = &srv->ch[ch_id];
    uint8_t pkt[ICOM_PKT_PING_SIZE];
    memset(pkt, 0, sizeof(pkt));
    icom_hdr_t h = {
        .len = ICOM_PKT_PING_SIZE,
        .type = ICOM_TYPE_PING,
        .seq = seq,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    pkt[16] = is_reply ? 0x01u : 0x00u;
    icom_wr_u32_le(&pkt[17], ping_time);
    send_packet(srv, ch_id, pkt, sizeof(pkt), false);
}

static void send_login_response(icom_lan_server_t *srv, uint16_t inner_seq,
                                uint16_t tok_req, uint32_t error_code) {
    icom_channel_t *c = &srv->ch[ICOM_CH_CONTROL];
    uint8_t pkt[ICOM_PKT_LOGIN_RESP_SIZE];
    memset(pkt, 0, sizeof(pkt));

    icom_hdr_t h = {
        .len = sizeof(pkt),
        .type = ICOM_TYPE_DATA,
        .seq = c->tx_seq++,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    icom_wr_u32_be(&pkt[16], (uint32_t)(sizeof(pkt) - ICOM_HDR_SIZE));
    pkt[20] = 0x01u;
    pkt[21] = ICOM_REQ_LOGIN;
    icom_wr_u16_be(&pkt[22], inner_seq);
    icom_wr_u16_le(&pkt[26], tok_req);
    icom_wr_u32_le(&pkt[28], srv->token);
    icom_wr_u32_le(&pkt[48], error_code);
    memcpy(&pkt[64], "FTTH", 4);

    send_packet(srv, ICOM_CH_CONTROL, pkt, sizeof(pkt), true);
}

static void send_token_response(icom_lan_server_t *srv, uint8_t req_type,
                                uint16_t inner_seq, uint32_t response_code) {
    icom_channel_t *c = &srv->ch[ICOM_CH_CONTROL];
    uint8_t pkt[ICOM_PKT_TOKEN_SIZE];
    memset(pkt, 0, sizeof(pkt));

    icom_hdr_t h = {
        .len = sizeof(pkt),
        .type = ICOM_TYPE_DATA,
        .seq = c->tx_seq++,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    icom_wr_u32_be(&pkt[16], (uint32_t)(sizeof(pkt) - ICOM_HDR_SIZE));
    pkt[20] = 0x01u;
    pkt[21] = req_type;
    icom_wr_u16_be(&pkt[22], inner_seq);
    icom_wr_u16_le(&pkt[26], srv->tok_request);
    icom_wr_u32_le(&pkt[28], srv->token);
    icom_wr_u32_le(&pkt[48], response_code);

    send_packet(srv, ICOM_CH_CONTROL, pkt, sizeof(pkt), true);
}

static void send_capabilities(icom_lan_server_t *srv) {
    icom_channel_t *c = &srv->ch[ICOM_CH_CONTROL];
    uint8_t pkt[ICOM_PKT_CAPABILITIES_SIZE];
    memset(pkt, 0, sizeof(pkt));

    icom_hdr_t h = {
        .len = sizeof(pkt),
        .type = ICOM_TYPE_DATA,
        .seq = c->tx_seq++,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    icom_wr_u32_be(&pkt[16], (uint32_t)(sizeof(pkt) - ICOM_HDR_SIZE));
    pkt[20] = 0x01u;
    pkt[21] = 0x02u;
    icom_wr_u16_be(&pkt[22], c->inner_seq++);
    icom_wr_u16_le(&pkt[26], srv->tok_request);
    icom_wr_u32_le(&pkt[28], srv->token);

    /* 1 radio capability record starting at byte 66 */
    icom_wr_u16_be(&pkt[64], 1u);

    /* MAC address placed in last 6 bytes of 16-byte GUID (commoncap = 0x8010 style) */
    pkt[66] = 0x00u; pkt[67] = 0x00u;
    pkt[68] = 0x80u; pkt[69] = 0x10u;
    memcpy(&pkt[76], srv->cfg->mac, 6);

    size_t rname_len = 0;
    while (rname_len < 31u && srv->cfg->radio_name[rname_len] != '\0') {
        rname_len++;
    }
    memcpy(&pkt[82], srv->cfg->radio_name, rname_len);
    memcpy(&pkt[114], "IC-9100 Audio", 13u);
    icom_wr_u16_be(&pkt[146], 0x0001u); /* LAN connection */
    pkt[148] = srv->cfg->civ_radio_addr;
    icom_wr_u32_be(&pkt[149], srv->cfg->audio_sample_rate);
    icom_wr_u32_be(&pkt[153], srv->cfg->audio_sample_rate);
    pkt[157] = 0x01u;
    pkt[158] = 0x01u;
    pkt[159] = 0x01u;
    icom_wr_u32_be(&pkt[160], srv->cfg->civ_baud);
    icom_wr_u16_be(&pkt[164], 0x0001u);
    pkt[166] = 0x01u;

    send_packet(srv, ICOM_CH_CONTROL, pkt, sizeof(pkt), true);
}

static void send_status(icom_lan_server_t *srv, uint16_t inner_seq, bool disconnected) {
    icom_channel_t *c = &srv->ch[ICOM_CH_CONTROL];
    uint8_t pkt[ICOM_PKT_STATUS_SIZE];
    memset(pkt, 0, sizeof(pkt));

    icom_hdr_t h = {
        .len = sizeof(pkt),
        .type = ICOM_TYPE_DATA,
        .seq = c->tx_seq++,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    icom_wr_u32_be(&pkt[16], (uint32_t)(sizeof(pkt) - ICOM_HDR_SIZE));
    pkt[20] = 0x01u;
    pkt[21] = ICOM_REQ_CONNINFO;
    icom_wr_u16_be(&pkt[22], inner_seq);
    icom_wr_u16_le(&pkt[26], srv->tok_request);
    icom_wr_u32_le(&pkt[28], srv->token);
    icom_wr_u32_le(&pkt[48], ICOM_ERR_OK);
    pkt[64] = disconnected ? 0x01u : 0x00u;
    icom_wr_u16_be(&pkt[66], srv->cfg->civ_port);
    icom_wr_u16_be(&pkt[70], srv->cfg->audio_port);

    send_packet(srv, ICOM_CH_CONTROL, pkt, sizeof(pkt), true);
}

static void reset_session(icom_lan_server_t *srv) {
    bool was_logged_in = srv->logged_in;
    for (int i = 0; i < 3; ++i) {
        uint32_t sid = srv->ch[i].server_id;
        memset(&srv->ch[i], 0, sizeof(srv->ch[i]));
        srv->ch[i].server_id = sid;
    }
    srv->logged_in = false;
    srv->civ_stream_open = false;
    srv->rx_audio_enabled = false;
    srv->tx_audio_enabled = false;
    srv->token = 0;
    srv->tok_request = 0;
    srv->audio_send_seq = 0;
    if (was_logged_in && srv->cb.on_session_change) {
        srv->cb.on_session_change(srv->cb.cb_ctx, false);
    }
}

void icom_lan_server_init(icom_lan_server_t *srv, const app_config_t *cfg,
                          const icom_lan_callbacks_t *cb) {
    if (!srv || !cfg) {
        return;
    }
    memset(srv, 0, sizeof(*srv));
    srv->cfg = cfg;
    if (cb) {
        srv->cb = *cb;
    }
    /* Deterministic non-zero server IDs derived from MAC + channel */
    uint32_t base_id = ((uint32_t)cfg->mac[2] << 24) |
                       ((uint32_t)cfg->mac[3] << 16) |
                       ((uint32_t)cfg->mac[4] << 8)  |
                       (uint32_t)cfg->mac[5];
    if (base_id == 0) {
        base_id = 0x91000000u;
    }
    srv->ch[ICOM_CH_CONTROL].server_id = base_id ^ 0x00010001u;
    srv->ch[ICOM_CH_CIV].server_id     = base_id ^ 0x00020002u;
    srv->ch[ICOM_CH_AUDIO].server_id   = base_id ^ 0x00030003u;

    srv->rx_codec = ICOM_CODEC_PCM16_1CH;
    srv->tx_codec = ICOM_CODEC_PCM16_1CH;
    srv->rx_sample_rate = cfg->audio_sample_rate;
    srv->tx_sample_rate = cfg->audio_sample_rate;
}

static void handle_control_data(icom_lan_server_t *srv, const uint8_t *data, size_t len) {
    if (len == ICOM_PKT_LOGIN_SIZE) {
        uint16_t inner_seq = icom_rd_u16_be(&data[22]);
        uint16_t tok_req   = icom_rd_u16_le(&data[26]);
        bool user_ok = icom_verify_passcode(&data[64], srv->cfg->username);
        bool pass_ok = icom_verify_passcode(&data[80], srv->cfg->password);

        if (user_ok && pass_ok) {
            srv->tok_request = tok_req;
            srv->token = 0x91000000u | (uint32_t)(tok_req ^ 0x5A3Cu);
            if (srv->token == 0) {
                srv->token = 0x9100BEEFu;
            }
            memcpy(srv->client_name, &data[96], 16);
            srv->client_name[16] = '\0';
            srv->logged_in = true;
            send_login_response(srv, inner_seq, tok_req, ICOM_ERR_OK);
            send_capabilities(srv);
            if (srv->cb.on_session_change) {
                srv->cb.on_session_change(srv->cb.cb_ctx, true);
            }
        } else {
            srv->stats.auth_failures++;
            srv->token = 0;
            send_login_response(srv, inner_seq, tok_req, ICOM_ERR_AUTH_FAILED);
        }
    } else if (len == ICOM_PKT_TOKEN_SIZE) {
        uint8_t req_type   = data[21];
        uint16_t inner_seq = icom_rd_u16_be(&data[22]);
        uint32_t tok       = icom_rd_u32_le(&data[28]);
        if (srv->logged_in && tok == srv->token) {
            if (req_type == ICOM_REQ_TOKEN_REMOVE) {
                send_token_response(srv, req_type, inner_seq, ICOM_ERR_OK);
                send_status(srv, inner_seq, true);
                reset_session(srv);
            } else {
                /* ACK (0x02) or RENEW (0x05) */
                send_token_response(srv, req_type, inner_seq, ICOM_ERR_OK);
            }
        } else {
            send_token_response(srv, req_type, inner_seq, ICOM_ERR_AUTH_FAILED);
        }
    } else if (len == ICOM_PKT_CONNINFO_SIZE) {
        uint16_t inner_seq = icom_rd_u16_be(&data[22]);
        uint32_t tok       = icom_rd_u32_le(&data[28]);
        if (srv->logged_in && tok == srv->token) {
            srv->rx_audio_enabled = (data[114] != 0);
            srv->tx_audio_enabled = (data[115] != 0);
            uint8_t rxc = data[116];
            uint8_t txc = data[117];
            srv->rx_codec = (rxc == ICOM_CODEC_ULAW_1CH || rxc == ICOM_CODEC_PCM16_1CH)
                            ? rxc : ICOM_CODEC_PCM16_1CH;
            srv->tx_codec = (txc == ICOM_CODEC_ULAW_1CH || txc == ICOM_CODEC_PCM16_1CH)
                            ? txc : ICOM_CODEC_PCM16_1CH;
            uint32_t rxsr = icom_rd_u32_be(&data[118]);
            uint32_t txsr = icom_rd_u32_be(&data[122]);
            if (rxsr == 8000u || rxsr == 16000u) srv->rx_sample_rate = rxsr;
            if (txsr == 8000u || txsr == 16000u) srv->tx_sample_rate = txsr;

            send_status(srv, inner_seq, false);
        }
    }
}

static void handle_civ_data(icom_lan_server_t *srv, const uint8_t *data, size_t len) {
    if (len == ICOM_PKT_OPENCLOSE_SIZE && data[16] == ICOM_CIV_CMD_OPENCLOSE) {
        srv->civ_stream_open = (data[21] == ICOM_CIV_MAGIC_OPEN);
        /* Echo open/close acknowledgement back to client */
        icom_channel_t *c = &srv->ch[ICOM_CH_CIV];
        uint8_t resp[ICOM_PKT_OPENCLOSE_SIZE];
        memcpy(resp, data, sizeof(resp));
        icom_hdr_t h = {
            .len = sizeof(resp),
            .type = ICOM_TYPE_DATA,
            .seq = c->tx_seq++,
            .sentid = c->server_id,
            .rcvdid = c->client_id
        };
        icom_hdr_encode(resp, &h);
        send_packet(srv, ICOM_CH_CIV, resp, sizeof(resp), true);
        return;
    }

    if (len > ICOM_PKT_CIV_HDR_SIZE && data[16] == ICOM_CIV_CMD_DATA) {
        uint16_t civ_len = icom_rd_u16_le(&data[17]);
        if (civ_len > 0 && (size_t)ICOM_PKT_CIV_HDR_SIZE + civ_len <= len) {
            if (srv->cb.on_civ_rx) {
                srv->cb.on_civ_rx(srv->cb.cb_ctx, &data[ICOM_PKT_CIV_HDR_SIZE], civ_len);
            }
        }
    }
}

static void handle_audio_data(icom_lan_server_t *srv, const uint8_t *data, size_t len) {
    if (!srv->logged_in || !srv->tx_audio_enabled || !srv->cb.on_audio_tx) {
        return;
    }
    if (len <= ICOM_PKT_AUDIO_HDR_SIZE) {
        return;
    }
    uint16_t payload_len = icom_rd_u16_be(&data[22]);
    if (payload_len == 0 || (size_t)ICOM_PKT_AUDIO_HDR_SIZE + payload_len > len) {
        return;
    }

    const uint8_t *payload = &data[ICOM_PKT_AUDIO_HDR_SIZE];
    int16_t pcm_buf[AUDIO_FRAME_SAMPLES * 2u];

    if (srv->tx_codec == ICOM_CODEC_ULAW_1CH) {
        size_t samples = payload_len;
        if (samples > (sizeof(pcm_buf) / sizeof(pcm_buf[0]))) {
            samples = sizeof(pcm_buf) / sizeof(pcm_buf[0]);
        }
        for (size_t i = 0; i < samples; ++i) {
            pcm_buf[i] = icom_ulaw_to_pcm16(payload[i]);
        }
        srv->cb.on_audio_tx(srv->cb.cb_ctx, pcm_buf, samples);
    } else {
        /* 16-bit signed little-endian PCM */
        size_t samples = payload_len / 2u;
        if (samples > (sizeof(pcm_buf) / sizeof(pcm_buf[0]))) {
            samples = sizeof(pcm_buf) / sizeof(pcm_buf[0]);
        }
        for (size_t i = 0; i < samples; ++i) {
            pcm_buf[i] = (int16_t)icom_rd_u16_le(&payload[i * 2u]);
        }
        srv->cb.on_audio_tx(srv->cb.cb_ctx, pcm_buf, samples);
    }
}

void icom_lan_server_rx_udp(icom_lan_server_t *srv, icom_channel_id_t ch_id,
                            const icom_endpoint_t *src,
                            const uint8_t *data, size_t len, uint32_t now_ms) {
    if (!srv || !src || !data || ch_id > ICOM_CH_AUDIO) {
        return;
    }

    icom_hdr_t h;
    if (!icom_hdr_decode(data, len, &h) || h.len != len) {
        return;
    }

    if (ch_id == ICOM_CH_CONTROL) srv->stats.ctrl_rx++;
    else if (ch_id == ICOM_CH_CIV) srv->stats.civ_rx++;
    else srv->stats.audio_rx++;

    icom_channel_t *c = &srv->ch[ch_id];

    switch ((icom_pkt_type_t)h.type) {
    case ICOM_TYPE_ARE_YOU_THERE:
        if (ch_id == ICOM_CH_CONTROL && srv->logged_in) {
            /* New control handshake replaces stale/previous session */
            reset_session(srv);
        }
        c->active = true;
        c->ready = false;
        c->peer = *src;
        c->client_id = h.sentid;
        c->tx_seq = 1u;
        c->inner_seq = 0u;
        c->last_rx_ms = now_ms;
        c->last_ping_ms = now_ms;
        send_simple_ctrl(srv, ch_id, ICOM_TYPE_I_AM_HERE, 0u);
        return;

    case ICOM_TYPE_ARE_YOU_READY:
        if (!c->active) {
            c->active = true;
            c->peer = *src;
            c->client_id = h.sentid;
        }
        c->ready = true;
        c->last_rx_ms = now_ms;
        send_simple_ctrl(srv, ch_id, ICOM_TYPE_ARE_YOU_READY, 0u);
        return;

    case ICOM_TYPE_DISCONNECT:
        if (ch_id == ICOM_CH_CONTROL) {
            reset_session(srv);
        } else {
            c->active = false;
            c->ready = false;
            if (ch_id == ICOM_CH_CIV) {
                srv->civ_stream_open = false;
            }
        }
        return;

    case ICOM_TYPE_PING:
        if (len >= ICOM_PKT_PING_SIZE && c->active) {
            c->last_rx_ms = now_ms;
            if (data[16] == 0x00u) {
                uint32_t ping_time = icom_rd_u32_le(&data[17]);
                send_ping(srv, ch_id, true, h.seq, ping_time);
            }
        }
        return;

    case ICOM_TYPE_RETRANSMIT:
        if (c->active) {
            c->last_rx_ms = now_ms;
            handle_retransmit_req(srv, ch_id, data, len);
        }
        return;

    case ICOM_TYPE_DATA:
        if (!c->active) {
            return;
        }
        c->last_rx_ms = now_ms;
        if (len == ICOM_PKT_CONTROL_SIZE) {
            /* Idle keepalive packet */
            return;
        }
        if (ch_id == ICOM_CH_CONTROL) {
            handle_control_data(srv, data, len);
        } else if (ch_id == ICOM_CH_CIV) {
            handle_civ_data(srv, data, len);
        } else if (ch_id == ICOM_CH_AUDIO) {
            handle_audio_data(srv, data, len);
        }
        return;

    default:
        return;
    }
}

void icom_lan_server_tick(icom_lan_server_t *srv, uint32_t now_ms) {
    if (!srv) {
        return;
    }
    icom_channel_t *ctrl = &srv->ch[ICOM_CH_CONTROL];
    if (!ctrl->active) {
        return;
    }

    if ((now_ms - ctrl->last_rx_ms) > ICOM_SESSION_TIMEOUT_MS) {
        reset_session(srv);
        return;
    }

    for (int i = 0; i < 3; ++i) {
        icom_channel_t *c = &srv->ch[i];
        if (c->active && c->ready && (now_ms - c->last_ping_ms) >= ICOM_PING_INTERVAL_MS) {
            c->last_ping_ms = now_ms;
            send_ping(srv, (icom_channel_id_t)i, false, c->tx_seq++, now_ms);
        }
    }
}

bool icom_lan_server_send_civ(icom_lan_server_t *srv, const uint8_t *raw_civ, size_t len) {
    if (!srv || !raw_civ || len == 0 || !srv->logged_in) {
        return false;
    }
    icom_channel_t *c = &srv->ch[ICOM_CH_CIV];
    if (!c->active || !c->ready || !srv->civ_stream_open) {
        return false;
    }
    if (len > ICOM_MAX_UDP_PACKET_SIZE - ICOM_PKT_CIV_HDR_SIZE) {
        return false;
    }

    uint8_t pkt[ICOM_MAX_UDP_PACKET_SIZE];
    memset(pkt, 0, ICOM_PKT_CIV_HDR_SIZE);
    size_t total_len = ICOM_PKT_CIV_HDR_SIZE + len;

    icom_hdr_t h = {
        .len = (uint32_t)total_len,
        .type = ICOM_TYPE_DATA,
        .seq = c->tx_seq++,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    pkt[16] = ICOM_CIV_CMD_DATA;
    icom_wr_u16_le(&pkt[17], (uint16_t)len);
    icom_wr_u16_be(&pkt[19], c->inner_seq++);
    memcpy(&pkt[ICOM_PKT_CIV_HDR_SIZE], raw_civ, len);

    return send_packet(srv, ICOM_CH_CIV, pkt, total_len, true);
}

bool icom_lan_server_send_rx_audio(icom_lan_server_t *srv, const int16_t *pcm16, size_t sample_count) {
    if (!srv || !pcm16 || sample_count == 0 || !srv->logged_in || !srv->rx_audio_enabled) {
        return false;
    }
    icom_channel_t *c = &srv->ch[ICOM_CH_AUDIO];
    if (!c->active || !c->ready) {
        return false;
    }

    uint8_t pkt[ICOM_MAX_UDP_PACKET_SIZE];
    memset(pkt, 0, ICOM_PKT_AUDIO_HDR_SIZE);

    size_t payload_len = 0;
    if (srv->rx_codec == ICOM_CODEC_ULAW_1CH) {
        if (sample_count > sizeof(pkt) - ICOM_PKT_AUDIO_HDR_SIZE) {
            return false;
        }
        for (size_t i = 0; i < sample_count; ++i) {
            pkt[ICOM_PKT_AUDIO_HDR_SIZE + i] = icom_pcm16_to_ulaw(pcm16[i]);
        }
        payload_len = sample_count;
    } else {
        if (sample_count > (sizeof(pkt) - ICOM_PKT_AUDIO_HDR_SIZE) / 2u) {
            return false;
        }
        payload_len = sample_count * 2u;
        for (size_t i = 0; i < sample_count; ++i) {
            icom_wr_u16_le(&pkt[ICOM_PKT_AUDIO_HDR_SIZE + i * 2u], (uint16_t)pcm16[i]);
        }
    }

    size_t total_len = ICOM_PKT_AUDIO_HDR_SIZE + payload_len;
    icom_hdr_t h = {
        .len = (uint32_t)total_len,
        .type = ICOM_TYPE_DATA,
        .seq = c->tx_seq++,
        .sentid = c->server_id,
        .rcvdid = c->client_id
    };
    icom_hdr_encode(pkt, &h);
    icom_wr_u16_le(&pkt[16], 0x0080u);
    icom_wr_u16_be(&pkt[18], srv->audio_send_seq++);
    icom_wr_u16_be(&pkt[22], (uint16_t)payload_len);

    return send_packet(srv, ICOM_CH_AUDIO, pkt, total_len, false);
}

uint32_t icom_lan_server_ms_since_heartbeat(const icom_lan_server_t *srv, uint32_t now_ms) {
    if (!srv || !srv->logged_in || !srv->ch[ICOM_CH_CONTROL].active) {
        return UINT32_MAX;
    }
    uint32_t latest = srv->ch[ICOM_CH_CONTROL].last_rx_ms;
    if (srv->ch[ICOM_CH_AUDIO].active &&
        (int32_t)(srv->ch[ICOM_CH_AUDIO].last_rx_ms - latest) > 0) {
        latest = srv->ch[ICOM_CH_AUDIO].last_rx_ms;
    }
    return now_ms - latest;
}

void icom_lan_server_force_disconnect(icom_lan_server_t *srv) {
    if (srv) {
        reset_session(srv);
    }
}
