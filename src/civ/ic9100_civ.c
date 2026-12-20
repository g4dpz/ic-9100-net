#include "civ/ic9100_civ.h"

#include <string.h>

static void init_frame(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t cmd) {
    memset(f, 0, sizeof(*f));
    f->to = to;
    f->from = from;
    f->cmd = cmd;
}

void ic9100_state_init(ic9100_state_t *st, uint8_t radio_addr, uint8_t ctrl_addr) {
    if (!st) {
        return;
    }
    memset(st, 0, sizeof(*st));
    st->radio_addr = radio_addr;
    st->ctrl_addr = ctrl_addr;
    st->power_on = true;
    st->band[0].freq_hz = 14200000ULL;
    st->band[0].mode = IC9100_MODE_USB;
    st->band[0].filter = IC9100_FIL_1;
    st->band[1].freq_hz = 145500000ULL;
    st->band[1].mode = IC9100_MODE_FM;
    st->band[1].filter = IC9100_FIL_1;
}

void ic9100_state_apply_frame(ic9100_state_t *st, const civ_frame_t *f, bool *out_ptt_changed) {
    if (out_ptt_changed) {
        *out_ptt_changed = false;
    }
    if (!st || !f) {
        return;
    }

    st->frames_observed++;
    ic9100_band_state_t *b = &st->band[st->active_band & 1u];

    switch (f->cmd) {
    case IC9100_CMD_SEND_FREQ:
    case IC9100_CMD_READ_FREQ:
    case IC9100_CMD_SET_FREQ: {
        uint64_t hz = 0;
        if (ic9100_decode_freq(f, &hz)) {
            b->freq_hz = hz;
        }
        break;
    }

    case IC9100_CMD_SEND_MODE:
    case IC9100_CMD_READ_MODE:
    case IC9100_CMD_SET_MODE: {
        uint8_t mode = 0, fil = IC9100_FIL_1;
        if (ic9100_decode_mode(f, &mode, &fil)) {
            b->mode = mode;
            b->filter = fil;
        }
        break;
    }

    case IC9100_CMD_SELECT_VFO:
        if (f->data_len >= 1u) {
            if (f->data[0] == IC9100_VFO_SELECT_MAIN) {
                st->active_band = 0;
            } else if (f->data[0] == IC9100_VFO_SELECT_SUB) {
                st->active_band = 1;
            } else if (f->data[0] == IC9100_VFO_DUALWATCH_OFF) {
                st->dualwatch_on = false;
            } else if (f->data[0] == IC9100_VFO_DUALWATCH_ON) {
                st->dualwatch_on = true;
            } else if (f->data[0] == IC9100_VFO_ACCESS_SUB_BAND && f->data_len >= 2u) {
                st->active_band = (f->data[1] != 0) ? 1 : 0;
            }
        }
        break;

    case IC9100_CMD_READ_OFFSET:
    case IC9100_CMD_SET_OFFSET:
        if (f->data_len == 3u) {
            uint32_t off = 0;
            if (civ_bcd_decode_offset(f->data, &off)) {
                b->duplex_offset_hz = off;
            }
        }
        break;

    case IC9100_CMD_SPLIT_DUPLEX:
        if (f->data_len >= 1u) {
            if (f->data[0] == IC9100_SPLIT_OFF) {
                st->split_on = false;
            } else if (f->data[0] == IC9100_SPLIT_ON) {
                st->split_on = true;
            } else if (f->data[0] == IC9100_DUP_SIMPLEX ||
                       f->data[0] == IC9100_DUP_MINUS ||
                       f->data[0] == IC9100_DUP_PLUS) {
                b->duplex_dir = f->data[0];
            }
        }
        break;

    case IC9100_CMD_TUNING_STEP:
        if (f->data_len >= 1u) {
            st->tuning_step = f->data[0];
        }
        break;

    case IC9100_CMD_ATTENUATOR:
        if (f->data_len >= 1u) {
            st->attenuator = f->data[0];
        }
        break;

    case IC9100_CMD_ANTENNA:
        if (f->data_len >= 1u) {
            st->antenna = f->data[0];
            if (f->data_len >= 2u) {
                st->rx_ant = f->data[1];
            }
        }
        break;

    case IC9100_CMD_LEVEL: {
        ic9100_level_t sub;
        uint16_t val = 0;
        if (ic9100_decode_level(f, &sub, &val) && (uint8_t)sub < 32u) {
            st->levels[(uint8_t)sub] = val;
        }
        break;
    }

    case IC9100_CMD_METER: {
        ic9100_meter_t sub;
        uint16_t val = 0;
        if (ic9100_decode_meter(f, &sub, &val)) {
            switch (sub) {
            case IC9100_MTR_NOISE_SQL:
            case IC9100_MTR_VAR_SQL:
                st->squelch_open = (val != 0);
                break;
            case IC9100_MTR_S_METER: st->s_meter = val; break;
            case IC9100_MTR_PO:      st->po_meter = val; break;
            case IC9100_MTR_SWR:     st->swr_meter = val; break;
            case IC9100_MTR_ALC:     st->alc_meter = val; break;
            case IC9100_MTR_COMP:    st->comp_meter = val; break;
            case IC9100_MTR_VD:      st->vd_meter = val; break;
            case IC9100_MTR_ID:      st->id_meter = val; break;
            default: break;
            }
        }
        break;
    }

    case IC9100_CMD_FUNC: {
        ic9100_func_t sub;
        uint8_t val = 0;
        if (ic9100_decode_func(f, &sub, &val) && (uint8_t)sub < 96u) {
            st->funcs[(uint8_t)sub] = val;
            if (sub == IC9100_FUNC_SATELLITE_MODE) {
                st->satellite_mode = (val != 0);
            }
        }
        break;
    }

    case IC9100_CMD_POWER:
        if (f->data_len >= 1u) {
            st->power_on = (f->data[0] != 0);
        }
        break;

    case IC9100_CMD_EXT:
        if (f->data_len >= 3u && f->data[0] == IC9100_EXT_DATA_MODE) {
            b->data_mode = f->data[1];
            b->data_filter = f->data[2];
        }
        break;

    case IC9100_CMD_TONE: {
        ic9100_tone_t which;
        uint16_t tenths = 0;
        if (ic9100_decode_tone(f, &which, &tenths)) {
            if (which == IC9100_TONE_REPEATER) {
                b->tone_tenths_hz = tenths;
            } else if (which == IC9100_TONE_TSQL) {
                b->tsql_tenths_hz = tenths;
            }
        } else {
            uint8_t ti = 0, ri = 0;
            uint16_t code = 0;
            if (ic9100_decode_dtcs(f, &ti, &ri, &code)) {
                b->dtcs_tx_inv = ti;
                b->dtcs_rx_inv = ri;
                b->dtcs_code = code;
            }
        }
        break;
    }

    case IC9100_CMD_TX_CTRL: {
        bool tx_on = false;
        if (ic9100_decode_ptt(f, &tx_on)) {
            if (st->tx_active != tx_on) {
                st->tx_active = tx_on;
                if (out_ptt_changed) {
                    *out_ptt_changed = true;
                }
            }
        } else if (f->data_len >= 2u && f->data[0] == IC9100_TX_ATU) {
            st->atu_state = f->data[1];
        }
        break;
    }

    default:
        break;
    }
}

