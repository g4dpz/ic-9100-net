#ifndef IC9100_CIV_COMMANDS_H
#define IC9100_CIV_COMMANDS_H

#include "civ/civ_frame.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ============================================================================
 * IC-9100 CI-V Command Codes (Default Radio Address: 0x7C)
 * ============================================================================ */
typedef enum {
    IC9100_CMD_SEND_FREQ       = 0x00, /* Unsolicited/transfer operating frequency */
    IC9100_CMD_SEND_MODE       = 0x01, /* Unsolicited/transfer operating mode */
    IC9100_CMD_READ_BAND_EDGE  = 0x02, /* Read band edge frequencies */
    IC9100_CMD_READ_FREQ       = 0x03, /* Read operating frequency */
    IC9100_CMD_READ_MODE       = 0x04, /* Read operating mode & filter */
    IC9100_CMD_SET_FREQ        = 0x05, /* Set operating frequency */
    IC9100_CMD_SET_MODE        = 0x06, /* Set operating mode & filter */
    IC9100_CMD_SELECT_VFO      = 0x07, /* Select VFO / Main-Sub / Dual-Watch */
    IC9100_CMD_SELECT_MEM      = 0x08, /* Select memory / call channel / bank */
    IC9100_CMD_MEM_WRITE       = 0x09, /* Write VFO to memory */
    IC9100_CMD_MEM_TO_VFO      = 0x0A, /* Copy memory to VFO */
    IC9100_CMD_MEM_CLEAR       = 0x0B, /* Clear memory channel */
    IC9100_CMD_READ_OFFSET     = 0x0C, /* Read duplex offset frequency */
    IC9100_CMD_SET_OFFSET      = 0x0D, /* Set duplex offset frequency */
    IC9100_CMD_SCAN            = 0x0E, /* Scan start/stop/resume */
    IC9100_CMD_SPLIT_DUPLEX    = 0x0F, /* Split & duplex mode */
    IC9100_CMD_TUNING_STEP     = 0x10, /* Tuning step */
    IC9100_CMD_ATTENUATOR      = 0x11, /* Attenuator */
    IC9100_CMD_ANTENNA         = 0x12, /* Antenna selection (ANT1/ANT2 + RX ANT) */
    IC9100_CMD_SPEECH          = 0x13, /* Speech synthesizer */
    IC9100_CMD_LEVEL           = 0x14, /* Various levels (0000..0255 BCD) */
    IC9100_CMD_METER           = 0x15, /* Various meters & squelch status */
    IC9100_CMD_FUNC            = 0x16, /* Radio/DSP function switches */
    IC9100_CMD_SEND_CW         = 0x17, /* Send CW message (up to 30 chars) */
    IC9100_CMD_POWER           = 0x18, /* Power OFF (00) / Power ON (01) */
    IC9100_CMD_READ_ID         = 0x19, /* Read transceiver ID (sub 00) */
    IC9100_CMD_EXT             = 0x1A, /* Memory/BandStack/Keyer/IF/AGC/SetMode/Data */
    IC9100_CMD_TONE            = 0x1B, /* Repeater tone / TSQL / DTCS / CSQL */
    IC9100_CMD_TX_CTRL         = 0x1C, /* PTT (00), Antenna Tuner (01), TX Freq Mon (02) */
    IC9100_CMD_TX_BAND_EDGE    = 0x1E, /* Read TX band edge frequencies */
    IC9100_CMD_DSTAR           = 0x1F  /* Optional UT-121 D-STAR DV commands */
} ic9100_cmd_t;

/* Operating Modes (0x01 / 0x04 / 0x06) */
typedef enum {
    IC9100_MODE_LSB    = 0x00,
    IC9100_MODE_USB    = 0x01,
    IC9100_MODE_AM     = 0x02,
    IC9100_MODE_CW     = 0x03,
    IC9100_MODE_RTTY   = 0x04,
    IC9100_MODE_FM     = 0x05,
    IC9100_MODE_CW_R   = 0x07,
    IC9100_MODE_RTTY_R = 0x08,
    IC9100_MODE_DV     = 0x17
} ic9100_mode_t;

