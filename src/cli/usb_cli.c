#include "cli/usb_cli.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void cli_printf(cli_state_t *cli, const char *fmt, ...) {
    if (!cli || !cli->env.print_fn) {
        return;
    }
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    cli->env.print_fn(cli->env.cb_ctx, buf);
}

static bool parse_ipv4(const char *s, uint8_t out[4]) {
    uint8_t parsed[4];
    if (!s) return false;
    for (size_t i = 0; i < 4u; ++i) {
        unsigned value = 0;
        if (*s < '0' || *s > '9') return false;
        do {
            value = value * 10u + (unsigned)(*s++ - '0');
            if (value > 255u) return false;
        } while (*s >= '0' && *s <= '9');
        parsed[i] = (uint8_t)value;
        if (i < 3u && *s++ != '.') return false;
    }
    if (*s != '\0') return false;
    memcpy(out, parsed, sizeof(parsed));
    return true;
}

static bool parse_unsigned(const char *s, int base, unsigned long max, unsigned long *out) {
    char *end;
    if (!s || !*s || *s == '-') return false;
    errno = 0;
    unsigned long value = strtoul(s, &end, base);
    if (errno == ERANGE || end == s || *end != '\0' || value > max) return false;
    *out = value;
    return true;
}

static bool parse_gain(const char *s, int16_t *out) {
    char *end;
    errno = 0;
    long value = strtol(s, &end, 10);
    if (errno == ERANGE || end == s || *end != '\0' || value < INT16_MIN || value > INT16_MAX) {
        return false;
    }
    *out = (int16_t)value;
    return true;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

void cli_init(cli_state_t *cli, const cli_env_t *env) {
    if (!cli || !env) {
        return;
    }
    memset(cli, 0, sizeof(*cli));
    cli->env = *env;
}

void cli_feed_char(cli_state_t *cli, char ch) {
    if (!cli) {
        return;
    }
    if (ch == '\r' || ch == '\n') {
        if (cli->len > 0) {
            cli->line[cli->len] = '\0';
            cli_printf(cli, "\r\n");
            cli_exec_line(cli, cli->line);
            cli->len = 0;
        }
        cli_printf(cli, "ic9100> ");
    } else if (ch == '\b' || ch == 0x7F) {
        if (cli->len > 0) {
            cli->len--;
        }
    } else if (isprint((unsigned char)ch) && cli->len + 1u < CLI_LINE_MAX) {
        cli->line[cli->len++] = ch;
    }
}

static void cmd_status(cli_state_t *cli) {
    const app_config_t *cfg = cli->env.cfg;
    const ic9100_state_t *st = cli->env.radio_state;
    const icom_lan_server_t *srv = cli->env.lan_srv;

    bool link = cli->env.link_up ? *cli->env.link_up : false;
    const uint8_t *ip = cli->env.active_ip ? cli->env.active_ip : cfg->ip;

    cli_printf(cli, "Link: %s | IP: %u.%u.%u.%u (%s)\r\n",
               link ? "UP" : "DOWN", ip[0], ip[1], ip[2], ip[3],
               cfg->use_dhcp ? "DHCP" : "STATIC");
    if (srv) {
        cli_printf(cli, "LAN Session: %s (client='%s', civ_open=%u, rx_aud=%u, tx_aud=%u)\r\n",
                   srv->logged_in ? "ACTIVE" : "IDLE", srv->client_name,
                   (unsigned)srv->civ_stream_open,
                   (unsigned)srv->rx_audio_enabled, (unsigned)srv->tx_audio_enabled);
        cli_printf(cli, "UDP Stats: ctrl=%u/%u civ=%u/%u aud=%u/%u retx=%u\r\n",
                   (unsigned)srv->stats.ctrl_rx, (unsigned)srv->stats.ctrl_tx,
                   (unsigned)srv->stats.civ_rx, (unsigned)srv->stats.civ_tx,
                   (unsigned)srv->stats.audio_rx, (unsigned)srv->stats.audio_tx,
                   (unsigned)srv->stats.retx_served);
    }
    if (st) {
        const ic9100_band_state_t *b = &st->band[st->active_band & 1u];
        cli_printf(cli, "IC-9100 [%s]: %llu Hz | Mode=0x%02X FIL=%u | TX=%u | S=%u PO=%u SWR=%u\r\n",
                   st->active_band ? "SUB" : "MAIN",
                   (unsigned long long)b->freq_hz,
                   (unsigned)b->mode, (unsigned)b->filter,
                   (unsigned)st->tx_active,
                   (unsigned)st->s_meter, (unsigned)st->po_meter, (unsigned)st->swr_meter);
    }
}

static void cmd_config(cli_state_t *cli) {
    const app_config_t *cfg = cli->env.cfg;
    cli_printf(cli, "MAC: %02X:%02X:%02X:%02X:%02X:%02X\r\n",
               cfg->mac[0], cfg->mac[1], cfg->mac[2], cfg->mac[3], cfg->mac[4], cfg->mac[5]);
    cli_printf(cli, "DHCP: %u | Static IP: %u.%u.%u.%u/%u.%u.%u.%u GW %u.%u.%u.%u\r\n",
               (unsigned)cfg->use_dhcp,
               cfg->ip[0], cfg->ip[1], cfg->ip[2], cfg->ip[3],
               cfg->netmask[0], cfg->netmask[1], cfg->netmask[2], cfg->netmask[3],
               cfg->gateway[0], cfg->gateway[1], cfg->gateway[2], cfg->gateway[3]);
    cli_printf(cli, "Ports: ctrl=%u civ=%u audio=%u raw_tcp=%u | User: %s\r\n",
               (unsigned)cfg->ctrl_port, (unsigned)cfg->civ_port,
               (unsigned)cfg->audio_port, (unsigned)cfg->raw_civ_port, cfg->username);
    cli_printf(cli, "CI-V: addr=0x%02X baud=%u | Audio: %u Hz jitter=%u rx_q8=%d tx_q8=%d\r\n",
               (unsigned)cfg->civ_radio_addr, (unsigned)cfg->civ_baud,
               (unsigned)cfg->audio_sample_rate, (unsigned)cfg->jitter_target_frames,
               (int)cfg->rx_gain_q8, (int)cfg->tx_gain_q8);
    cli_printf(cli, "Safety: hw_ptt=%u tot=%u ms heartbeat=%u ms\r\n",
               (unsigned)cfg->enable_hw_ptt, (unsigned)cfg->tx_tot_ms, (unsigned)cfg->tx_heartbeat_ms);
}

static void cmd_set(cli_state_t *cli, char *key, char *val) {
    app_config_t candidate = *cli->env.cfg;
    app_config_t *cfg = &candidate;
    if (!key || !val) {
        cli_printf(cli, "Usage: set <key> <value>\r\n");
        return;
    }

    bool ok = true;
    unsigned long number = 0;
    if (strcmp(key, "dhcp") == 0) {
        ok = parse_unsigned(val, 10, 1, &number);
        if (ok) cfg->use_dhcp = (uint8_t)number;
    } else if (strcmp(key, "ip") == 0) {
        ok = parse_ipv4(val, cfg->ip);
    } else if (strcmp(key, "mask") == 0) {
        ok = parse_ipv4(val, cfg->netmask);
    } else if (strcmp(key, "gw") == 0) {
        ok = parse_ipv4(val, cfg->gateway);
    } else if (strcmp(key, "user") == 0) {
        memset(cfg->username, 0, sizeof(cfg->username));
        strncpy(cfg->username, val, APP_CONFIG_STR_MAX - 1);
    } else if (strcmp(key, "pass") == 0) {
        memset(cfg->password, 0, sizeof(cfg->password));
        strncpy(cfg->password, val, APP_CONFIG_STR_MAX - 1);
    } else if (strcmp(key, "civ_addr") == 0) {
        ok = parse_unsigned(val, 16, UINT8_MAX, &number);
        if (ok) cfg->civ_radio_addr = (uint8_t)number;
    } else if (strcmp(key, "civ_baud") == 0) {
        ok = parse_unsigned(val, 10, UINT32_MAX, &number);
        if (ok) cfg->civ_baud = (uint32_t)number;
    } else if (strcmp(key, "tot") == 0) {
        ok = parse_unsigned(val, 10, UINT32_MAX / 1000u, &number);
        if (ok) cfg->tx_tot_ms = (uint32_t)number * 1000u;
    } else if (strcmp(key, "rx_gain") == 0) {
        ok = parse_gain(val, &cfg->rx_gain_q8);
    } else if (strcmp(key, "tx_gain") == 0) {
        ok = parse_gain(val, &cfg->tx_gain_q8);
    } else {
        cli_printf(cli, "Unknown config key '%s'\r\n", key);
        return;
    }

    if (ok) {
        app_config_update_crc(cfg);
        if (app_config_validate(cfg)) {
            app_config_t *live = cli->env.cfg;
            if (strcmp(key, "dhcp") == 0) live->use_dhcp = cfg->use_dhcp;
            else if (strcmp(key, "ip") == 0) memcpy(live->ip, cfg->ip, sizeof(live->ip));
            else if (strcmp(key, "mask") == 0) memcpy(live->netmask, cfg->netmask, sizeof(live->netmask));
            else if (strcmp(key, "gw") == 0) memcpy(live->gateway, cfg->gateway, sizeof(live->gateway));
            else if (strcmp(key, "user") == 0) memcpy(live->username, cfg->username, sizeof(live->username));
            else if (strcmp(key, "pass") == 0) memcpy(live->password, cfg->password, sizeof(live->password));
            else if (strcmp(key, "civ_addr") == 0) live->civ_radio_addr = cfg->civ_radio_addr;
            else if (strcmp(key, "civ_baud") == 0) live->civ_baud = cfg->civ_baud;
            else if (strcmp(key, "tot") == 0) live->tx_tot_ms = cfg->tx_tot_ms;
            else if (strcmp(key, "rx_gain") == 0) live->rx_gain_q8 = cfg->rx_gain_q8;
            else if (strcmp(key, "tx_gain") == 0) live->tx_gain_q8 = cfg->tx_gain_q8;
            live->crc32 = cfg->crc32;
            cli_printf(cli, "OK (run 'save' to persist to flash)\r\n");
        } else {
            cli_printf(cli, "ERROR: value out of valid range\r\n");
        }
    } else {
        cli_printf(cli, "ERROR: invalid value format\r\n");
    }
}

static void cmd_civ(cli_state_t *cli, char *sub, char *arg) {
    if (!sub || !cli->env.send_civ_fn) {
        cli_printf(cli, "Usage: civ <freq <hz>|mode <usb|lsb|cw|fm|am>|ptt <0|1>|power <0|1>|meter|raw <hex>>\r\n");
        return;
    }
    uint8_t to = cli->env.active_civ_addr ? cli->env.active_civ_addr : cli->env.cfg->civ_radio_addr;
    uint8_t from = cli->env.active_ctrl_addr ? cli->env.active_ctrl_addr : cli->env.cfg->civ_ctrl_addr;
    civ_frame_t f;
    uint8_t pre = 2u;

    if (strcmp(sub, "freq") == 0) {
        if (!arg) {
            ic9100_build_read_freq(&f, to, from);
        } else {
            uint64_t hz = strtoull(arg, NULL, 10);
            if (!ic9100_build_set_freq(&f, to, from, hz)) {
                cli_printf(cli, "Invalid frequency\r\n");
                return;
            }
        }
    } else if (strcmp(sub, "mode") == 0 && arg) {
        ic9100_mode_t m = IC9100_MODE_USB;
        if (strcmp(arg, "lsb") == 0) m = IC9100_MODE_LSB;
        else if (strcmp(arg, "usb") == 0) m = IC9100_MODE_USB;
        else if (strcmp(arg, "am") == 0) m = IC9100_MODE_AM;
        else if (strcmp(arg, "cw") == 0) m = IC9100_MODE_CW;
        else if (strcmp(arg, "rtty") == 0) m = IC9100_MODE_RTTY;
        else if (strcmp(arg, "fm") == 0) m = IC9100_MODE_FM;
        else {
            cli_printf(cli, "Unknown mode '%s'\r\n", arg);
            return;
        }
        ic9100_build_set_mode(&f, to, from, m, IC9100_FIL_1);
    } else if (strcmp(sub, "ptt") == 0 && arg) {
        ic9100_build_set_ptt(&f, to, from, atoi(arg) != 0);
    } else if (strcmp(sub, "power") == 0 && arg) {
        bool on = atoi(arg) != 0;
        ic9100_build_power(&f, to, from, on);
        if (on) {
            pre = ic9100_power_on_preamble_count(cli->env.cfg->civ_baud);
        }
    } else if (strcmp(sub, "meter") == 0) {
        ic9100_build_read_meter(&f, to, from, IC9100_MTR_S_METER);
    } else if (strcmp(sub, "raw") == 0 && arg) {
        /* Raw hex command + data bytes (e.g. "1401" or "1C0000") */
        size_t slen = strlen(arg);
        if (slen < 2u || (slen & 1u) != 0 || slen / 2u > CIV_MAX_DATA_LEN + 1u) {
            cli_printf(cli, "Provide even-length hex bytes (e.g. 1502)\r\n");
            return;
        }
        memset(&f, 0, sizeof(f));
        f.to = to;
        f.from = from;
        for (size_t i = 0; i < slen; i += 2u) {
            int hi = hex_val(arg[i]);
            int lo = hex_val(arg[i + 1u]);
            if (hi < 0 || lo < 0) {
                cli_printf(cli, "Invalid hex digit\r\n");
                return;
            }
            uint8_t byte = (uint8_t)((hi << 4) | lo);
            if (i == 0) f.cmd = byte;
            else f.data[f.data_len++] = byte;
        }
    } else {
        cli_printf(cli, "Invalid civ command\r\n");
        return;
    }

    if (cli->env.send_civ_fn(cli->env.cb_ctx, &f, pre)) {
        cli_printf(cli, "CI-V sent (cmd=0x%02X, len=%u)\r\n", (unsigned)f.cmd, (unsigned)f.data_len);
    } else {
        cli_printf(cli, "CI-V queue busy\r\n");
    }
}

void cli_exec_line(cli_state_t *cli, const char *line) {
    if (!cli || !line) {
        return;
    }
    char copy[CLI_LINE_MAX];
    strncpy(copy, line, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';

    char *tok0 = strtok(copy, " \t");
    if (!tok0) {
        return;
    }
    char *tok1 = strtok(NULL, " \t");
    char *tok2 = strtok(NULL, " \t");

    if (strcmp(tok0, "help") == 0) {
        cli_printf(cli, "Commands: help, status, config, set <k> <v>, civ <...>, save, defaults, reboot\r\n");
    } else if (strcmp(tok0, "status") == 0) {
        cmd_status(cli);
    } else if (strcmp(tok0, "config") == 0) {
        cmd_config(cli);
    } else if (strcmp(tok0, "set") == 0) {
        cmd_set(cli, tok1, tok2);
    } else if (strcmp(tok0, "civ") == 0) {
        cmd_civ(cli, tok1, tok2);
    } else if (strcmp(tok0, "save") == 0) {
        if (cli->env.save_cfg_fn && cli->env.save_cfg_fn(cli->env.cb_ctx, cli->env.cfg)) {
            cli_printf(cli, "Config saved to flash.\r\n");
        } else {
            cli_printf(cli, "Failed to save config.\r\n");
        }
    } else if (strcmp(tok0, "defaults") == 0) {
        app_config_set_defaults(cli->env.cfg);
        cli_printf(cli, "Defaults restored (run 'save' to persist).\r\n");
    } else if (strcmp(tok0, "reboot") == 0) {
        cli_printf(cli, "Rebooting...\r\n");
        if (cli->env.reboot_fn) {
            cli->env.reboot_fn(cli->env.cb_ctx);
        }
    } else {
        cli_printf(cli, "Unknown command '%s' (type 'help')\r\n", tok0);
    }
}
