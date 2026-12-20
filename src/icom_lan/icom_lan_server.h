#ifndef IC9100_ICOM_LAN_SERVER_H
#define IC9100_ICOM_LAN_SERVER_H

#include "config/app_config.h"
#include "icom_lan/icom_lan_proto.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ICOM_RETX_SLOTS          16u
#define ICOM_RETX_MAX_PKT_LEN    256u
#define ICOM_SESSION_TIMEOUT_MS  15000u
#define ICOM_PING_INTERVAL_MS    500u

typedef enum {
    ICOM_CH_CONTROL = 0,
    ICOM_CH_CIV     = 1,
    ICOM_CH_AUDIO   = 2
} icom_channel_id_t;

typedef struct {
    uint8_t  ip[4];
    uint16_t port;
} icom_endpoint_t;

/* Transport & integration callbacks */
typedef bool (*icom_udp_send_fn)(void *ctx, icom_channel_id_t ch,
                                 const icom_endpoint_t *dst,
                                 const uint8_t *data, size_t len);
typedef void (*icom_civ_from_net_fn)(void *ctx, const uint8_t *raw_civ, size_t len);
typedef void (*icom_tx_audio_fn)(void *ctx, const int16_t *pcm16, size_t sample_count);
typedef void (*icom_session_event_fn)(void *ctx, bool connected);

typedef struct {
    icom_udp_send_fn      udp_send;
    icom_civ_from_net_fn  on_civ_rx;
    icom_tx_audio_fn      on_audio_tx;
    icom_session_event_fn on_session_change;
    void                 *cb_ctx;
} icom_lan_callbacks_t;

typedef struct {
    uint16_t seq;
    uint16_t len;
    bool     valid;
    uint8_t  data[ICOM_RETX_MAX_PKT_LEN];
} icom_retx_slot_t;

typedef struct {
    bool             active;
    bool             ready;
    icom_endpoint_t  peer;
    uint32_t         server_id;
    uint32_t         client_id;
    uint16_t         tx_seq;
    uint16_t         inner_seq;
    uint32_t         last_rx_ms;
    uint32_t         last_ping_ms;
    icom_retx_slot_t history[ICOM_RETX_SLOTS];
} icom_channel_t;

typedef struct {
    uint32_t ctrl_rx;
    uint32_t ctrl_tx;
    uint32_t civ_rx;
    uint32_t civ_tx;
    uint32_t audio_rx;
    uint32_t audio_tx;
    uint32_t retx_served;
    uint32_t auth_failures;
} icom_lan_stats_t;

typedef struct {
    const app_config_t  *cfg;
    icom_lan_callbacks_t cb;

    icom_channel_t       ch[3];

    /* Control session state */
    bool                 logged_in;
    bool                 civ_stream_open;
    uint16_t             tok_request;
    uint32_t             token;
    char                 client_name[17];

    /* Negotiated audio parameters */
    uint8_t              rx_codec;
    uint8_t              tx_codec;
    uint32_t             rx_sample_rate;
    uint32_t             tx_sample_rate;
    bool                 rx_audio_enabled;
    bool                 tx_audio_enabled;
    uint16_t             audio_send_seq;

    icom_lan_stats_t     stats;
} icom_lan_server_t;

void icom_lan_server_init(icom_lan_server_t *srv, const app_config_t *cfg,
                          const icom_lan_callbacks_t *cb);

/* Feed an incoming UDP datagram received on port 50001/50002/50003 */
void icom_lan_server_rx_udp(icom_lan_server_t *srv, icom_channel_id_t ch_id,
                            const icom_endpoint_t *src,
                            const uint8_t *data, size_t len, uint32_t now_ms);

/* Periodic tick: sends keepalive pings and enforces session idle timeouts */
void icom_lan_server_tick(icom_lan_server_t *srv, uint32_t now_ms);

/* Forward a raw CI-V frame (FE FE ... FD) from the IC-9100 to the connected client (UDP 50002) */
bool icom_lan_server_send_civ(icom_lan_server_t *srv, const uint8_t *raw_civ, size_t len);

/* Stream captured RX audio PCM16 samples (from I2S ADC) to the connected client (UDP 50003) */
bool icom_lan_server_send_rx_audio(icom_lan_server_t *srv, const int16_t *pcm16, size_t sample_count);

/* Returns ms elapsed since last client heartbeat (control or audio packet) */
uint32_t icom_lan_server_ms_since_heartbeat(const icom_lan_server_t *srv, uint32_t now_ms);

/* Force-close active session (e.g., Ethernet link down) */
void icom_lan_server_force_disconnect(icom_lan_server_t *srv);

#endif /* IC9100_ICOM_LAN_SERVER_H */