/* ============================================================================
 * Command Builders
 * ============================================================================ */

void ic9100_build_read_freq(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_READ_FREQ);
}

bool ic9100_build_set_freq(civ_frame_t *f, uint8_t to, uint8_t from, uint64_t freq_hz) {
    init_frame(f, to, from, IC9100_CMD_SET_FREQ);
    if (!civ_bcd_encode_freq(freq_hz, f->data)) {
        return false;
    }
    f->data_len = 5u;
    return true;
}

void ic9100_build_read_band_edge(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_READ_BAND_EDGE);
}

void ic9100_build_read_tx_band_edge(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_TX_BAND_EDGE);
}

void ic9100_build_read_mode(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_READ_MODE);
}

void ic9100_build_set_mode(civ_frame_t *f, uint8_t to, uint8_t from,
                           ic9100_mode_t mode, ic9100_filter_t filter) {
    init_frame(f, to, from, IC9100_CMD_SET_MODE);
    f->data[0] = (uint8_t)mode;
    f->data[1] = (uint8_t)filter;
    f->data_len = 2u;
}

void ic9100_build_vfo_op(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_vfo_op_t op) {
    init_frame(f, to, from, IC9100_CMD_SELECT_VFO);
    f->data[0] = (uint8_t)op;
    f->data_len = 1u;
}

