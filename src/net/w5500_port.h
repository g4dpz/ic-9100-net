#ifndef IC9100_W5500_PORT_H
#define IC9100_W5500_PORT_H

#include "config/app_config.h"
#include "icom_lan/icom_lan_server.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    NET_STATE_LINK_DOWN = 0,
    NET_STATE_DHCP_WAIT,
    NET_STATE_READY
} w5500_net_state_t;

typedef struct {
    const app_config_t *cfg;
    w5500_net_state_t   state;
    bool                link_up;
    bool                dhcp_assigned;
    uint8_t             active_ip[4];
    uint8_t             active_sn[4];
    uint8_t             active_gw[4];
    uint8_t             active_dns[4];
    uint32_t            last_dhcp_sec_ms;
    uint32_t            dhcp_start_ms;
    int                 spi_tx_dma;
    int                 spi_rx_dma;
} w5500_net_t;

/* Initialize SPI0, DMA channels, W5500 reset, and 16KB TX/RX socket buffers */
bool w5500_net_init(w5500_net_t *net, const app_config_t *cfg);

/* Poll PHY link status, DHCP state machine, and ensure UDP 50001..50003 sockets stay open */
void w5500_net_poll(w5500_net_t *net, icom_lan_server_t *srv, uint32_t now_ms);

/* Transport callback compatible with icom_lan_callbacks_t.udp_send */
bool w5500_net_udp_send(void *ctx, icom_channel_id_t ch,
                        const icom_endpoint_t *dst,
                        const uint8_t *data, size_t len);

/* Optional TCP raw CI-V bridge on Socket 4 (port cfg->raw_civ_port) */
void w5500_net_poll_raw_tcp(w5500_net_t *net, icom_civ_from_net_fn on_civ_rx, void *cb_ctx);
bool w5500_net_send_raw_tcp(w5500_net_t *net, const uint8_t *raw_civ, size_t len);

#endif /* IC9100_W5500_PORT_H */
