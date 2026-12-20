#include "mock_ic9100.h"

#include <string.h>

static void fifo_push(mock_ic9100_t *m, uint8_t b) {
    size_t next = (m->rx_head + 1u) % sizeof(m->rx_fifo);
    if (next != m->rx_tail) {
        m->rx_fifo[m->rx_head] = b;
        m->rx_head = next;
    }
}

static void make_reply(civ_frame_t *r, const civ_frame_t *req, uint8_t cmd) {
    memset(r, 0, sizeof(*r));
    r->to = req->from;
    r->from = req->to;
    r->cmd = cmd;
}

void mock_ic9100_init(mock_ic9100_t *m, uint8_t radio_addr) {
    if (!m) {
        return;
    }
    memset(m, 0, sizeof(*m));
    ic9100_state_init(&m->state, radio_addr, 0xE0u);
    m->state.s_meter = 120u;
    m->state.po_meter = 180u;
    m->state.swr_meter = 20u;
    m->state.alc_meter = 45u;
    m->state.vd_meter = 210u;
    m->state.id_meter = 95u;
    m->state.levels[IC9100_LVL_AF_GAIN] = 128u;
    m->state.levels[IC9100_LVL_RF_POWER] = 128u;
    m->state.levels[IC9100_LVL_SQUELCH] = 32u;
    m->state.band[0].tone_tenths_hz = 885u;
    m->state.band[0].tsql_tenths_hz = 1000u;
    m->state.band[0].dtcs_code = 23u;
    m->state.band[0].duplex_offset_hz = 600000u;
    m->selected_mem = 1u;
    m->if_filter_width = 24u;
    m->agc_time = 6u;
    m->echo_enabled = true;
    civ_parser_init(&m->parser);
}

