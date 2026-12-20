#include "net/w5500_port.h"
#include "board_config.h"

#include "dhcp.h"
#include "socket.h"
#include "wizchip_conf.h"

#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#include <string.h>

#define W5500_DHCP_TIMEOUT_MS 12000u

static w5500_net_t *g_active_net = NULL;
static uint8_t g_dhcp_buf[548];
static uint8_t g_udp_rx_buf[ICOM_MAX_UDP_PACKET_SIZE];
static uint8_t g_tcp_rx_buf[256];

/* ============================================================================
 * WIZnet ioLibrary SPI0 + DMA Callbacks
 * ============================================================================ */

static void wiz_cs_select(void) {
    gpio_put(W5500_PIN_CS, 0);
}

static void wiz_cs_deselect(void) {
    gpio_put(W5500_PIN_CS, 1);
}

static uint8_t wiz_spi_read_byte(void) {
    uint8_t rx = 0;
    uint8_t tx = 0xFFu;
    spi_write_read_blocking(W5500_SPI_PORT, &tx, &rx, 1);
    return rx;
}

static void wiz_spi_write_byte(uint8_t byte) {
    spi_write_blocking(W5500_SPI_PORT, &byte, 1);
}

static void wiz_spi_read_burst(uint8_t *buf, uint16_t len) {
    if (!g_active_net || len < 16u) {
        spi_read_blocking(W5500_SPI_PORT, 0xFFu, buf, len);
        return;
    }
    uint8_t dummy = 0xFFu;
    dma_channel_config tx_cfg = dma_channel_get_default_config((uint)g_active_net->spi_tx_dma);
    channel_config_set_transfer_data_size(&tx_cfg, DMA_SIZE_8);
    channel_config_set_dreq(&tx_cfg, spi_get_dreq(W5500_SPI_PORT, true));
    channel_config_set_read_increment(&tx_cfg, false);
    channel_config_set_write_increment(&tx_cfg, false);

    dma_channel_config rx_cfg = dma_channel_get_default_config((uint)g_active_net->spi_rx_dma);
    channel_config_set_transfer_data_size(&rx_cfg, DMA_SIZE_8);
    channel_config_set_dreq(&rx_cfg, spi_get_dreq(W5500_SPI_PORT, false));
    channel_config_set_read_increment(&rx_cfg, false);
    channel_config_set_write_increment(&rx_cfg, true);

    dma_channel_configure((uint)g_active_net->spi_tx_dma, &tx_cfg,
                          &spi_get_hw(W5500_SPI_PORT)->dr, &dummy, len, false);
    dma_channel_configure((uint)g_active_net->spi_rx_dma, &rx_cfg,
                          buf, &spi_get_hw(W5500_SPI_PORT)->dr, len, false);

    dma_start_channel_mask((1u << g_active_net->spi_tx_dma) | (1u << g_active_net->spi_rx_dma));
    dma_channel_wait_for_finish_blocking((uint)g_active_net->spi_tx_dma);
    dma_channel_wait_for_finish_blocking((uint)g_active_net->spi_rx_dma);
}

