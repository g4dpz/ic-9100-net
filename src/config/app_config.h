#ifndef IC9100_APP_CONFIG_H
#define IC9100_APP_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

#define APP_CONFIG_MAGIC       0x49433931u /* "IC91" */
#define APP_CONFIG_VERSION     1u
#define APP_CONFIG_STR_MAX     32u

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;

    /* Network settings */
    uint8_t  mac[6];
    uint8_t  use_dhcp;
    uint8_t  pad0;
    uint8_t  ip[4];
    uint8_t  netmask[4];
    uint8_t  gateway[4];
    uint8_t  dns[4];

    /* Icom LAN ports & credentials */
    uint16_t ctrl_port;
    uint16_t civ_port;
    uint16_t audio_port;
    uint16_t raw_civ_port;
    char     username[APP_CONFIG_STR_MAX];
    char     password[APP_CONFIG_STR_MAX];
    char     radio_name[APP_CONFIG_STR_MAX];

    /* IC-9100 CI-V settings */
    uint32_t civ_baud;
    uint8_t  civ_radio_addr;
    uint8_t  civ_ctrl_addr;
    uint8_t  enable_hw_ptt;
    uint8_t  mute_rx_during_tx;

    /* Audio & TX safety settings */
    uint16_t audio_sample_rate;
    uint8_t  jitter_target_frames;
    uint8_t  pad1;
    int16_t  rx_gain_q8;  /* 256 = 1.0x (0 dB) */
    int16_t  tx_gain_q8;  /* 256 = 1.0x (0 dB) */
    uint32_t tx_tot_ms;
    uint32_t tx_heartbeat_ms;

    /* Integrity check (must remain the final field) */
    uint32_t crc32;
} app_config_t;

_Static_assert(sizeof(app_config_t) <= 256u, "app_config_t must fit within one 256-byte RP2040 flash page");

void app_config_set_defaults(app_config_t *cfg);
void app_config_update_crc(app_config_t *cfg);
bool app_config_validate(const app_config_t *cfg);

/* Flash persistence (no-op RAM store on host builds) */
bool app_config_load(app_config_t *cfg);
bool app_config_save(const app_config_t *cfg);

#endif /* IC9100_APP_CONFIG_H */