bool mock_ic9100_handle_frame(mock_ic9100_t *m, const civ_frame_t *req, civ_frame_t *reply) {
    if (!m || !req || !reply) {
        return false;
    }
    if (req->to != m->state.radio_addr && req->to != CIV_ADDR_BROADCAST) {
        return false;
    }

    ic9100_band_state_t *b = &m->state.band[m->state.active_band & 1u];

    switch (req->cmd) {
    case IC9100_CMD_READ_FREQ:
        make_reply(reply, req, IC9100_CMD_READ_FREQ);
        civ_bcd_encode_freq(b->freq_hz, reply->data);
        reply->data_len = 5u;
        return true;

    case IC9100_CMD_SET_FREQ: {
        uint64_t hz = 0;
        if (ic9100_decode_freq(req, &hz)) {
            b->freq_hz = hz;
            make_reply(reply, req, CIV_OK);
        } else {
            make_reply(reply, req, CIV_NG);
        }
        return true;
    }

    case IC9100_CMD_READ_BAND_EDGE:
    case IC9100_CMD_TX_BAND_EDGE:
        make_reply(reply, req, req->cmd);
        civ_bcd_encode_freq(14000000ULL, &reply->data[0]);
        reply->data[5] = 0x2Du; /* '-' separator */
        civ_bcd_encode_freq(14350000ULL, &reply->data[6]);
        reply->data_len = 11u;
        return true;

    case IC9100_CMD_READ_MODE:
        make_reply(reply, req, IC9100_CMD_READ_MODE);
        reply->data[0] = b->mode;
        reply->data[1] = b->filter;
        reply->data_len = 2u;
        return true;

    case IC9100_CMD_SET_MODE:
        if (req->data_len >= 1u) {
            b->mode = req->data[0];
            if (req->data_len >= 2u) {
                b->filter = req->data[1];
            }
            make_reply(reply, req, CIV_OK);
        } else {
            make_reply(reply, req, CIV_NG);
        }
        return true;

    case IC9100_CMD_SELECT_VFO:
        ic9100_state_apply_frame(&m->state, req, NULL);
        make_reply(reply, req, CIV_OK);
        return true;

    case IC9100_CMD_SELECT_MEM: {
        uint16_t ch = 0;
        if (req->data_len == 2u && civ_bcd_decode_u16(req->data, &ch)) {
            m->selected_mem = ch;
            make_reply(reply, req, CIV_OK);
        } else {
            make_reply(reply, req, CIV_NG);
        }
        return true;
    }

    case IC9100_CMD_MEM_WRITE:
    case IC9100_CMD_MEM_TO_VFO:
    case IC9100_CMD_MEM_CLEAR:
    case IC9100_CMD_SCAN:
    case IC9100_CMD_SPEECH:
        make_reply(reply, req, CIV_OK);
        return true;

    case IC9100_CMD_READ_OFFSET:
        make_reply(reply, req, IC9100_CMD_READ_OFFSET);
        civ_bcd_encode_offset(b->duplex_offset_hz, reply->data);
        reply->data_len = 3u;
        return true;

    case IC9100_CMD_SET_OFFSET: {
        uint32_t off = 0;
        if (req->data_len == 3u && civ_bcd_decode_offset(req->data, &off)) {
            b->duplex_offset_hz = off;
            make_reply(reply, req, CIV_OK);
        } else {
            make_reply(reply, req, CIV_NG);
        }
        return true;
    }

    case IC9100_CMD_SPLIT_DUPLEX:
        ic9100_state_apply_frame(&m->state, req, NULL);
        make_reply(reply, req, CIV_OK);
        return true;

    case IC9100_CMD_TUNING_STEP:
        if (req->data_len == 0) {
            make_reply(reply, req, IC9100_CMD_TUNING_STEP);
            reply->data[0] = m->state.tuning_step;
            reply->data_len = 1u;
        } else {
            m->state.tuning_step = req->data[0];
            make_reply(reply, req, CIV_OK);
        }
        return true;

    case IC9100_CMD_ATTENUATOR:
        if (req->data_len == 0) {
            make_reply(reply, req, IC9100_CMD_ATTENUATOR);
            reply->data[0] = m->state.attenuator;
            reply->data_len = 1u;
        } else {
            m->state.attenuator = req->data[0];
            make_reply(reply, req, CIV_OK);
        }
        return true;

    case IC9100_CMD_ANTENNA:
        if (req->data_len == 0) {
            make_reply(reply, req, IC9100_CMD_ANTENNA);
            reply->data[0] = m->state.antenna;
            reply->data[1] = m->state.rx_ant;
            reply->data_len = 2u;
        } else {
            m->state.antenna = req->data[0];
            if (req->data_len >= 2u) {
                m->state.rx_ant = req->data[1];
            }
            make_reply(reply, req, CIV_OK);
        }
        return true;

    case IC9100_CMD_LEVEL:
        if (req->data_len == 1u && req->data[0] < 32u) {
            make_reply(reply, req, IC9100_CMD_LEVEL);
            reply->data[0] = req->data[0];
            civ_bcd_encode_u16(m->state.levels[req->data[0]], &reply->data[1]);
            reply->data_len = 3u;
        } else if (req->data_len == 3u && req->data[0] < 32u) {
            uint16_t val = 0;
            if (civ_bcd_decode_u16(&req->data[1], &val) && val <= 255u) {
                m->state.levels[req->data[0]] = val;
                make_reply(reply, req, CIV_OK);
            } else {
                make_reply(reply, req, CIV_NG);
            }
        } else {
            make_reply(reply, req, CIV_NG);
        }
        return true;

    case IC9100_CMD_METER:
        if (req->data_len == 1u) {
            make_reply(reply, req, IC9100_CMD_METER);
            reply->data[0] = req->data[0];
            uint16_t val = 0;
            bool single_byte = false;
            switch ((ic9100_meter_t)req->data[0]) {
            case IC9100_MTR_NOISE_SQL:
            case IC9100_MTR_VAR_SQL:
                single_byte = true;
                val = m->state.squelch_open ? 1u : 0u;
                break;
            case IC9100_MTR_S_METER: val = m->state.s_meter; break;
            case IC9100_MTR_PO:      val = m->state.tx_active ? m->state.po_meter : 0u; break;
            case IC9100_MTR_SWR:     val = m->state.tx_active ? m->state.swr_meter : 0u; break;
            case IC9100_MTR_ALC:     val = m->state.tx_active ? m->state.alc_meter : 0u; break;
            case IC9100_MTR_COMP:    val = m->state.comp_meter; break;
            case IC9100_MTR_VD:      val = m->state.vd_meter; break;
            case IC9100_MTR_ID:      val = m->state.id_meter; break;
            default:
                make_reply(reply, req, CIV_NG);
                return true;
            }
            if (single_byte) {
                reply->data[1] = (uint8_t)val;
                reply->data_len = 2u;
            } else {
                civ_bcd_encode_u16(val, &reply->data[1]);
                reply->data_len = 3u;
            }
            return true;
        }
        make_reply(reply, req, CIV_NG);
        return true;

    case IC9100_CMD_FUNC:
        if (req->data_len == 1u && req->data[0] < 96u) {
            make_reply(reply, req, IC9100_CMD_FUNC);
            reply->data[0] = req->data[0];
            reply->data[1] = m->state.funcs[req->data[0]];
            reply->data_len = 2u;
        } else if (req->data_len == 2u && req->data[0] < 96u) {
            m->state.funcs[req->data[0]] = req->data[1];
            if (req->data[0] == IC9100_FUNC_SATELLITE_MODE) {
                m->state.satellite_mode = (req->data[1] != 0);
            }
            make_reply(reply, req, CIV_OK);
        } else {
            make_reply(reply, req, CIV_NG);
        }
        return true;

    case IC9100_CMD_SEND_CW:
        if (req->data_len >= 1u && req->data[0] == 0xFFu) {
            m->last_cw_text[0] = '\0';
        } else if (req->data_len <= 30u) {
            memcpy(m->last_cw_text, req->data, req->data_len);
            m->last_cw_text[req->data_len] = '\0';
        }
        make_reply(reply, req, CIV_OK);
        return true;

    case IC9100_CMD_POWER:
        if (req->data_len >= 1u) {
            m->state.power_on = (req->data[0] != 0);
            make_reply(reply, req, CIV_OK);
        } else {
            make_reply(reply, req, CIV_NG);
        }
        return true;

    case IC9100_CMD_READ_ID:
        make_reply(reply, req, IC9100_CMD_READ_ID);
        reply->data[0] = 0x00u;
        reply->data[1] = m->state.radio_addr;
        reply->data_len = 2u;
        return true;

    case IC9100_CMD_EXT:
        if (req->data_len < 1u) {
            make_reply(reply, req, CIV_NG);
            return true;
        }
        if (req->data[0] == IC9100_EXT_IF_FIL_WIDTH) {
            if (req->data_len == 1u) {
                make_reply(reply, req, IC9100_CMD_EXT);
                reply->data[0] = IC9100_EXT_IF_FIL_WIDTH;
                reply->data[1] = m->if_filter_width;
                reply->data_len = 2u;
            } else {
                m->if_filter_width = req->data[1];
                make_reply(reply, req, CIV_OK);
            }
            return true;
        }
        if (req->data[0] == IC9100_EXT_AGC_TIME) {
            if (req->data_len == 1u) {
                make_reply(reply, req, IC9100_CMD_EXT);
                reply->data[0] = IC9100_EXT_AGC_TIME;
                reply->data[1] = m->agc_time;
                reply->data_len = 2u;
            } else {
                m->agc_time = req->data[1];
                make_reply(reply, req, CIV_OK);
            }
            return true;
        }
        if (req->data[0] == IC9100_EXT_DATA_MODE) {
            if (req->data_len == 1u) {
                make_reply(reply, req, IC9100_CMD_EXT);
                reply->data[0] = IC9100_EXT_DATA_MODE;
                reply->data[1] = b->data_mode;
                reply->data[2] = b->data_filter;
                reply->data_len = 3u;
            } else if (req->data_len >= 3u) {
                b->data_mode = req->data[1];
                b->data_filter = req->data[2];
                make_reply(reply, req, CIV_OK);
            }
            return true;
        }
        if (req->data[0] == IC9100_EXT_SET_MODE && req->data_len >= 3u) {
            uint8_t g = req->data[1];
            uint8_t item = req->data[2];
            if (req->data_len == 3u) {
                for (size_t i = 0; i < MOCK_SET_MODE_SLOTS; ++i) {
                    if (m->set_mode[i].used &&
                        m->set_mode[i].group_bcd == g &&
                        m->set_mode[i].item_bcd == item) {
                        make_reply(reply, req, IC9100_CMD_EXT);
                        reply->data[0] = IC9100_EXT_SET_MODE;
                        reply->data[1] = g;
                        reply->data[2] = item;
                        memcpy(&reply->data[3], m->set_mode[i].value, m->set_mode[i].len);
                        reply->data_len = (uint8_t)(3u + m->set_mode[i].len);
                        return true;
                    }
                }
                make_reply(reply, req, IC9100_CMD_EXT);
                reply->data[0] = IC9100_EXT_SET_MODE;
                reply->data[1] = g;
                reply->data[2] = item;
                reply->data[3] = 0x00u;
                reply->data_len = 4u;
                return true;
            } else {
                uint8_t plen = (uint8_t)(req->data_len - 3u);
                if (plen > 16u) plen = 16u;
                int slot = -1;
                for (int i = 0; i < (int)MOCK_SET_MODE_SLOTS; ++i) {
                    if (m->set_mode[i].used &&
                        m->set_mode[i].group_bcd == g &&
                        m->set_mode[i].item_bcd == item) {
                        slot = i;
                        break;
                    }
                    if (!m->set_mode[i].used && slot < 0) {
                        slot = i;
                    }
                }
                if (slot >= 0) {
                    m->set_mode[slot].used = true;
                    m->set_mode[slot].group_bcd = g;
                    m->set_mode[slot].item_bcd = item;
                    m->set_mode[slot].len = plen;
                    memcpy(m->set_mode[slot].value, &req->data[3], plen);
                    make_reply(reply, req, CIV_OK);
                    return true;
                }
            }
        }
        make_reply(reply, req, CIV_OK);
        return true;

    case IC9100_CMD_TONE:
        if (req->data_len == 1u) {
            make_reply(reply, req, IC9100_CMD_TONE);
            reply->data[0] = req->data[0];
            if (req->data[0] == IC9100_TONE_REPEATER) {
                civ_bcd_encode_tone(b->tone_tenths_hz, &reply->data[1]);
                reply->data_len = 4u;
            } else if (req->data[0] == IC9100_TONE_TSQL) {
                civ_bcd_encode_tone(b->tsql_tenths_hz, &reply->data[1]);
                reply->data_len = 4u;
            } else if (req->data[0] == IC9100_TONE_DTCS) {
                civ_bcd_encode_dtcs(b->dtcs_tx_inv, b->dtcs_rx_inv, b->dtcs_code, &reply->data[1]);
                reply->data_len = 4u;
            } else {
                make_reply(reply, req, CIV_NG);
            }
            return true;
        } else if (req->data_len == 4u) {
            ic9100_state_apply_frame(&m->state, req, NULL);
            make_reply(reply, req, CIV_OK);
            return true;
        }
        make_reply(reply, req, CIV_NG);
        return true;

    case IC9100_CMD_TX_CTRL:
        if (req->data_len == 1u && req->data[0] == IC9100_TX_PTT) {
            make_reply(reply, req, IC9100_CMD_TX_CTRL);
            reply->data[0] = IC9100_TX_PTT;
            reply->data[1] = m->state.tx_active ? 0x01u : 0x00u;
            reply->data_len = 2u;
            return true;
        } else if (req->data_len == 2u && req->data[0] == IC9100_TX_PTT) {
            m->state.tx_active = (req->data[1] != 0);
            make_reply(reply, req, CIV_OK);
            return true;
        } else if (req->data_len == 1u && req->data[0] == IC9100_TX_ATU) {
            make_reply(reply, req, IC9100_CMD_TX_CTRL);
            reply->data[0] = IC9100_TX_ATU;
            reply->data[1] = m->state.atu_state;
            reply->data_len = 2u;
            return true;
        } else if (req->data_len == 2u && req->data[0] == IC9100_TX_ATU) {
            m->state.atu_state = req->data[1];
            make_reply(reply, req, CIV_OK);
            return true;
        }
        make_reply(reply, req, CIV_OK);
        return true;

    default:
        make_reply(reply, req, CIV_NG);
        return true;
    }
}