static void wiz_spi_write_burst(uint8_t *buf, uint16_t len) {
    if (!g_active_net || len < 16u) {
        spi_write_blocking(W5500_SPI_PORT, buf, len);
        return;
    }
    uint8_t dummy_rx = 0;
    dma_channel_config tx_cfg = dma_channel_get_default_config((uint)g_active_net->spi_tx_dma);
    channel_config_set_transfer_data_size(&tx_cfg, DMA_SIZE_8);
    channel_config_set_dreq(&tx_cfg, spi_get_dreq(W5500_SPI_PORT, true));
    channel_config_set_read_increment(&tx_cfg, true);
    channel_config_set_write_increment(&tx_cfg, false);

    dma_channel_config rx_cfg = dma_channel_get_default_config((uint)g_active_net->spi_rx_dma);
    channel_config_set_transfer_data_size(&rx_cfg, DMA_SIZE_8);
    channel_config_set_dreq(&rx_cfg, spi_get_dreq(W5500_SPI_PORT, false));
    channel_config_set_read_increment(&rx_cfg, false);
    channel_config_set_write_increment(&rx_cfg, false);

    dma_channel_configure((uint)g_active_net->spi_tx_dma, &tx_cfg,
                          &spi_get_hw(W5500_SPI_PORT)->dr, buf, len, false);
    dma_channel_configure((uint)g_active_net->spi_rx_dma, &rx_cfg,
                          &dummy_rx, &spi_get_hw(W5500_SPI_PORT)->dr, len, false);

    dma_start_channel_mask((1u << g_active_net->spi_tx_dma) | (1u << g_active_net->spi_rx_dma));
    dma_channel_wait_for_finish_blocking((uint)g_active_net->spi_tx_dma);
    dma_channel_wait_for_finish_blocking((uint)g_active_net->spi_rx_dma);
}

/* ============================================================================
 * DHCP Callbacks & IP Configuration
 * ============================================================================ */

static void apply_net_info(w5500_net_t *net, const uint8_t ip[4], const uint8_t sn[4],
                           const uint8_t gw[4], const uint8_t dns[4]) {
    wiz_NetInfo info;
    memset(&info, 0, sizeof(info));
    memcpy(info.mac, net->cfg->mac, 6);
    memcpy(info.ip, ip, 4);
    memcpy(info.sn, sn, 4);
    memcpy(info.gw, gw, 4);
    memcpy(info.dns, dns, 4);
    info.dhcp = net->cfg->use_dhcp ? NETINFO_DHCP : NETINFO_STATIC;
    ctlnetwork(CN_SET_NETINFO, (void *)&info);

    memcpy(net->active_ip, ip, 4);
    memcpy(net->active_sn, sn, 4);
    memcpy(net->active_gw, gw, 4);
    memcpy(net->active_dns, dns, 4);
}

static void on_dhcp_assign(void) {
    if (!g_active_net) {
        return;
    }
    uint8_t ip[4], sn[4], gw[4], dns[4];
    getIPfromDHCP(ip);
    getSNfromDHCP(sn);
    getGWfromDHCP(gw);
    getDNSfromDHCP(dns);
    apply_net_info(g_active_net, ip, sn, gw, dns);
    g_active_net->dhcp_assigned = true;
    g_active_net->state = NET_STATE_READY;
}

static void on_dhcp_conflict(void) {
    if (!g_active_net) {
        return;
    }
    g_active_net->dhcp_assigned = false;
}

static uint8_t channel_to_sock(icom_channel_id_t ch) {
    if (ch == ICOM_CH_CONTROL) return W5500_SOCK_CTRL;
    if (ch == ICOM_CH_CIV)     return W5500_SOCK_CIV;
    return W5500_SOCK_AUDIO;
}

static uint16_t channel_to_port(const app_config_t *cfg, icom_channel_id_t ch) {
    if (ch == ICOM_CH_CONTROL) return cfg->ctrl_port;
    if (ch == ICOM_CH_CIV)     return cfg->civ_port;
    return cfg->audio_port;
}

static void ensure_udp_sockets_open(const app_config_t *cfg) {
    for (int i = 0; i < 3; ++i) {
        uint8_t sn = channel_to_sock((icom_channel_id_t)i);
        uint16_t port = channel_to_port(cfg, (icom_channel_id_t)i);
        if (getSn_SR(sn) != SOCK_UDP) {
            close(sn);
            socket(sn, Sn_MR_UDP, port, 0x00u);
        }
    }
}

/* ============================================================================
 * Public API
 * ============================================================================ */

