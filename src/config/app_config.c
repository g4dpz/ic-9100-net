#include "config/app_config.h"
#include "board_config.h"
#include "common/crc32.h"

#include <stddef.h>
#include <string.h>

#ifndef IC9100_HOST_BUILD
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "pico/unique_id.h"
#define APP_CONFIG_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)
#endif

static uint32_t compute_config_crc(const app_config_t *cfg) {
    return ic9100_crc32(cfg, offsetof(app_config_t, crc32));
}

void app_config_set_defaults(app_config_t *cfg) {
    if (!cfg) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->magic = APP_CONFIG_MAGIC;
    cfg->version = APP_CONFIG_VERSION;

    /* Locally administered unicast MAC (02:91:00:xx:xx:xx) */
    cfg->mac[0] = 0x02;
    cfg->mac[1] = 0x91;
    cfg->mac[2] = 0x00;
    cfg->mac[3] = 0x10;
    cfg->mac[4] = 0x20;
    cfg->mac[5] = 0x30;

#ifndef IC9100_HOST_BUILD
    pico_unique_board_id_t uid;
    pico_get_unique_board_id(&uid);
    cfg->mac[3] = uid.id[5];
    cfg->mac[4] = uid.id[6];
    cfg->mac[5] = uid.id[7];
#endif

    cfg->use_dhcp = 1;
    cfg->ip[0] = 192; cfg->ip[1] = 168; cfg->ip[2] = 1; cfg->ip[3] = 91;
    cfg->netmask[0] = 255; cfg->netmask[1] = 255; cfg->netmask[2] = 255; cfg->netmask[3] = 0;
    cfg->gateway[0] = 192; cfg->gateway[1] = 168; cfg->gateway[2] = 1; cfg->gateway[3] = 1;
    cfg->dns[0] = 192; cfg->dns[1] = 168; cfg->dns[2] = 1; cfg->dns[3] = 1;

    cfg->ctrl_port = ICOM_LAN_DEFAULT_CTRL_PORT;
    cfg->civ_port = ICOM_LAN_DEFAULT_CIV_PORT;
    cfg->audio_port = ICOM_LAN_DEFAULT_AUDIO_PORT;
    cfg->raw_civ_port = ICOM_LAN_DEFAULT_RAW_PORT;

    strncpy(cfg->username, "admin", APP_CONFIG_STR_MAX - 1);
    strncpy(cfg->password, "ic9100net", APP_CONFIG_STR_MAX - 1);
    strncpy(cfg->radio_name, "IC-9100", APP_CONFIG_STR_MAX - 1);

    cfg->civ_baud = CIV_DEFAULT_BAUD;
    cfg->civ_radio_addr = CIV_DEFAULT_RADIO_ADDR;
    cfg->civ_ctrl_addr = CIV_CONTROLLER_ADDR;
    cfg->enable_hw_ptt = 1;
    cfg->mute_rx_during_tx = 1;

    cfg->audio_sample_rate = AUDIO_SAMPLE_RATE_HZ;
    cfg->jitter_target_frames = AUDIO_JITTER_TARGET_FRAMES;
    cfg->rx_gain_q8 = 256;
    cfg->tx_gain_q8 = 256;
    cfg->tx_tot_ms = TX_DEFAULT_TOT_MS;
    cfg->tx_heartbeat_ms = TX_DEFAULT_HEARTBEAT_MS;

    app_config_update_crc(cfg);
}

void app_config_update_crc(app_config_t *cfg) {
    if (!cfg) {
        return;
    }
    cfg->crc32 = compute_config_crc(cfg);
}

bool app_config_validate(const app_config_t *cfg) {
    if (!cfg) {
        return false;
    }
    if (cfg->magic != APP_CONFIG_MAGIC || cfg->version != APP_CONFIG_VERSION) {
        return false;
    }
    if (cfg->crc32 != compute_config_crc(cfg)) {
        return false;
    }
    if (cfg->civ_baud < 300u || cfg->civ_baud > 115200u) {
        return false;
    }
    if (cfg->audio_sample_rate != 8000u && cfg->audio_sample_rate != 16000u) {
        return false;
    }
    if (cfg->jitter_target_frames < 1u || cfg->jitter_target_frames >= AUDIO_JITTER_MAX_FRAMES) {
        return false;
    }
    if (cfg->tx_tot_ms < TX_MIN_TOT_MS || cfg->tx_tot_ms > TX_MAX_TOT_MS) {
        return false;
    }
    if (cfg->tx_heartbeat_ms < 500u || cfg->tx_heartbeat_ms > 30000u) {
        return false;
    }
    return true;
}

#ifdef IC9100_HOST_BUILD

static app_config_t g_host_flash_cfg;
static bool g_host_flash_saved = false;

bool app_config_load(app_config_t *cfg) {
    if (!cfg) {
        return false;
    }
    if (g_host_flash_saved && app_config_validate(&g_host_flash_cfg)) {
        *cfg = g_host_flash_cfg;
        return true;
    }
    app_config_set_defaults(cfg);
    return false;
}

bool app_config_save(const app_config_t *cfg) {
    if (!cfg || !app_config_validate(cfg)) {
        return false;
    }
    g_host_flash_cfg = *cfg;
    g_host_flash_saved = true;
    return true;
}

#else

bool app_config_load(app_config_t *cfg) {
    if (!cfg) {
        return false;
    }
    const app_config_t *flash_cfg = (const app_config_t *)(XIP_BASE + APP_CONFIG_FLASH_OFFSET);
    if (app_config_validate(flash_cfg)) {
        *cfg = *flash_cfg;
        return true;
    }
    app_config_set_defaults(cfg);
    return false;
}

bool app_config_save(const app_config_t *cfg) {
    if (!cfg) {
        return false;
    }
    app_config_t copy = *cfg;
    app_config_update_crc(&copy);
    if (!app_config_validate(&copy)) {
        return false;
    }

    uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof(page));
    if (sizeof(copy) > sizeof(page)) {
        return false;
    }
    memcpy(page, &copy, sizeof(copy));

    /* Caller must ensure Core 1 is locked out / paused if running from flash */
    uint32_t irq_state = save_and_disable_interrupts();
    flash_range_erase(APP_CONFIG_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(APP_CONFIG_FLASH_OFFSET, page, FLASH_PAGE_SIZE);
    restore_interrupts(irq_state);
    return true;
}

#endif