void ic9100_build_vfo_access_band(civ_frame_t *f, uint8_t to, uint8_t from, bool sub_band) {
    init_frame(f, to, from, IC9100_CMD_SELECT_VFO);
    f->data[0] = IC9100_VFO_ACCESS_SUB_BAND;
    f->data[1] = sub_band ? 0x01u : 0x00u;
    f->data_len = 2u;
}

bool ic9100_build_select_memory(civ_frame_t *f, uint8_t to, uint8_t from, uint16_t channel_num) {
    init_frame(f, to, from, IC9100_CMD_SELECT_MEM);
    if (channel_num == 0 || channel_num > 109u) {
        return false;
    }
    if (!civ_bcd_encode_u16(channel_num, f->data)) {
        return false;
    }
    f->data_len = 2u;
    return true;
}

void ic9100_build_mem_write(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_MEM_WRITE);
}

void ic9100_build_mem_to_vfo(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_MEM_TO_VFO);
}

void ic9100_build_mem_clear(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_MEM_CLEAR);
}

void ic9100_build_read_offset(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_READ_OFFSET);
}

bool ic9100_build_set_offset(civ_frame_t *f, uint8_t to, uint8_t from, uint32_t offset_hz) {
    init_frame(f, to, from, IC9100_CMD_SET_OFFSET);
    if (!civ_bcd_encode_offset(offset_hz, f->data)) {
        return false;
    }
    f->data_len = 3u;
    return true;
}

void ic9100_build_split_duplex(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_split_duplex_t op) {
    init_frame(f, to, from, IC9100_CMD_SPLIT_DUPLEX);
    f->data[0] = (uint8_t)op;
    f->data_len = 1u;
}

void ic9100_build_scan(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_scan_op_t op) {
    init_frame(f, to, from, IC9100_CMD_SCAN);
    f->data[0] = (uint8_t)op;
    f->data_len = 1u;
}

void ic9100_build_read_tuning_step(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_TUNING_STEP);
}

void ic9100_build_set_tuning_step(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t step_code) {
    init_frame(f, to, from, IC9100_CMD_TUNING_STEP);
    f->data[0] = step_code;
    f->data_len = 1u;
}

void ic9100_build_read_attenuator(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_ATTENUATOR);
}

void ic9100_build_set_attenuator(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t att_code) {
    init_frame(f, to, from, IC9100_CMD_ATTENUATOR);
    f->data[0] = att_code;
    f->data_len = 1u;
}

void ic9100_build_read_antenna(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_ANTENNA);
}

void ic9100_build_set_antenna(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t ant_num, uint8_t rx_ant) {
    init_frame(f, to, from, IC9100_CMD_ANTENNA);
    f->data[0] = ant_num;
    f->data[1] = rx_ant;
    f->data_len = 2u;
}

void ic9100_build_speech(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_speech_t what) {
    init_frame(f, to, from, IC9100_CMD_SPEECH);
    f->data[0] = (uint8_t)what;
    f->data_len = 1u;
}

void ic9100_build_read_level(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_level_t level) {
    init_frame(f, to, from, IC9100_CMD_LEVEL);
    f->data[0] = (uint8_t)level;
    f->data_len = 1u;
}