typedef enum {
    IC9100_FIL_1 = 0x01,
    IC9100_FIL_2 = 0x02,
    IC9100_FIL_3 = 0x03
} ic9100_filter_t;

/* VFO / Main-Sub / Dual-Watch Subcommands (0x07) */
typedef enum {
    IC9100_VFO_A               = 0x00,
    IC9100_VFO_B               = 0x01,
    IC9100_VFO_EQUALIZE_AB     = 0xA0,
    IC9100_VFO_EXCHANGE_BANDS  = 0xB0,
    IC9100_VFO_EQUALIZE_BANDS  = 0xB1,
    IC9100_VFO_DUALWATCH_OFF   = 0xC0,
    IC9100_VFO_DUALWATCH_ON    = 0xC1,
    IC9100_VFO_SELECT_MAIN     = 0xD0,
    IC9100_VFO_SELECT_SUB      = 0xD1,
    IC9100_VFO_ACCESS_SUB_BAND = 0xD2
} ic9100_vfo_op_t;

/* Split / Duplex Subcommands (0x0F) */
typedef enum {
    IC9100_SPLIT_OFF   = 0x00,
    IC9100_SPLIT_ON    = 0x01,
    IC9100_DUP_SIMPLEX = 0x10,
    IC9100_DUP_MINUS   = 0x11,
    IC9100_DUP_PLUS    = 0x12
} ic9100_split_duplex_t;

/* Scan Subcommands (0x0E) */
typedef enum {
    IC9100_SCAN_STOP            = 0x00,
    IC9100_SCAN_PROG_START      = 0x01,
    IC9100_SCAN_PROG            = 0x02,
    IC9100_SCAN_DELTA_F         = 0x03,
    IC9100_SCAN_AUTO_MEM_WRITE  = 0x04,
    IC9100_SCAN_FINE_PROG       = 0x12,
    IC9100_SCAN_FINE_DELTA_F    = 0x13,
    IC9100_SCAN_MEMORY          = 0x22,
    IC9100_SCAN_SELECT_MEMORY   = 0x23,
    IC9100_SCAN_MODE_SELECT     = 0x24,
    IC9100_SCAN_SET_DELTA_5K    = 0xA1,
    IC9100_SCAN_SET_DELTA_10K   = 0xA2,
    IC9100_SCAN_SET_DELTA_20K   = 0xA3,
    IC9100_SCAN_SET_DELTA_50K   = 0xA4,
    IC9100_SCAN_SET_DELTA_100K  = 0xA5,
    IC9100_SCAN_SET_DELTA_500K  = 0xA6,
    IC9100_SCAN_SET_DELTA_1M    = 0xA7,
    IC9100_SCAN_RESUME_OFF      = 0xD0,
    IC9100_SCAN_RESUME_ON       = 0xD3
} ic9100_scan_op_t;

/* Speech Synthesizer Subcommands (0x13) */
typedef enum {
    IC9100_SPEECH_ALL  = 0x00,
    IC9100_SPEECH_FREQ = 0x01,
    IC9100_SPEECH_MODE = 0x02
} ic9100_speech_t;

/* Level Subcommands (0x14, values 0..255 BCD) */
typedef enum {
    IC9100_LVL_AF_GAIN        = 0x01,
    IC9100_LVL_RF_GAIN        = 0x02,
    IC9100_LVL_SQUELCH        = 0x03,
    IC9100_LVL_NR             = 0x06,
    IC9100_LVL_PBT_INNER      = 0x07,
    IC9100_LVL_PBT_OUTER      = 0x08,
    IC9100_LVL_CW_PITCH       = 0x09,
    IC9100_LVL_RF_POWER       = 0x0A,
    IC9100_LVL_MIC_GAIN       = 0x0B,
    IC9100_LVL_KEY_SPEED      = 0x0C,
    IC9100_LVL_NOTCH_POS      = 0x0D,
    IC9100_LVL_COMP_LEVEL     = 0x0E,
    IC9100_LVL_BREAK_IN_DELAY = 0x0F,
    IC9100_LVL_NB_LEVEL       = 0x12,
    IC9100_LVL_DIGI_SEL       = 0x13,
    IC9100_LVL_DRIVE_GAIN     = 0x14,
    IC9100_LVL_MONITOR_GAIN   = 0x15,
    IC9100_LVL_VOX_GAIN       = 0x16,
    IC9100_LVL_ANTI_VOX       = 0x17,
    IC9100_LVL_CONTRAST       = 0x18,
    IC9100_LVL_BACKLIGHT      = 0x19
} ic9100_level_t;

