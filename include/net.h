/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/net.h — Realtek RTL8139 + HorizonNet (Ethernet/ARP/IP/ICMP/UDP/DHCP/DNS/TCP/HTTP)
 */

#ifndef HORIZON_NET_H
#define HORIZON_NET_H

#include "types.h"

typedef struct {
    bool     nic_present;
    bool     link_up;
    bool     dhcp_bound;
    uint8_t  mac[6];
    uint32_t ip;       /* В порядке хоста (например 0x0A00020F = 10.0.2.15) */
    uint32_t mask;
    uint32_t gateway;
    uint32_t dns;
    uint32_t rx_packets;
    uint32_t tx_packets;
    uint32_t rx_bytes;
    uint32_t tx_bytes;
    uint32_t rx_bps;
    uint32_t tx_bps;
} net_status_t;

typedef struct {
    bool     ok;
    int32_t  status_code;
    char     content_type[64];
    uint8_t *body;
    uint32_t body_len;
    char     error[96];
} http_response_t;

/* Драйвер RTL8139 */
bool rtl8139_init(void);
bool rtl8139_is_present(void);
bool rtl8139_send_packet(const void *data, uint16_t len);
void rtl8139_get_mac(uint8_t out_mac[6]);
void rtl8139_poll(void);

/* Сетевой стек HorizonNet */
void net_init(void);
void net_poll(void);
void net_rx_frame(const uint8_t *frame, uint16_t len);
void net_get_status(net_status_t *out_status);
bool net_dhcp_renew(void);

/* Утилиты IP */
uint32_t net_make_ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d);
void     net_format_ip(uint32_t ip, char *buf, size_t size);
bool     net_parse_ip(const char *str, uint32_t *out_ip);

/* ICMP Ping (возвращает RTT в мс или -1 при таймауте) */
int32_t net_ping(uint32_t dst_ip, uint32_t timeout_ms);

/* DNS A-запись */
bool net_dns_resolve(const char *hostname, uint32_t *out_ip);

/* HTTP/1.1 GET (с необязательным коллбэком прогресса) */
typedef void (*net_progress_cb_t)(uint32_t received, uint32_t total, void *ctx);

bool net_http_get(const char *url, http_response_t *out_resp,
                  net_progress_cb_t progress_cb, void *ctx);
void net_http_free(http_response_t *resp);

#endif /* HORIZON_NET_H */