bool w5500_net_init(w5500_net_t *net, const app_config_t *cfg) {
    if (!net || !cfg) {
        return false;
    }
    memset(net, 0, sizeof(*net));
    net->cfg = cfg;
    g_active_net = net;

    /* Configure SPI0 on W5500-EVB-Pico hardwired pins GP16..GP19 */
    spi_init(W5500_SPI_PORT, W5500_SPI_BAUDRATE);
    gpio_set_function(W5500_PIN_MISO, GPIO_FUNC_SPI);
    gpio_set_function(W5500_PIN_SCK, GPIO_FUNC_SPI);
    gpio_set_function(W5500_PIN_MOSI, GPIO_FUNC_SPI);

    gpio_init(W5500_PIN_CS);
    gpio_put(W5500_PIN_CS, 1);
    gpio_set_dir(W5500_PIN_CS, GPIO_OUT);

    gpio_init(W5500_PIN_RST);
    gpio_set_dir(W5500_PIN_RST, GPIO_OUT);

    gpio_init(W5500_PIN_INT);
    gpio_set_dir(W5500_PIN_INT, GPIO_IN);
    gpio_pull_up(W5500_PIN_INT);

    net->spi_tx_dma = dma_claim_unused_channel(true);
    net->spi_rx_dma = dma_claim_unused_channel(true);

    /* Hardware reset W5500 */
    gpio_put(W5500_PIN_RST, 0);
    sleep_ms(10);
    gpio_put(W5500_PIN_RST, 1);
    sleep_ms(50);

    reg_wizchip_cs_cbfunc(wiz_cs_select, wiz_cs_deselect);
    reg_wizchip_spi_cbfunc(wiz_spi_read_byte, wiz_spi_write_byte);
    reg_wizchip_spiburst_cbfunc(wiz_spi_read_burst, wiz_spi_write_burst);

    /* Apply explicit TX/RX buffer sizes (2,2,8,2,2,0,0,0 KB = 16 KB each) */
    uint8_t memsize[2][8] = { W5500_TX_BUF_SIZES, W5500_RX_BUF_SIZES };
    if (ctlwizchip(CW_INIT_WIZCHIP, (void *)memsize) < 0) {
        return false;
    }

    /* Verify W5500 chip version register (0x04) */
    if (getVERSIONR() != 0x04u) {
        return false;
    }

    /* Program MAC address immediately */
    setSHAR((uint8_t *)cfg->mac);

    if (cfg->use_dhcp) {
        DHCP_init(W5500_SOCK_DHCP, g_dhcp_buf);
        reg_dhcp_cbfunc(on_dhcp_assign, on_dhcp_assign, on_dhcp_conflict);
        net->state = NET_STATE_LINK_DOWN;
    } else {
        apply_net_info(net, cfg->ip, cfg->netmask, cfg->gateway, cfg->dns);
        net->state = NET_STATE_LINK_DOWN;
    }

    return true;
}