/* Meter & Status Subcommands (0x15) */
typedef enum {
    IC9100_MTR_NOISE_SQL  = 0x01, /* 00=Closed, 01=Open */
    IC9100_MTR_S_METER    = 0x02, /* 0000..0255 BCD */
    IC9100_MTR_VAR_SQL    = 0x05, /* 00=Closed, 01=Open (tone/DTCS/etc.) */
    IC9100_MTR_PO         = 0x11, /* RF output power 0000..0255 */
    IC9100_MTR_SWR        = 0x12, /* SWR 0000..0255 */
    IC9100_MTR_ALC        = 0x13, /* ALC 0000..0255 */
    IC9100_MTR_COMP       = 0x14, /* Compression 0000..0255 */
    IC9100_MTR_VD         = 0x15, /* Supply voltage 0000..0255 */
    IC9100_MTR_ID         = 0x16  /* PA current 0000..0255 */
} ic9100_meter_t;

/* Radio / DSP Function Subcommands (0x16) */
typedef enum {
    IC9100_FUNC_PREAMP         = 0x02, /* 00=OFF, 01=P.AMP1, 02=P.AMP2 */
    IC9100_FUNC_AGC            = 0x12, /* 01=FAST, 02=MID, 03=SLOW */
    IC9100_FUNC_NB             = 0x22, /* 00=OFF, 01=ON */
    IC9100_FUNC_APF            = 0x32, /* 00=OFF, 01=ON */
    IC9100_FUNC_NR             = 0x40, /* 00=OFF, 01=ON */
    IC9100_FUNC_AUTO_NOTCH     = 0x41, /* 00=OFF, 01=ON */
    IC9100_FUNC_REPEATER_TONE  = 0x42, /* 00=OFF, 01=ON */
    IC9100_FUNC_TSQL           = 0x43, /* 00=OFF, 01=ON */
    IC9100_FUNC_COMP           = 0x44, /* 00=OFF, 01=ON */
    IC9100_FUNC_MONITOR        = 0x45, /* 00=OFF, 01=ON */
    IC9100_FUNC_VOX            = 0x46, /* 00=OFF, 01=ON */
    IC9100_FUNC_BKIN           = 0x47, /* 00=OFF, 01=Semi, 02=Full */
    IC9100_FUNC_MANUAL_NOTCH   = 0x48, /* 00=OFF, 01=ON */
    IC9100_FUNC_RTTY_TPF       = 0x4F, /* 00=OFF, 01=ON */
    IC9100_FUNC_DIAL_LOCK      = 0x50, /* 00=OFF, 01=ON */
    IC9100_FUNC_DSP_FIL_SHAPE  = 0x56, /* 00=SHARP, 01=SOFT */
    IC9100_FUNC_NOTCH_WIDTH    = 0x57, /* 00=WIDE, 01=MID, 02=NAR */
    IC9100_FUNC_SSB_TX_BW      = 0x58, /* 00=WIDE, 01=MID, 02=NAR */
    IC9100_FUNC_SATELLITE_MODE = 0x5A, /* 00=OFF, 01=ON */
    IC9100_FUNC_DSQL           = 0x5B, /* 00=OFF, 01=DSQL, 02=CSQL */
    IC9100_FUNC_VSC            = 0x5C  /* 00=OFF, 01=ON */
} ic9100_func_t;

/* Extended 0x1A Subcommands */
typedef enum {
    IC9100_EXT_MEM_CONTENT  = 0x00,
    IC9100_EXT_BAND_STACK   = 0x01,
    IC9100_EXT_KEYER_MEM    = 0x02,
    IC9100_EXT_IF_FIL_WIDTH = 0x03,
    IC9100_EXT_AGC_TIME     = 0x04,
    IC9100_EXT_SET_MODE     = 0x05,
    IC9100_EXT_DATA_MODE    = 0x06,
    IC9100_EXT_MISC         = 0x07
} ic9100_ext_t;

