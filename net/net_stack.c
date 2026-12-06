/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * net/net_stack.c — Ethernet, ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP, HTTP/1.1
 */

#include "net.h"
#include "kheap.h"
#include "string.h"
#include "timer.h"
#include "serial.h"

#define ETH_TYPE_ARP  0x0806u
#define ETH_TYPE_IPV4 0x0800u

#define IP_PROTO_ICMP 1u
#define IP_PROTO_TCP  6u
#define IP_PROTO_UDP  17u

#define ARP_CACHE_MAX 16u

typedef struct {
    uint8_t  dst[6];
    uint8_t  src[6];
    uint16_t type;
} __attribute__((packed)) eth_hdr_t;

typedef struct {
    uint16_t htype;
    uint16_t ptype;
    uint8_t  hlen;
    uint8_t  plen;
    uint16_t oper;
    uint8_t  sha[6];
    uint32_t spa;
    uint8_t  tha[6];
    uint32_t tpa;
} __attribute__((packed)) arp_hdr_t;

typedef struct {
    uint8_t  ihl_ver;
    uint8_t  tos;
    uint16_t tot_len;
    uint16_t id;
    uint16_t frag_off;
    uint8_t  ttl;
    uint8_t  proto;
    uint16_t check;
    uint32_t saddr;
    uint32_t daddr;
} __attribute__((packed)) ipv4_hdr_t;

typedef struct {
    uint8_t  type;
    uint8_t  code;
    uint16_t check;
    uint16_t id;
    uint16_t seq;
} __attribute__((packed)) icmp_hdr_t;

typedef struct {
    uint16_t sport;
    uint16_t dport;
    uint16_t len;
    uint16_t check;
} __attribute__((packed)) udp_hdr_t;

typedef struct {
    uint16_t sport;
    uint16_t dport;
    uint32_t seq;
    uint32_t ack;
    uint8_t  data_off;
    uint8_t  flags;
    uint16_t window;
    uint16_t check;
    uint16_t urgent;
} __attribute__((packed)) tcp_hdr_t;

#define TCP_FIN 0x01u
#define TCP_SYN 0x02u
#define TCP_RST 0x04u
#define TCP_PSH 0x08u
#define TCP_ACK 0x10u

typedef struct {
    uint32_t ip;
    uint8_t  mac[6];
    bool     valid;
} arp_entry_t;

static uint16_t htons(uint16_t x) { return (uint16_t)((x >> 8) | (x << 8)); }
static uint16_t ntohs(uint16_t x) { return htons(x); }
static uint32_t htonl(uint32_t x)
{
    return ((x & 0x000000FFu) << 24) | ((x & 0x0000FF00u) << 8) |
           ((x & 0x00FF0000u) >> 8)  | ((x & 0xFF000000u) >> 24);
}
static uint32_t ntohl(uint32_t x) { return htonl(x); }

static net_status_t net_st;
static arp_entry_t  arp_cache[ARP_CACHE_MAX];
static uint16_t     ip_next_id = 1u;
static uint32_t     last_bps_ms = 0u;
static uint32_t     prev_rx_bytes = 0u;
static uint32_t     prev_tx_bytes = 0u;

/* Состояние ожидающих запросов */
static volatile bool     icmp_got_reply = false;
static volatile uint16_t icmp_wait_seq  = 0u;
static volatile uint32_t icmp_wait_ip   = 0u;

static volatile bool     dhcp_got_pkt   = false;
static volatile uint8_t  dhcp_msg_type  = 0u;
static volatile uint32_t dhcp_yiaddr    = 0u;
static volatile uint32_t dhcp_siaddr    = 0u;
static volatile uint32_t dhcp_opt_mask  = 0u;
static volatile uint32_t dhcp_opt_gw    = 0u;
static volatile uint32_t dhcp_opt_dns   = 0u;
static uint32_t          dhcp_xid       = 0x48525A32u;

static volatile bool     dns_got_reply  = false;
static volatile uint16_t dns_wait_id    = 0u;
static volatile uint32_t dns_result_ip  = 0u;

/* Состояние активного TCP-соединения */
typedef enum {
    TCP_CLOSED = 0,
    TCP_SYN_SENT,
    TCP_ESTABLISHED,
    TCP_FIN_WAIT
} tcp_state_t;

static struct {
    volatile tcp_state_t state;
    uint32_t remote_ip;
    uint16_t local_port;
    uint16_t remote_port;
    uint32_t my_seq;
    uint32_t peer_seq;
    uint8_t *rx_buf;
    uint32_t rx_len;
    uint32_t rx_cap;
    volatile bool remote_closed;
    volatile bool reset_received;
} tcp_sock;