size_t mock_ic9100_phy_write(void *ctx, const uint8_t *data, size_t len) {
    mock_ic9100_t *m = (mock_ic9100_t *)ctx;
    if (!m || !data) {
        return 0;
    }

    if (m->inject_next_collision) {
        m->inject_next_collision = false;
        /* Simulate collision jam byte on the single-wire bus */
        fifo_push(m, CIV_COLLISION_JAM);
        return len;
    }

    for (size_t i = 0; i < len; ++i) {
        if (m->echo_enabled) {
            fifo_push(m, data[i]);
        }
        civ_frame_t req;
        if (civ_parser_feed(&m->parser, data[i], &req) == CIV_PARSE_FRAME_READY) {
            civ_frame_t reply;
            if (mock_ic9100_handle_frame(m, &req, &reply)) {
                uint8_t wire[CIV_MAX_WIRE_LEN];
                size_t wlen = civ_frame_encode(&reply, wire, sizeof(wire));
                for (size_t j = 0; j < wlen; ++j) {
                    fifo_push(m, wire[j]);
                }
            }
        }
    }
    return len;
}

size_t mock_ic9100_phy_read(void *ctx, uint8_t *out, size_t max_len) {
    mock_ic9100_t *m = (mock_ic9100_t *)ctx;
    size_t count = 0;
    while (count < max_len && m->rx_tail != m->rx_head) {
        out[count++] = m->rx_fifo[m->rx_tail];
        m->rx_tail = (m->rx_tail + 1u) % sizeof(m->rx_fifo);
    }
    return count;
}