/* Tone / DTCS Subcommands (0x1B) */
typedef enum {
    IC9100_TONE_REPEATER = 0x00,
    IC9100_TONE_TSQL     = 0x01,
    IC9100_TONE_DTCS     = 0x02,
    IC9100_TONE_CSQL     = 0x07
} ic9100_tone_t;

/* TX / Tuner Subcommands (0x1C) */
typedef enum {
    IC9100_TX_PTT          = 0x00, /* 00=RX, 01=TX */
    IC9100_TX_ATU          = 0x01, /* 00=OFF, 01=ON, 02=TUNE */
    IC9100_TX_FREQ_MONITOR = 0x02  /* 00=OFF, 01=ON */
} ic9100_tx_ctrl_t;

typedef enum {
    IC9100_ATU_OFF  = 0x00,
    IC9100_ATU_ON   = 0x01,
    IC9100_ATU_TUNE = 0x02
} ic9100_atu_state_t;

/* ============================================================================
 * Live IC-9100 Cached State (Updated automatically from every CI-V frame)
 * ============================================================================ */
typedef struct {
    uint64_t freq_hz;
    uint8_t  mode;
    uint8_t  filter;
    uint8_t  data_mode;
    uint8_t  data_filter;
    uint32_t duplex_offset_hz;
    uint8_t  duplex_dir;       /* IC9100_DUP_SIMPLEX / MINUS / PLUS */
    uint16_t tone_tenths_hz;
    uint16_t tsql_tenths_hz;
    uint8_t  dtcs_tx_inv;
    uint8_t  dtcs_rx_inv;
    uint16_t dtcs_code;
} ic9100_band_state_t;

typedef struct {
    uint8_t             radio_addr;
    uint8_t             ctrl_addr;
    uint8_t             active_band;     /* 0 = Main, 1 = Sub */
    ic9100_band_state_t band[2];

    bool                split_on;
    bool                dualwatch_on;
    bool                satellite_mode;
    bool                tx_active;       /* Authoritative PTT state for half-duplex audio */
    uint8_t             atu_state;
    uint8_t             antenna;
    uint8_t             rx_ant;
    uint8_t             attenuator;
    uint8_t             tuning_step;
    bool                power_on;
    bool                squelch_open;

    uint16_t            levels[32];      /* Indexed by ic9100_level_t (0..255) */
    uint8_t             funcs[96];       /* Indexed by ic9100_func_t */

    uint16_t            s_meter;
    uint16_t            po_meter;
    uint16_t            swr_meter;
    uint16_t            alc_meter;
    uint16_t            comp_meter;
    uint16_t            vd_meter;
    uint16_t            id_meter;

    uint32_t            frames_observed;
} ic9100_state_t;

void ic9100_state_init(ic9100_state_t *st, uint8_t radio_addr, uint8_t ctrl_addr);

/* Observe any CI-V frame (either TX command or RX reply/transceive) and update cached state.
 * Sets *out_ptt_changed = true if tx_active changed so caller can trigger audio turnaround. */
void ic9100_state_apply_frame(ic9100_state_t *st, const civ_frame_t *frame, bool *out_ptt_changed);

/* ============================================================================
 * Complete IC-9100 CI-V Command Builders
 * ============================================================================ */