bool ic9100_build_set_level(civ_frame_t *f, uint8_t to, uint8_t from,
                            ic9100_level_t level, uint16_t value_0_255) {
    if (value_0_255 > 255u) {
        return false;
    }
    init_frame(f, to, from, IC9100_CMD_LEVEL);
    f->data[0] = (uint8_t)level;
    if (!civ_bcd_encode_u16(value_0_255, &f->data[1])) {
        return false;
    }
    f->data_len = 3u;
    return true;
}

void ic9100_build_read_meter(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_meter_t meter) {
    init_frame(f, to, from, IC9100_CMD_METER);
    f->data[0] = (uint8_t)meter;
    f->data_len = 1u;
}

void ic9100_build_read_func(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_func_t func) {
    init_frame(f, to, from, IC9100_CMD_FUNC);
    f->data[0] = (uint8_t)func;
    f->data_len = 1u;
}

void ic9100_build_set_func(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_func_t func, uint8_t value) {
    init_frame(f, to, from, IC9100_CMD_FUNC);
    f->data[0] = (uint8_t)func;
    f->data[1] = value;
    f->data_len = 2u;
}

bool ic9100_build_send_cw(civ_frame_t *f, uint8_t to, uint8_t from, const char *text) {
    if (!text) {
        return false;
    }
    size_t len = strlen(text);
    if (len == 0 || len > 30u) {
        return false;
    }
    init_frame(f, to, from, IC9100_CMD_SEND_CW);
    memcpy(f->data, text, len);
    f->data_len = (uint8_t)len;
    return true;
}

void ic9100_build_abort_cw(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_SEND_CW);
    f->data[0] = 0xFFu;
    f->data_len = 1u;
}

void ic9100_build_power(civ_frame_t *f, uint8_t to, uint8_t from, bool power_on) {
    init_frame(f, to, from, IC9100_CMD_POWER);
    f->data[0] = power_on ? 0x01u : 0x00u;
    f->data_len = 1u;
}

void ic9100_build_read_id(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_READ_ID);
    f->data[0] = 0x00u;
    f->data_len = 1u;
}

bool ic9100_build_read_band_stack(civ_frame_t *f, uint8_t to, uint8_t from,
                                  uint8_t band_code, uint8_t reg_code) {
    if (band_code == 0 || band_code > 15u || reg_code == 0 || reg_code > 3u) {
        return false;
    }
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_BAND_STACK;
    if (!civ_bcd_encode_u8(band_code, &f->data[1])) {
        return false;
    }
    f->data[2] = reg_code;
    f->data_len = 3u;
    return true;
}

void ic9100_build_read_if_filter_width(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_IF_FIL_WIDTH;
    f->data_len = 1u;
}

void ic9100_build_set_if_filter_width(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t width_idx) {
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_IF_FIL_WIDTH;
    f->data[1] = width_idx;
    f->data_len = 2u;
}

void ic9100_build_read_agc_time(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_AGC_TIME;
    f->data_len = 1u;
}

void ic9100_build_set_agc_time(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t time_idx) {
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_AGC_TIME;
    f->data[1] = time_idx;
    f->data_len = 2u;
}

void ic9100_build_read_data_mode(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_DATA_MODE;
    f->data_len = 1u;
}

void ic9100_build_set_data_mode(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t data_on, uint8_t filter) {
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_DATA_MODE;
    f->data[1] = data_on ? 0x01u : 0x00u;
    f->data[2] = filter;
    f->data_len = 3u;
}

bool ic9100_build_read_set_mode(civ_frame_t *f, uint8_t to, uint8_t from,
                                uint8_t group_bcd, uint8_t item_bcd) {
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_SET_MODE;
    f->data[1] = group_bcd;
    f->data[2] = item_bcd;
    f->data_len = 3u;
    return true;
}

