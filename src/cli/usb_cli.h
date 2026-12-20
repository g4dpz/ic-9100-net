#ifndef IC9100_USB_CLI_H
#define IC9100_USB_CLI_H

#include "civ/civ_frame.h"
#include "civ/ic9100_civ.h"
#include "config/app_config.h"
#include "icom_lan/icom_lan_server.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CLI_LINE_MAX 160u

typedef void (*cli_print_fn)(void *ctx, const char *text);
typedef bool (*cli_send_civ_fn)(void *ctx, const civ_frame_t *frame, uint8_t preambles);
typedef bool (*cli_save_cfg_fn)(void *ctx, const app_config_t *cfg);
typedef void (*cli_reboot_fn)(void *ctx);

typedef struct {
    app_config_t            *cfg;
    const ic9100_state_t    *radio_state;
    const icom_lan_server_t *lan_srv;
    const uint8_t           *active_ip;
    const bool              *link_up;
    uint8_t                  active_civ_addr;   /* 0 -> use cfg->civ_radio_addr */
    uint8_t                  active_ctrl_addr;  /* 0 -> use cfg->civ_ctrl_addr */

    cli_print_fn             print_fn;
    cli_send_civ_fn          send_civ_fn;
    cli_save_cfg_fn          save_cfg_fn;
    cli_reboot_fn            reboot_fn;
    void                    *cb_ctx;
} cli_env_t;

typedef struct {
    cli_env_t env;
    char      line[CLI_LINE_MAX];
    size_t    len;
} cli_state_t;

void cli_init(cli_state_t *cli, const cli_env_t *env);
void cli_feed_char(cli_state_t *cli, char ch);
void cli_exec_line(cli_state_t *cli, const char *line);

#endif /* IC9100_USB_CLI_H */