static uint16_t inet_checksum(const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0u;
    while (len > 1u) {
        sum += ((uint32_t)p[0] << 8) | p[1];
        p += 2;
        len -= 2u;
    }
    if (len == 1u) {
        sum += ((uint32_t)p[0] << 8);
    }
    while ((sum >> 16) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (uint16_t)(~sum);
}

static uint16_t tcp_checksum(uint32_t saddr_be, uint32_t daddr_be,
                             const uint8_t *tcp_seg, uint16_t tcp_len)
{
    uint32_t sum = 0u;
    uint16_t i;

    sum += (saddr_be >> 16) & 0xFFFFu;
    sum += saddr_be & 0xFFFFu;
    sum += (daddr_be >> 16) & 0xFFFFu;
    sum += daddr_be & 0xFFFFu;
    sum += htons((uint16_t)IP_PROTO_TCP);
    sum += htons(tcp_len);

    for (i = 0u; i + 1u < tcp_len; i += 2u) {
        sum += ((uint32_t)tcp_seg[i] << 8) | tcp_seg[i + 1u];
    }
    if ((tcp_len & 1u) != 0u) {
        sum += ((uint32_t)tcp_seg[tcp_len - 1u] << 8);
    }
    while ((sum >> 16) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return htons((uint16_t)(~sum));
}

uint32_t net_make_ip(uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | d;
}

void net_format_ip(uint32_t ip, char *buf, size_t size)
{
    ksnprintf(buf, size, "%u.%u.%u.%u",
              (ip >> 24) & 0xFFu, (ip >> 16) & 0xFFu,
              (ip >> 8) & 0xFFu, ip & 0xFFu);
}

bool net_parse_ip(const char *str, uint32_t *out_ip)
{
    uint32_t parts[4];
    int idx = 0;
    const char *p = str;

    if (str == NULL || out_ip == NULL) return false;
    while (*p != '\0' && idx < 4) {
        uint32_t val = 0u;
        int digits = 0;
        while (*p >= '0' && *p <= '9') {
            val = val * 10u + (uint32_t)(*p - '0');
            digits++;
            p++;
        }
        if (digits == 0 || val > 255u) return false;
        parts[idx++] = val;
        if (idx < 4) {
            if (*p != '.') return false;
            p++;
        }
    }
    if (idx != 4 || *p != '\0') return false;
    *out_ip = net_make_ip((uint8_t)parts[0], (uint8_t)parts[1],
                          (uint8_t)parts[2], (uint8_t)parts[3]);
    return true;
}

static void arp_put(uint32_t ip, const uint8_t mac[6])
{
    uint32_t i;
    int32_t free_slot = -1;
    for (i = 0u; i < ARP_CACHE_MAX; i++) {
        if (arp_cache[i].valid && arp_cache[i].ip == ip) {
            memcpy(arp_cache[i].mac, mac, 6u);
            return;
        }
        if (!arp_cache[i].valid && free_slot < 0) free_slot = (int32_t)i;
    }
    if (free_slot < 0) free_slot = 0;
    arp_cache[free_slot].ip = ip;
    memcpy(arp_cache[free_slot].mac, mac, 6u);
    arp_cache[free_slot].valid = true;
}

static bool arp_lookup(uint32_t ip, uint8_t out_mac[6])
{
    uint32_t i;
    for (i = 0u; i < ARP_CACHE_MAX; i++) {
        if (arp_cache[i].valid && arp_cache[i].ip == ip) {
            memcpy(out_mac, arp_cache[i].mac, 6u);
            return true;
        }
    }
    return false;
}

static bool net_tx_eth(const uint8_t dst_mac[6], uint16_t ethertype,
                       const void *payload, uint16_t plen)
{
    uint8_t frame[1514];
    eth_hdr_t *eth = (eth_hdr_t *)frame;
    if (!net_st.nic_present || plen > 1500u) return false;

    memcpy(eth->dst, dst_mac, 6u);
    memcpy(eth->src, net_st.mac, 6u);
    eth->type = htons(ethertype);
    memcpy(frame + sizeof(eth_hdr_t), payload, plen);

    net_st.tx_packets++;
    net_st.tx_bytes += (uint32_t)(sizeof(eth_hdr_t) + plen);
    return rtl8139_send_packet(frame, (uint16_t)(sizeof(eth_hdr_t) + plen));
}

static void arp_send_request(uint32_t target_ip)
{
    arp_hdr_t arp;
    static const uint8_t bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    arp.htype = htons(1u);
    arp.ptype = htons(0x0800u);
    arp.hlen  = 6u;
    arp.plen  = 4u;
    arp.oper  = htons(1u);
    memcpy(arp.sha, net_st.mac, 6u);
    arp.spa   = htonl(net_st.ip);
    memset(arp.tha, 0, 6u);
    arp.tpa   = htonl(target_ip);
    net_tx_eth(bcast, ETH_TYPE_ARP, &arp, (uint16_t)sizeof(arp));
}

static bool arp_resolve(uint32_t target_ip, uint8_t out_mac[6])
{
    uint32_t start;
    if (target_ip == 0xFFFFFFFFu) {
        memset(out_mac, 0xFF, 6u);
        return true;
    }
    if (arp_lookup(target_ip, out_mac)) return true;

    arp_send_request(target_ip);
    start = timer_get_uptime_ms();
    while ((uint32_t)(timer_get_uptime_ms() - start) < 1200u) {
        net_poll();
        if (arp_lookup(target_ip, out_mac)) return true;
        sleep(10u);
    }
    return false;
}

static bool net_send_ipv4(uint32_t dst_ip, uint8_t proto,
                          const void *payload, uint16_t plen)
{
    uint8_t pkt[1500];
    ipv4_hdr_t *ip = (ipv4_hdr_t *)pkt;
    uint8_t dst_mac[6];
    uint32_t next_hop;

    if (!net_st.nic_present || plen + sizeof(ipv4_hdr_t) > sizeof(pkt)) return false;

    if (dst_ip == 0xFFFFFFFFu) {
        memset(dst_mac, 0xFF, 6u);
    } else {
        if (net_st.ip != 0u && net_st.mask != 0u &&
            (dst_ip & net_st.mask) == (net_st.ip & net_st.mask)) {
            next_hop = dst_ip;
        } else {
            next_hop = (net_st.gateway != 0u) ? net_st.gateway : dst_ip;
        }
        if (!arp_resolve(next_hop, dst_mac)) {
            return false;
        }
    }

    ip->ihl_ver  = 0x45u;
    ip->tos      = 0u;
    ip->tot_len  = htons((uint16_t)(sizeof(ipv4_hdr_t) + plen));
    ip->id       = htons(ip_next_id++);
    ip->frag_off = 0u;
    ip->ttl      = 64u;
    ip->proto    = proto;
    ip->check    = 0u;
    ip->saddr    = htonl(net_st.ip);
    ip->daddr    = htonl(dst_ip);
    ip->check    = htons(inet_checksum(ip, sizeof(ipv4_hdr_t)));

    memcpy(pkt + sizeof(ipv4_hdr_t), payload, plen);
    return net_tx_eth(dst_mac, ETH_TYPE_IPV4, pkt, (uint16_t)(sizeof(ipv4_hdr_t) + plen));
}

static bool net_send_udp(uint32_t dst_ip, uint16_t sport, uint16_t dport,
                         const void *data, uint16_t len)
{
    uint8_t seg[1472];
    udp_hdr_t *udp = (udp_hdr_t *)seg;
    if (len + sizeof(udp_hdr_t) > sizeof(seg)) return false;
    udp->sport = htons(sport);
    udp->dport = htons(dport);
    udp->len   = htons((uint16_t)(sizeof(udp_hdr_t) + len));
    udp->check = 0u; /* Опциональна для IPv4 UDP */
    memcpy(seg + sizeof(udp_hdr_t), data, len);
    return net_send_ipv4(dst_ip, IP_PROTO_UDP, seg, (uint16_t)(sizeof(udp_hdr_t) + len));
}

/* Обработка входящих пакетов */
static void handle_arp(const uint8_t *buf, uint16_t len)
{
    const arp_hdr_t *arp;
    uint32_t spa, tpa;
    uint16_t oper;
    if (len < sizeof(arp_hdr_t)) return;
    arp = (const arp_hdr_t *)buf;
    if (ntohs(arp->htype) != 1u || ntohs(arp->ptype) != 0x0800u) return;

    spa  = ntohl(arp->spa);
    tpa  = ntohl(arp->tpa);
    oper = ntohs(arp->oper);
    arp_put(spa, arp->sha);

    if (oper == 1u && net_st.ip != 0u && tpa == net_st.ip) {
        arp_hdr_t reply;
        reply.htype = htons(1u);
        reply.ptype = htons(0x0800u);
        reply.hlen  = 6u;
        reply.plen  = 4u;
        reply.oper  = htons(2u);
        memcpy(reply.sha, net_st.mac, 6u);
        reply.spa   = htonl(net_st.ip);
        memcpy(reply.tha, arp->sha, 6u);
        reply.tpa   = arp->spa;
        net_tx_eth(arp->sha, ETH_TYPE_ARP, &reply, (uint16_t)sizeof(reply));
    }
}

static void handle_icmp(uint32_t src_ip, const uint8_t *buf, uint16_t len)
{
    const icmp_hdr_t *icmp;
    if (len < sizeof(icmp_hdr_t)) return;
    icmp = (const icmp_hdr_t *)buf;

    if (icmp->type == 0u) {
        if (src_ip == icmp_wait_ip && ntohs(icmp->seq) == icmp_wait_seq) {
            icmp_got_reply = true;
        }
    } else if (icmp->type == 8u && net_st.ip != 0u) {
        uint8_t reply[1480];
        icmp_hdr_t *r = (icmp_hdr_t *)reply;
        if (len > sizeof(reply)) return;
        memcpy(reply, buf, len);
        r->type  = 0u;
        r->check = 0u;
        r->check = htons(inet_checksum(reply, len));
        net_send_ipv4(src_ip, IP_PROTO_ICMP, reply, len);
    }
}

static void handle_dhcp(const uint8_t *buf, uint16_t len)
{
    uint32_t pos = 240u;
    if (len < 244u) return;
    if (buf[0] != 2u) return; /* BOOTREPLY */
    if (((uint32_t)buf[4] << 24 | (uint32_t)buf[5] << 16 |
         (uint32_t)buf[6] << 8  | buf[7]) != dhcp_xid) {
        return;
    }
    if (buf[236] != 99u || buf[237] != 130u || buf[238] != 83u || buf[239] != 99u) {
        return;
    }

    dhcp_yiaddr = ((uint32_t)buf[16] << 24) | ((uint32_t)buf[17] << 16) |
                  ((uint32_t)buf[18] << 8)  | buf[19];
    dhcp_siaddr = ((uint32_t)buf[20] << 24) | ((uint32_t)buf[21] << 16) |
                  ((uint32_t)buf[22] << 8)  | buf[23];
    dhcp_msg_type = 0u;

    while (pos < len) {
        uint8_t opt = buf[pos++];
        uint8_t olen;
        if (opt == 0u) continue;
        if (opt == 255u) break;
        if (pos >= len) break;
        olen = buf[pos++];
        if (pos + olen > len) break;

        if (opt == 53u && olen >= 1u) {
            dhcp_msg_type = buf[pos];
        } else if (opt == 1u && olen >= 4u) {
            dhcp_opt_mask = ((uint32_t)buf[pos] << 24) | ((uint32_t)buf[pos + 1] << 16) |
                            ((uint32_t)buf[pos + 2] << 8) | buf[pos + 3];
        } else if (opt == 3u && olen >= 4u) {
            dhcp_opt_gw = ((uint32_t)buf[pos] << 24) | ((uint32_t)buf[pos + 1] << 16) |
                          ((uint32_t)buf[pos + 2] << 8) | buf[pos + 3];
        } else if (opt == 6u && olen >= 4u) {
            dhcp_opt_dns = ((uint32_t)buf[pos] << 24) | ((uint32_t)buf[pos + 1] << 16) |
                           ((uint32_t)buf[pos + 2] << 8) | buf[pos + 3];
        } else if (opt == 54u && olen >= 4u) {
            dhcp_siaddr = ((uint32_t)buf[pos] << 24) | ((uint32_t)buf[pos + 1] << 16) |
                          ((uint32_t)buf[pos + 2] << 8) | buf[pos + 3];
        }
        pos += olen;
    }
    dhcp_got_pkt = true;
}

static uint32_t dns_skip_name(const uint8_t *buf, uint32_t len, uint32_t off)
{
    while (off < len) {
        uint8_t c = buf[off];
        if (c == 0u) return off + 1u;
        if ((c & 0xC0u) == 0xC0u) return off + 2u;
        off += 1u + c;
    }
    return len;
}

static void handle_dns(const uint8_t *buf, uint16_t len)
{
    uint16_t id, qdcount, ancount;
    uint32_t off = 12u;
    uint16_t i;

    if (len < 12u) return;
    id = ((uint16_t)buf[0] << 8) | buf[1];
    if (id != dns_wait_id) return;

    qdcount = ((uint16_t)buf[4] << 8) | buf[5];
    ancount = ((uint16_t)buf[6] << 8) | buf[7];

    for (i = 0u; i < qdcount && off < len; i++) {
        off = dns_skip_name(buf, len, off);
        off += 4u;
    }
    for (i = 0u; i < ancount && off + 12u <= len; i++) {
        uint16_t rtype, rlen;
        off = dns_skip_name(buf, len, off);
        if (off + 10u > len) break;
        rtype = ((uint16_t)buf[off] << 8) | buf[off + 1];
        rlen  = ((uint16_t)buf[off + 8] << 8) | buf[off + 9];
        off += 10u;
        if (rtype == 1u && rlen == 4u && off + 4u <= len) {
            dns_result_ip = ((uint32_t)buf[off] << 24) | ((uint32_t)buf[off + 1] << 16) |
                            ((uint32_t)buf[off + 2] << 8) | buf[off + 3];
            dns_got_reply = true;
            return;
        }
        off += rlen;
    }
}

static void handle_udp(uint32_t src_ip, const uint8_t *buf, uint16_t len)
{
    const udp_hdr_t *udp;
    uint16_t sport, dport;
    const uint8_t *payload;
    uint16_t plen;

    (void)src_ip;
    if (len < sizeof(udp_hdr_t)) return;
    udp = (const udp_hdr_t *)buf;
    sport = ntohs(udp->sport);
    dport = ntohs(udp->dport);
    payload = buf + sizeof(udp_hdr_t);
    plen = (uint16_t)(len - sizeof(udp_hdr_t));

    if (dport == 68u && sport == 67u) {
        handle_dhcp(payload, plen);
    } else if (sport == 53u) {
        handle_dns(payload, plen);
    }
}

static void tcp_send_segment(uint8_t flags, const uint8_t *data, uint16_t dlen)
{
    uint8_t seg[1460];
    tcp_hdr_t *tcp = (tcp_hdr_t *)seg;
    uint16_t total = (uint16_t)(sizeof(tcp_hdr_t) + dlen);
    if (total > sizeof(seg)) return;

    memset(tcp, 0, sizeof(tcp_hdr_t));
    tcp->sport    = htons(tcp_sock.local_port);
    tcp->dport    = htons(tcp_sock.remote_port);
    tcp->seq      = htonl(tcp_sock.my_seq);
    tcp->ack      = htonl(tcp_sock.peer_seq);
    tcp->data_off = 0x50u; /* 20 bytes */
    tcp->flags    = flags;
    tcp->window   = htons(32768u);
    if (dlen > 0u && data != NULL) {
        memcpy(seg + sizeof(tcp_hdr_t), data, dlen);
    }
    tcp->check = tcp_checksum(htonl(net_st.ip), htonl(tcp_sock.remote_ip), seg, total);

    net_send_ipv4(tcp_sock.remote_ip, IP_PROTO_TCP, seg, total);
    if ((flags & (TCP_SYN | TCP_FIN)) != 0u) tcp_sock.my_seq++;
    tcp_sock.my_seq += dlen;
}

static void handle_tcp(uint32_t src_ip, const uint8_t *buf, uint16_t len)
{
    const tcp_hdr_t *tcp;
    uint16_t hdr_len;
    uint16_t dlen;
    const uint8_t *payload;
    uint32_t seg_seq;

    if (len < sizeof(tcp_hdr_t)) return;
    tcp = (const tcp_hdr_t *)buf;
    if (tcp_sock.state == TCP_CLOSED || src_ip != tcp_sock.remote_ip ||
        ntohs(tcp->dport) != tcp_sock.local_port ||
        ntohs(tcp->sport) != tcp_sock.remote_port) {
        return;
    }

    hdr_len = (uint16_t)(((tcp->data_off >> 4) & 0x0Fu) * 4u);
    if (hdr_len < 20u || hdr_len > len) return;
    payload = buf + hdr_len;
    dlen    = (uint16_t)(len - hdr_len);
    seg_seq = ntohl(tcp->seq);

    if ((tcp->flags & TCP_RST) != 0u) {
        tcp_sock.reset_received = true;
        tcp_sock.remote_closed  = true;
        tcp_sock.state = TCP_CLOSED;
        return;
    }

    if (tcp_sock.state == TCP_SYN_SENT) {
        if ((tcp->flags & (TCP_SYN | TCP_ACK)) == (TCP_SYN | TCP_ACK)) {
            tcp_sock.peer_seq = seg_seq + 1u;
            tcp_sock.state = TCP_ESTABLISHED;
            tcp_send_segment(TCP_ACK, NULL, 0u);
        }
        return;
    }

    if (dlen > 0u && seg_seq == tcp_sock.peer_seq) {
        if (tcp_sock.rx_buf != NULL && tcp_sock.rx_len + dlen <= tcp_sock.rx_cap) {
            memcpy(tcp_sock.rx_buf + tcp_sock.rx_len, payload, dlen);
            tcp_sock.rx_len += dlen;
        }
        tcp_sock.peer_seq += dlen;
        tcp_send_segment(TCP_ACK, NULL, 0u);
    }

    if ((tcp->flags & TCP_FIN) != 0u) {
        tcp_sock.peer_seq++;
        tcp_send_segment(TCP_ACK, NULL, 0u);
        tcp_sock.remote_closed = true;
    }
}

void net_rx_frame(const uint8_t *frame, uint16_t len)
{
    const eth_hdr_t *eth;
    uint16_t etype;
    if (frame == NULL || len < sizeof(eth_hdr_t)) return;

    net_st.rx_packets++;
    net_st.rx_bytes += len;

    eth = (const eth_hdr_t *)frame;
    etype = ntohs(eth->type);

    if (etype == ETH_TYPE_ARP) {
        handle_arp(frame + sizeof(eth_hdr_t), (uint16_t)(len - sizeof(eth_hdr_t)));
    } else if (etype == ETH_TYPE_IPV4) {
        const ipv4_hdr_t *ip;
        uint16_t ihl, tot_len;
        if (len < sizeof(eth_hdr_t) + sizeof(ipv4_hdr_t)) return;
        ip = (const ipv4_hdr_t *)(frame + sizeof(eth_hdr_t));
        ihl = (uint16_t)((ip->ihl_ver & 0x0Fu) * 4u);
        tot_len = ntohs(ip->tot_len);
        if (ihl < 20u || tot_len < ihl || sizeof(eth_hdr_t) + tot_len > len) return;

        arp_put(ntohl(ip->saddr), eth->src);

        {
            const uint8_t *l4 = frame + sizeof(eth_hdr_t) + ihl;
            uint16_t l4_len = (uint16_t)(tot_len - ihl);
            uint32_t saddr = ntohl(ip->saddr);
            if (ip->proto == IP_PROTO_ICMP)      handle_icmp(saddr, l4, l4_len);
            else if (ip->proto == IP_PROTO_UDP)  handle_udp(saddr, l4, l4_len);
            else if (ip->proto == IP_PROTO_TCP)  handle_tcp(saddr, l4, l4_len);
        }
    }
}

void net_poll(void)
{
    uint32_t now = timer_get_uptime_ms();
    if (!net_st.nic_present) return;
    rtl8139_poll();
    if ((uint32_t)(now - last_bps_ms) >= 1000u) {
        net_st.rx_bps = net_st.rx_bytes - prev_rx_bytes;
        net_st.tx_bps = net_st.tx_bytes - prev_tx_bytes;
        prev_rx_bytes = net_st.rx_bytes;
        prev_tx_bytes = net_st.tx_bytes;
        last_bps_ms = now;
    }
}

void net_get_status(net_status_t *out_status)
{
    if (out_status != NULL) *out_status = net_st;
}

static void dhcp_send_packet(uint8_t msg_type, uint32_t req_ip, uint32_t srv_ip)
{
    uint8_t pkt[300];
    uint32_t pos = 240u;
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 1u; /* BOOTREQUEST */
    pkt[1] = 1u; /* Ethernet */
    pkt[2] = 6u;
    pkt[4] = (uint8_t)(dhcp_xid >> 24);
    pkt[5] = (uint8_t)(dhcp_xid >> 16);
    pkt[6] = (uint8_t)(dhcp_xid >> 8);
    pkt[7] = (uint8_t)(dhcp_xid & 0xFFu);
    pkt[10] = 0x80u; /* Broadcast flag */
    memcpy(pkt + 28, net_st.mac, 6u);
    pkt[236] = 99u; pkt[237] = 130u; pkt[238] = 83u; pkt[239] = 99u;

    pkt[pos++] = 53u; pkt[pos++] = 1u; pkt[pos++] = msg_type;
    if (msg_type == 3u) {
        pkt[pos++] = 50u; pkt[pos++] = 4u;
        pkt[pos++] = (uint8_t)(req_ip >> 24);
        pkt[pos++] = (uint8_t)(req_ip >> 16);
        pkt[pos++] = (uint8_t)(req_ip >> 8);
        pkt[pos++] = (uint8_t)(req_ip & 0xFFu);

        pkt[pos++] = 54u; pkt[pos++] = 4u;
        pkt[pos++] = (uint8_t)(srv_ip >> 24);
        pkt[pos++] = (uint8_t)(srv_ip >> 16);
        pkt[pos++] = (uint8_t)(srv_ip >> 8);
        pkt[pos++] = (uint8_t)(srv_ip & 0xFFu);
    }
    pkt[pos++] = 55u; pkt[pos++] = 3u; pkt[pos++] = 1u; pkt[pos++] = 3u; pkt[pos++] = 6u;
    pkt[pos++] = 255u;

    net_send_udp(0xFFFFFFFFu, 68u, 67u, pkt, (uint16_t)pos);
}

bool net_dhcp_renew(void)
{
    uint32_t start;
    uint32_t offered_ip = 0u, srv_ip = 0u;

    if (!net_st.nic_present) return false;

    net_st.ip = 0u;
    dhcp_got_pkt = false;
    dhcp_xid++;
    dhcp_send_packet(1u, 0u, 0u); /* DHCPDISCOVER */

    start = timer_get_uptime_ms();
    while ((uint32_t)(timer_get_uptime_ms() - start) < 2000u) {
        net_poll();
        if (dhcp_got_pkt && dhcp_msg_type == 2u) {
            offered_ip = dhcp_yiaddr;
            srv_ip     = dhcp_siaddr;
            break;
        }
        sleep(10u);
    }

    if (offered_ip == 0u) {
        /* Fallback под VirtualBox NAT если DHCP не ответил в окне загрузки */
        net_st.ip         = net_make_ip(10u, 0u, 2u, 15u);
        net_st.mask       = net_make_ip(255u, 255u, 255u, 0u);
        net_st.gateway    = net_make_ip(10u, 0u, 2u, 2u);
        net_st.dns        = net_make_ip(10u, 0u, 2u, 3u);
        net_st.dhcp_bound = false;
        klog("[NET] DHCP timeout — using VirtualBox NAT fallback 10.0.2.15\n");
        return false;
    }

    dhcp_got_pkt = false;
    dhcp_send_packet(3u, offered_ip, srv_ip); /* DHCPREQUEST */
    start = timer_get_uptime_ms();
    while ((uint32_t)(timer_get_uptime_ms() - start) < 2000u) {
        net_poll();
        if (dhcp_got_pkt && dhcp_msg_type == 5u) {
            net_st.ip         = dhcp_yiaddr;
            net_st.mask       = dhcp_opt_mask ? dhcp_opt_mask : net_make_ip(255u, 255u, 255u, 0u);
            net_st.gateway    = dhcp_opt_gw   ? dhcp_opt_gw   : net_make_ip(10u, 0u, 2u, 2u);
            net_st.dns        = dhcp_opt_dns  ? dhcp_opt_dns  : net_make_ip(10u, 0u, 2u, 3u);
            net_st.dhcp_bound = true;
            net_st.link_up    = true;
            {
                char ip_s[20], gw_s[20];
                net_format_ip(net_st.ip, ip_s, sizeof(ip_s));
                net_format_ip(net_st.gateway, gw_s, sizeof(gw_s));
                klog("[NET] DHCP bound: IP=%s GW=%s\n", ip_s, gw_s);
            }
            return true;
        }
        sleep(10u);
    }
    return false;
}

int32_t net_ping(uint32_t dst_ip, uint32_t timeout_ms)
{
    uint8_t pkt[40];
    icmp_hdr_t *icmp = (icmp_hdr_t *)pkt;
    uint32_t start;

    if (!net_st.nic_present) return -1;

    memset(pkt, 0x48, sizeof(pkt));
    icmp->type  = 8u;
    icmp->code  = 0u;
    icmp->id    = htons(0x484Fu);
    icmp_wait_seq++;
    icmp->seq   = htons(icmp_wait_seq);
    icmp->check = 0u;
    icmp->check = htons(inet_checksum(pkt, sizeof(pkt)));

    icmp_wait_ip   = dst_ip;
    icmp_got_reply = false;
    start = timer_get_uptime_ms();
    if (!net_send_ipv4(dst_ip, IP_PROTO_ICMP, pkt, sizeof(pkt))) {
        return -1;
    }

    while ((uint32_t)(timer_get_uptime_ms() - start) < timeout_ms) {
        net_poll();
        if (icmp_got_reply) {
            return (int32_t)(timer_get_uptime_ms() - start);
        }
        sleep(5u);
    }
    return -1;
}

bool net_dns_resolve(const char *hostname, uint32_t *out_ip)
{
    uint8_t q[256];
    uint32_t pos = 12u;
    const char *p = hostname;
    uint32_t start;

    if (hostname == NULL || out_ip == NULL) return false;
    if (net_parse_ip(hostname, out_ip)) return true;
    if (strcmp(hostname, "localhost") == 0) {
        *out_ip = net_make_ip(127u, 0u, 0u, 1u);
        return true;
    }
    if (!net_st.nic_present || net_st.dns == 0u) return false;

    memset(q, 0, sizeof(q));
    dns_wait_id++;
    q[0] = (uint8_t)(dns_wait_id >> 8);
    q[1] = (uint8_t)(dns_wait_id & 0xFFu);
    q[2] = 0x01u; /* Recursion Desired */
    q[5] = 0x01u; /* QDCOUNT = 1 */

    while (*p != '\0' && pos + 66u < sizeof(q)) {
        const char *dot = strchr(p, '.');
        size_t llen = (dot != NULL) ? (size_t)(dot - p) : strlen(p);
        if (llen == 0u || llen > 63u) return false;
        q[pos++] = (uint8_t)llen;
        memcpy(q + pos, p, llen);
        pos += (uint32_t)llen;
        if (dot == NULL) break;
        p = dot + 1;
    }
    q[pos++] = 0u;
    q[pos++] = 0u; q[pos++] = 1u; /* QTYPE = A */
    q[pos++] = 0u; q[pos++] = 1u; /* QCLASS = IN */

    dns_got_reply = false;
    dns_result_ip = 0u;
    if (!net_send_udp(net_st.dns, 53053u, 53u, q, (uint16_t)pos)) {
        return false;
    }

    start = timer_get_uptime_ms();
    while ((uint32_t)(timer_get_uptime_ms() - start) < 2500u) {
        net_poll();
        if (dns_got_reply && dns_result_ip != 0u) {
            *out_ip = dns_result_ip;
            return true;
        }
        sleep(10u);
    }
    return false;
}

static bool parse_http_url(const char *url, char *host, size_t host_sz,
                           uint16_t *out_port, char *path, size_t path_sz)
{
    const char *p = url;
    const char *slash, *colon;
    size_t hlen;

    if (strncmp(p, "http://", 7u) == 0) p += 7;
    else if (strncmp(p, "https://", 8u) == 0) return false; /* HTTPS TLS не поддерживается в HTTP/1.1 клиенте */

    slash = strchr(p, '/');
    hlen  = (slash != NULL) ? (size_t)(slash - p) : strlen(p);
    if (hlen == 0u || hlen >= host_sz) return false;
    memcpy(host, p, hlen);
    host[hlen] = '\0';

    *out_port = 80u;
    colon = strchr(host, ':');
    if (colon != NULL) {
        *out_port = (uint16_t)atoi(colon + 1);
        *((char *)(uintptr_t)colon) = '\0';
        if (*out_port == 0u) *out_port = 80u;
    }

    if (slash != NULL) {
        strncpy(path, slash, path_sz - 1u);
        path[path_sz - 1u] = '\0';
    } else {
        strcpy(path, "/");
    }
    return true;
}

bool net_http_get(const char *url, http_response_t *out_resp,
                  net_progress_cb_t progress_cb, void *ctx)
{
    char host[128], path[192], req[512];
    uint16_t port = 80u;
    uint32_t dst_ip = 0u;
    uint32_t start;

    if (out_resp == NULL || url == NULL) return false;
    memset(out_resp, 0, sizeof(*out_resp));

    if (!net_st.nic_present) {
        strcpy(out_resp->error, "Network adapter RTL8139 not present.");
        return false;
    }
    if (!parse_http_url(url, host, sizeof(host), &port, path, sizeof(path))) {
        strcpy(out_resp->error, "Unsupported URL (only http:// supported in HorizonNet).");
        return false;
    }
    if (!net_dns_resolve(host, &dst_ip)) {
        strcpy(out_resp->error, "DNS resolution failed.");
        return false;
    }

    memset(&tcp_sock, 0, sizeof(tcp_sock));
    tcp_sock.rx_cap = 131072u; /* 128 КБ буфер приёма */
    tcp_sock.rx_buf = (uint8_t *)kmalloc(tcp_sock.rx_cap);
    if (tcp_sock.rx_buf == NULL) {
        strcpy(out_resp->error, "Out of memory.");
        return false;
    }

    tcp_sock.remote_ip   = dst_ip;
    tcp_sock.local_port  = (uint16_t)(49152u + (timer_get_uptime_ms() % 10000u));
    tcp_sock.remote_port = port;
    tcp_sock.my_seq      = 0x1000u + timer_get_uptime_ms();
    tcp_sock.state       = TCP_SYN_SENT;

    tcp_send_segment(TCP_SYN, NULL, 0u);
    start = timer_get_uptime_ms();
    while (tcp_sock.state == TCP_SYN_SENT &&
           (uint32_t)(timer_get_uptime_ms() - start) < 3500u) {
        net_poll();
        sleep(10u);
    }

    if (tcp_sock.state != TCP_ESTABLISHED) {
        kfree(tcp_sock.rx_buf);
        tcp_sock.rx_buf = NULL;
        tcp_sock.state = TCP_CLOSED;
        strcpy(out_resp->error, "TCP connection timeout.");
        return false;
    }

    ksnprintf(req, sizeof(req),
              "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: HorizonOS/2.0\r\nConnection: close\r\n\r\n",
              path, host);
    tcp_send_segment(TCP_PSH | TCP_ACK, (const uint8_t *)req, (uint16_t)strlen(req));

    start = timer_get_uptime_ms();
    while (!tcp_sock.remote_closed &&
           (uint32_t)(timer_get_uptime_ms() - start) < 5500u) {
        net_poll();
        if (progress_cb != NULL && tcp_sock.rx_len > 0u) {
            progress_cb(tcp_sock.rx_len, 0u, ctx);
        }
        sleep(15u);
    }

    tcp_send_segment(TCP_FIN | TCP_ACK, NULL, 0u);
    tcp_sock.state = TCP_CLOSED;

    if (tcp_sock.rx_len == 0u) {
        kfree(tcp_sock.rx_buf);
        tcp_sock.rx_buf = NULL;
        strcpy(out_resp->error, "Empty HTTP response.");
        return false;
    }

    /* Разделяем заголовки HTTP и тело ответа */
    tcp_sock.rx_buf[tcp_sock.rx_len < tcp_sock.rx_cap ? tcp_sock.rx_len : tcp_sock.rx_cap - 1u] = '\0';
    {
        char *hdr_end = strstr((char *)tcp_sock.rx_buf, "\r\n\r\n");
        char *sp = strchr((char *)tcp_sock.rx_buf, ' ');
        if (sp != NULL) out_resp->status_code = atoi(sp + 1);
        else out_resp->status_code = 200;

        if (hdr_end != NULL) {
            uint32_t hdr_bytes = (uint32_t)(hdr_end + 4 - (char *)tcp_sock.rx_buf);
            uint32_t blen = tcp_sock.rx_len - hdr_bytes;
            out_resp->body = (uint8_t *)kmalloc(blen + 1u);
            if (out_resp->body != NULL) {
                memcpy(out_resp->body, tcp_sock.rx_buf + hdr_bytes, blen);
                out_resp->body[blen] = '\0';
                out_resp->body_len = blen;
            }
        } else {
            out_resp->body = (uint8_t *)kmalloc(tcp_sock.rx_len + 1u);
            if (out_resp->body != NULL) {
                memcpy(out_resp->body, tcp_sock.rx_buf, tcp_sock.rx_len);
                out_resp->body[tcp_sock.rx_len] = '\0';
                out_resp->body_len = tcp_sock.rx_len;
            }
        }
        out_resp->ok = (out_resp->body != NULL);
        if (progress_cb != NULL) {
            progress_cb(out_resp->body_len, out_resp->body_len, ctx);
        }
    }

    kfree(tcp_sock.rx_buf);
    tcp_sock.rx_buf = NULL;
    return out_resp->ok;
}

void net_http_free(http_response_t *resp)
{
    if (resp != NULL && resp->body != NULL) {
        kfree(resp->body);
        resp->body = NULL;
        resp->body_len = 0u;
    }
}

void net_init(void)
{
    memset(&net_st, 0, sizeof(net_st));
    memset(arp_cache, 0, sizeof(arp_cache));
    memset(&tcp_sock, 0, sizeof(tcp_sock));

    net_st.nic_present = rtl8139_init();
    if (net_st.nic_present) {
        rtl8139_get_mac(net_st.mac);
        net_st.link_up = true;
        net_dhcp_renew();
    }
    last_bps_ms = timer_get_uptime_ms();
}