bool ic9100_build_write_set_mode(civ_frame_t *f, uint8_t to, uint8_t from,
                                 uint8_t group_bcd, uint8_t item_bcd,
                                 const uint8_t *payload, uint8_t payload_len) {
    if (!payload || payload_len == 0 || (size_t)payload_len + 3u > CIV_MAX_DATA_LEN) {
        return false;
    }
    init_frame(f, to, from, IC9100_CMD_EXT);
    f->data[0] = IC9100_EXT_SET_MODE;
    f->data[1] = group_bcd;
    f->data[2] = item_bcd;
    memcpy(&f->data[3], payload, payload_len);
    f->data_len = (uint8_t)(3u + payload_len);
    return true;
}

void ic9100_build_read_tone(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_tone_t which) {
    init_frame(f, to, from, IC9100_CMD_TONE);
    f->data[0] = (uint8_t)which;
    f->data_len = 1u;
}

bool ic9100_build_set_tone(civ_frame_t *f, uint8_t to, uint8_t from,
                           ic9100_tone_t which, uint16_t tenths_hz) {
    if (which != IC9100_TONE_REPEATER && which != IC9100_TONE_TSQL) {
        return false;
    }
    init_frame(f, to, from, IC9100_CMD_TONE);
    f->data[0] = (uint8_t)which;
    if (!civ_bcd_encode_tone(tenths_hz, &f->data[1])) {
        return false;
    }
    f->data_len = 4u;
    return true;
}

bool ic9100_build_set_dtcs(civ_frame_t *f, uint8_t to, uint8_t from,
                           uint8_t tx_inv, uint8_t rx_inv, uint16_t code) {
    init_frame(f, to, from, IC9100_CMD_TONE);
    f->data[0] = IC9100_TONE_DTCS;
    if (!civ_bcd_encode_dtcs(tx_inv, rx_inv, code, &f->data[1])) {
        return false;
    }
    f->data_len = 4u;
    return true;
}

void ic9100_build_read_ptt(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_TX_CTRL);
    f->data[0] = IC9100_TX_PTT;
    f->data_len = 1u;
}

void ic9100_build_set_ptt(civ_frame_t *f, uint8_t to, uint8_t from, bool tx_on) {
    init_frame(f, to, from, IC9100_CMD_TX_CTRL);
    f->data[0] = IC9100_TX_PTT;
    f->data[1] = tx_on ? 0x01u : 0x00u;
    f->data_len = 2u;
}

void ic9100_build_read_atu(civ_frame_t *f, uint8_t to, uint8_t from) {
    init_frame(f, to, from, IC9100_CMD_TX_CTRL);
    f->data[0] = IC9100_TX_ATU;
    f->data_len = 1u;
}

void ic9100_build_set_atu(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_atu_state_t state) {
    init_frame(f, to, from, IC9100_CMD_TX_CTRL);
    f->data[0] = IC9100_TX_ATU;
    f->data[1] = (uint8_t)state;
    f->data_len = 2u;
}

void ic9100_build_set_tx_freq_monitor(civ_frame_t *f, uint8_t to, uint8_t from, bool on) {
    init_frame(f, to, from, IC9100_CMD_TX_CTRL);
    f->data[0] = IC9100_TX_FREQ_MONITOR;
    f->data[1] = on ? 0x01u : 0x00u;
    f->data_len = 2u;
}

/* ============================================================================
 * Typed Response Decoders
 * ============================================================================ */

bool ic9100_decode_freq(const civ_frame_t *f, uint64_t *out_hz) {
    if (!f || !out_hz || f->data_len != 5u) {
        return false;
    }
    if (f->cmd != IC9100_CMD_SEND_FREQ &&
        f->cmd != IC9100_CMD_READ_FREQ &&
        f->cmd != IC9100_CMD_SET_FREQ) {
        return false;
    }
    return civ_bcd_decode_freq(f->data, out_hz);
}