void ic9100_build_read_freq(civ_frame_t *f, uint8_t to, uint8_t from);
bool ic9100_build_set_freq(civ_frame_t *f, uint8_t to, uint8_t from, uint64_t freq_hz);
void ic9100_build_read_band_edge(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_read_tx_band_edge(civ_frame_t *f, uint8_t to, uint8_t from);

void ic9100_build_read_mode(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_mode(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_mode_t mode, ic9100_filter_t filter);

void ic9100_build_vfo_op(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_vfo_op_t op);
void ic9100_build_vfo_access_band(civ_frame_t *f, uint8_t to, uint8_t from, bool sub_band);

bool ic9100_build_select_memory(civ_frame_t *f, uint8_t to, uint8_t from, uint16_t channel_num);
void ic9100_build_mem_write(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_mem_to_vfo(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_mem_clear(civ_frame_t *f, uint8_t to, uint8_t from);

void ic9100_build_read_offset(civ_frame_t *f, uint8_t to, uint8_t from);
bool ic9100_build_set_offset(civ_frame_t *f, uint8_t to, uint8_t from, uint32_t offset_hz);
void ic9100_build_split_duplex(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_split_duplex_t op);
void ic9100_build_scan(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_scan_op_t op);

void ic9100_build_read_tuning_step(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_tuning_step(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t step_code);
void ic9100_build_read_attenuator(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_attenuator(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t att_code);
void ic9100_build_read_antenna(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_antenna(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t ant_num, uint8_t rx_ant);
void ic9100_build_speech(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_speech_t what);

void ic9100_build_read_level(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_level_t level);
bool ic9100_build_set_level(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_level_t level, uint16_t value_0_255);

void ic9100_build_read_meter(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_meter_t meter);

void ic9100_build_read_func(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_func_t func);
void ic9100_build_set_func(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_func_t func, uint8_t value);

bool ic9100_build_send_cw(civ_frame_t *f, uint8_t to, uint8_t from, const char *text);
void ic9100_build_abort_cw(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_power(civ_frame_t *f, uint8_t to, uint8_t from, bool power_on);
void ic9100_build_read_id(civ_frame_t *f, uint8_t to, uint8_t from);

/* Extended 0x1A Builders */
bool ic9100_build_read_band_stack(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t band_code, uint8_t reg_code);
void ic9100_build_read_if_filter_width(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_if_filter_width(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t width_idx);
void ic9100_build_read_agc_time(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_agc_time(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t time_idx);
void ic9100_build_read_data_mode(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_data_mode(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t data_on, uint8_t filter);
bool ic9100_build_read_set_mode(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t group_bcd, uint8_t item_bcd);
bool ic9100_build_write_set_mode(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t group_bcd, uint8_t item_bcd,
                                 const uint8_t *payload, uint8_t payload_len);

/* Tone / DTCS (0x1B) Builders */
void ic9100_build_read_tone(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_tone_t which);
bool ic9100_build_set_tone(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_tone_t which, uint16_t tenths_hz);
bool ic9100_build_set_dtcs(civ_frame_t *f, uint8_t to, uint8_t from, uint8_t tx_inv, uint8_t rx_inv, uint16_t code);

/* TX / Tuner (0x1C) Builders */
void ic9100_build_read_ptt(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_ptt(civ_frame_t *f, uint8_t to, uint8_t from, bool tx_on);
void ic9100_build_read_atu(civ_frame_t *f, uint8_t to, uint8_t from);
void ic9100_build_set_atu(civ_frame_t *f, uint8_t to, uint8_t from, ic9100_atu_state_t state);
void ic9100_build_set_tx_freq_monitor(civ_frame_t *f, uint8_t to, uint8_t from, bool on);

/* ============================================================================
 * Typed Response Decoders
 * ============================================================================ */
bool ic9100_decode_freq(const civ_frame_t *f, uint64_t *out_hz);
bool ic9100_decode_mode(const civ_frame_t *f, uint8_t *out_mode, uint8_t *out_filter);
bool ic9100_decode_level(const civ_frame_t *f, ic9100_level_t *out_sub, uint16_t *out_val);
bool ic9100_decode_meter(const civ_frame_t *f, ic9100_meter_t *out_sub, uint16_t *out_val);
bool ic9100_decode_func(const civ_frame_t *f, ic9100_func_t *out_sub, uint8_t *out_val);
bool ic9100_decode_ptt(const civ_frame_t *f, bool *out_tx_on);
bool ic9100_decode_tone(const civ_frame_t *f, ic9100_tone_t *out_which, uint16_t *out_tenths_hz);
bool ic9100_decode_dtcs(const civ_frame_t *f, uint8_t *tx_inv, uint8_t *rx_inv, uint16_t *code);

/* Utility: number of 0xFE wake-up preamble bytes needed for Power On at a given baud rate */
uint8_t ic9100_power_on_preamble_count(uint32_t baud);

#endif /* IC9100_CIV_COMMANDS_H */