void w5500_net_poll(w5500_net_t *net, icom_lan_server_t *srv, uint32_t now_ms) {
    if (!net || !srv) {
        return;
    }

    int8_t phylink = PHY_LINK_OFF;
    ctlwizchip(CW_GET_PHYLINK, (void *)&phylink);
    bool up = (phylink == PHY_LINK_ON);

    if (!up) {
        if (net->link_up) {
            net->link_up = false;
            net->state = NET_STATE_LINK_DOWN;
            icom_lan_server_force_disconnect(srv);
        }
        return;
    }

    if (!net->link_up) {
        net->link_up = true;
        if (net->cfg->use_dhcp) {
            net->dhcp_assigned = false;
            net->dhcp_start_ms = now_ms;
            net->last_dhcp_sec_ms = now_ms;
            DHCP_init(W5500_SOCK_DHCP, g_dhcp_buf);
            net->state = NET_STATE_DHCP_WAIT;
        } else {
            apply_net_info(net, net->cfg->ip, net->cfg->netmask, net->cfg->gateway, net->cfg->dns);
            net->state = NET_STATE_READY;
        }
    }

    if (net->cfg->use_dhcp) {
        if ((now_ms - net->last_dhcp_sec_ms) >= 1000u) {
            net->last_dhcp_sec_ms = now_ms;
            DHCP_time_handler();
        }
        uint8_t dhcp_res = DHCP_run();
        if (dhcp_res == DHCP_FAILED ||
            (net->state == NET_STATE_DHCP_WAIT && (now_ms - net->dhcp_start_ms) > W5500_DHCP_TIMEOUT_MS)) {
            /* Graceful fallback to configured static IP */
            DHCP_stop();
            apply_net_info(net, net->cfg->ip, net->cfg->netmask, net->cfg->gateway, net->cfg->dns);
            net->state = NET_STATE_READY;
        }
    }

    if (net->state != NET_STATE_READY) {
        return;
    }

    ensure_udp_sockets_open(net->cfg);

    /* Drain incoming UDP packets on 50001 (Control), 50002 (CI-V), 50003 (Audio) */
    for (int i = 0; i < 3; ++i) {
        icom_channel_id_t ch = (icom_channel_id_t)i;
        uint8_t sn = channel_to_sock(ch);
        for (int burst = 0; burst < 4; ++burst) {
            uint16_t avail = getSn_RX_RSR(sn);
            if (avail == 0) {
                break;
            }
            icom_endpoint_t src;
            uint16_t src_port = 0;
            int32_t rlen = recvfrom(sn, g_udp_rx_buf, sizeof(g_udp_rx_buf), src.ip, &src_port);
            if (rlen > 0) {
                src.port = src_port;
                icom_lan_server_rx_udp(srv, ch, &src, g_udp_rx_buf, (size_t)rlen, now_ms);
            } else {
                break;
            }
        }
    }
}

bool w5500_net_udp_send(void *ctx, icom_channel_id_t ch,
                        const icom_endpoint_t *dst,
                        const uint8_t *data, size_t len) {
    w5500_net_t *net = (w5500_net_t *)ctx;
    if (!net || !dst || !data || len == 0 || net->state != NET_STATE_READY) {
        return false;
    }
    uint8_t sn = channel_to_sock(ch);
    if (getSn_SR(sn) != SOCK_UDP) {
        return false;
    }
    int32_t sent = sendto(sn, (uint8_t *)data, (uint16_t)len, (uint8_t *)dst->ip, dst->port);
    return sent == (int32_t)len;
}

void w5500_net_poll_raw_tcp(w5500_net_t *net, icom_civ_from_net_fn on_civ_rx, void *cb_ctx) {
    if (!net || net->state != NET_STATE_READY || net->cfg->raw_civ_port == 0) {
        return;
    }
    uint8_t sn = W5500_SOCK_RAW_CIV;
    uint8_t sr = getSn_SR(sn);
    switch (sr) {
    case SOCK_CLOSED:
        socket(sn, Sn_MR_TCP, net->cfg->raw_civ_port, 0x00u);
        break;
    case SOCK_INIT:
        listen(sn);
        break;
    case SOCK_ESTABLISHED: {
        uint16_t avail = getSn_RX_RSR(sn);
        if (avail > 0) {
            if (avail > sizeof(g_tcp_rx_buf)) {
                avail = sizeof(g_tcp_rx_buf);
            }
            int32_t rlen = recv(sn, g_tcp_rx_buf, avail);
            if (rlen > 0 && on_civ_rx) {
                on_civ_rx(cb_ctx, g_tcp_rx_buf, (size_t)rlen);
            }
        }
        break;
    }
    case SOCK_CLOSE_WAIT:
        disconnect(sn);
        break;
    default:
        break;
    }
}

bool w5500_net_send_raw_tcp(w5500_net_t *net, const uint8_t *raw_civ, size_t len) {
    if (!net || !raw_civ || len == 0 || net->state != NET_STATE_READY) {
        return false;
    }
    uint8_t sn = W5500_SOCK_RAW_CIV;
    if (getSn_SR(sn) != SOCK_ESTABLISHED) {
        return false;
    }
    int32_t sent = send(sn, (uint8_t *)raw_civ, (uint16_t)len);
    return sent == (int32_t)len;
}