bool ic9100_decode_mode(const civ_frame_t *f, uint8_t *out_mode, uint8_t *out_filter) {
    if (!f || !out_mode || !out_filter || f->data_len < 1u) {
        return false;
    }
    if (f->cmd != IC9100_CMD_SEND_MODE &&
        f->cmd != IC9100_CMD_READ_MODE &&
        f->cmd != IC9100_CMD_SET_MODE) {
        return false;
    }
    *out_mode = f->data[0];
    *out_filter = (f->data_len >= 2u) ? f->data[1] : IC9100_FIL_1;
    return true;
}

bool ic9100_decode_level(const civ_frame_t *f, ic9100_level_t *out_sub, uint16_t *out_val) {
    if (!f || !out_sub || !out_val || f->cmd != IC9100_CMD_LEVEL || f->data_len != 3u) {
        return false;
    }
    uint16_t val = 0;
    if (!civ_bcd_decode_u16(&f->data[1], &val) || val > 255u) {
        return false;
    }
    *out_sub = (ic9100_level_t)f->data[0];
    *out_val = val;
    return true;
}

bool ic9100_decode_meter(const civ_frame_t *f, ic9100_meter_t *out_sub, uint16_t *out_val) {
    if (!f || !out_sub || !out_val || f->cmd != IC9100_CMD_METER || f->data_len < 2u) {
        return false;
    }
    ic9100_meter_t sub = (ic9100_meter_t)f->data[0];
    if (sub == IC9100_MTR_NOISE_SQL || sub == IC9100_MTR_VAR_SQL) {
        if (f->data_len != 2u) {
            return false;
        }
        *out_sub = sub;
        *out_val = f->data[1];
        return true;
    }
    if (f->data_len != 3u) {
        return false;
    }
    uint16_t val = 0;
    if (!civ_bcd_decode_u16(&f->data[1], &val)) {
        return false;
    }
    *out_sub = sub;
    *out_val = val;
    return true;
}

bool ic9100_decode_func(const civ_frame_t *f, ic9100_func_t *out_sub, uint8_t *out_val) {
    if (!f || !out_sub || !out_val || f->cmd != IC9100_CMD_FUNC || f->data_len != 2u) {
        return false;
    }
    *out_sub = (ic9100_func_t)f->data[0];
    *out_val = f->data[1];
    return true;
}

bool ic9100_decode_ptt(const civ_frame_t *f, bool *out_tx_on) {
    if (!f || !out_tx_on || f->cmd != IC9100_CMD_TX_CTRL || f->data_len != 2u) {
        return false;
    }
    if (f->data[0] != IC9100_TX_PTT) {
        return false;
    }
    *out_tx_on = (f->data[1] != 0);
    return true;
}

bool ic9100_decode_tone(const civ_frame_t *f, ic9100_tone_t *out_which, uint16_t *out_tenths_hz) {
    if (!f || !out_which || !out_tenths_hz || f->cmd != IC9100_CMD_TONE || f->data_len != 4u) {
        return false;
    }
    if (f->data[0] != IC9100_TONE_REPEATER && f->data[0] != IC9100_TONE_TSQL) {
        return false;
    }
    uint16_t tenths = 0;
    if (!civ_bcd_decode_tone(&f->data[1], &tenths)) {
        return false;
    }
    *out_which = (ic9100_tone_t)f->data[0];
    *out_tenths_hz = tenths;
    return true;
}

bool ic9100_decode_dtcs(const civ_frame_t *f, uint8_t *tx_inv, uint8_t *rx_inv, uint16_t *code) {
    if (!f || f->cmd != IC9100_CMD_TONE || f->data_len != 4u || f->data[0] != IC9100_TONE_DTCS) {
        return false;
    }
    return civ_bcd_decode_dtcs(&f->data[1], tx_inv, rx_inv, code);
}

uint8_t ic9100_power_on_preamble_count(uint32_t baud) {
    /* Icom specifies ~13ms of 0xFE wake-up bytes before Power-On (18 01). */
    if (baud >= 19200u) return 26u;
    if (baud >= 9600u)  return 14u;
    if (baud >= 4800u)  return 8u;
    return 4u;
}
