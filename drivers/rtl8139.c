/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * drivers/rtl8139.c — Драйверы Ethernet: Realtek RTL8139 (10EC:8139) и AMD PCnet-FAST III (1022:2000, VirtualBox)
 */

#include "net.h"
#include "pci.h"
#include "idt.h"
#include "io.h"
#include "serial.h"
#include "string.h"

#define RTL_VENDOR_ID   0x10ECu
#define RTL_DEVICE_ID   0x8139u
#define PCNET_VENDOR_ID 0x1022u
#define PCNET_DEVICE_ID 0x2000u

/* Регистры RTL8139 */
#define RTL_REG_MAC0     0x00u
#define RTL_REG_TSD0     0x10u
#define RTL_REG_TSAD0    0x20u
#define RTL_REG_RBSTART  0x30u
#define RTL_REG_CMD      0x37u
#define RTL_REG_CAPR     0x38u
#define RTL_REG_IMR      0x3Cu
#define RTL_REG_ISR      0x3Eu
#define RTL_REG_RCR      0x44u
#define RTL_REG_CONFIG1  0x52u

/* Регистры PCnet-FAST III (32-bit DWIO) */
#define PCNET_RDP32      0x10u
#define PCNET_RAP32      0x14u
#define PCNET_RST32      0x18u
#define PCNET_BDP32      0x1Cu

#define RX_BUF_SIZE      8192u
#define RX_ALLOC_SIZE    (RX_BUF_SIZE + 16u + 1536u)
#define TX_BUF_MAX       1792u
#define PCNET_RING_CNT   8u

typedef enum {
    NIC_NONE = 0,
    NIC_RTL8139,
    NIC_PCNET
} nic_type_t;

typedef struct {
    uint16_t mode;
    uint8_t  rlen;
    uint8_t  tlen;
    uint8_t  padr[6];
    uint16_t reserved;
    uint32_t ladrf[2];
    uint32_t rdra;
    uint32_t tdra;
} __attribute__((packed, aligned(4))) pcnet_init_blk_t;

typedef struct {
    uint32_t addr;
    int16_t  length;
    uint16_t status;
    uint32_t misc;
    uint32_t reserved;
} __attribute__((packed, aligned(16))) pcnet_desc_t;

static nic_type_t active_nic = NIC_NONE;
static uint16_t   io_base    = 0u;
static uint8_t    nic_mac[6];
static uint8_t    tx_cur     = 0u;
static uint16_t   rx_offset  = 0u;

/* Буферы RTL8139 / PCnet (в .bss, 1:1 физические адреса) */
static uint8_t          rx_ring[RX_ALLOC_SIZE] __attribute__((aligned(32)));
static uint8_t          tx_bufs[8][TX_BUF_MAX] __attribute__((aligned(32)));
static uint8_t          pcnet_rx_bufs[PCNET_RING_CNT][TX_BUF_MAX] __attribute__((aligned(32)));
static pcnet_init_blk_t pcnet_init_blk __attribute__((aligned(32)));
static pcnet_desc_t     pcnet_rx_ring[PCNET_RING_CNT] __attribute__((aligned(32)));
static pcnet_desc_t     pcnet_tx_ring[PCNET_RING_CNT] __attribute__((aligned(32)));
static uint8_t          pcnet_rx_idx = 0u;
static uint8_t          pcnet_tx_idx = 0u;

/* ---- Вспомогательные функции PCnet 32-bit ---- */
static uint32_t pcnet_csr_read(uint32_t csr)
{
    outl((uint16_t)(io_base + PCNET_RAP32), csr);
    return inl((uint16_t)(io_base + PCNET_RDP32));
}

static void pcnet_csr_write(uint32_t csr, uint32_t val)
{
    outl((uint16_t)(io_base + PCNET_RAP32), csr);
    outl((uint16_t)(io_base + PCNET_RDP32), val);
}

static void pcnet_bcr_write(uint32_t bcr, uint32_t val)
{
    outl((uint16_t)(io_base + PCNET_RAP32), bcr);
    outl((uint16_t)(io_base + PCNET_BDP32), val);
}

static void rtl8139_drain_rx(void)
{
    while ((inb((uint16_t)(io_base + RTL_REG_CMD)) & 0x01u) == 0u) {
        uint16_t *hdr = (uint16_t *)(rx_ring + rx_offset);
        uint16_t status = hdr[0];
        uint16_t length = hdr[1];

        if ((status & 0x0001u) == 0u || length < 4u || length > 1536u) {
            rx_offset = 0u;
            outw((uint16_t)(io_base + RTL_REG_CAPR), (uint16_t)(rx_offset - 16u));
            break;
        }

        net_rx_frame(rx_ring + rx_offset + 4u, (uint16_t)(length - 4u));

        rx_offset = (uint16_t)((rx_offset + length + 4u + 3u) & ~3u);
        if (rx_offset >= RX_BUF_SIZE) rx_offset %= RX_BUF_SIZE;
        outw((uint16_t)(io_base + RTL_REG_CAPR), (uint16_t)(rx_offset - 16u));
    }
}

static void pcnet_drain_rx(void)
{
    uint32_t guard = PCNET_RING_CNT;
    while (guard-- > 0u && (pcnet_rx_ring[pcnet_rx_idx].status & 0x8000u) == 0u) {
        uint16_t st = pcnet_rx_ring[pcnet_rx_idx].status;
        uint32_t len = pcnet_rx_ring[pcnet_rx_idx].misc & 0x0FFFu;
        if ((st & 0x4000u) == 0u && len > 4u && len <= 1522u) {
            net_rx_frame(pcnet_rx_bufs[pcnet_rx_idx], (uint16_t)(len - 4u));
        }
        pcnet_rx_ring[pcnet_rx_idx].length = (int16_t)(-1536);
        pcnet_rx_ring[pcnet_rx_idx].misc   = 0u;
        pcnet_rx_ring[pcnet_rx_idx].status = 0x8000u;
        pcnet_rx_idx = (uint8_t)((pcnet_rx_idx + 1u) % PCNET_RING_CNT);
    }
}

static void nic_irq_handler(registers_t *regs)
{
    (void)regs;
    if (active_nic == NIC_RTL8139) {
        uint16_t status = inw((uint16_t)(io_base + RTL_REG_ISR));
        outw((uint16_t)(io_base + RTL_REG_ISR), status);
        if ((status & 0x0001u) != 0u) rtl8139_drain_rx();
    } else if (active_nic == NIC_PCNET) {
        uint32_t csr0 = pcnet_csr_read(0u);
        pcnet_csr_write(0u, csr0 | 0x0400u); /* Ack RINT / TINT / IDON */
        pcnet_drain_rx();
    }
}

static bool init_rtl8139_hw(const pci_device_t *nic)
{
    uint32_t cmd, i, guard = 100000u;
    io_base = (uint16_t)(nic->bar[0] & 0xFFFCu);
    if (io_base == 0u) return false;

    cmd = pci_config_read32(nic->bus, nic->slot, nic->func, 0x04u);
    pci_config_write32(nic->bus, nic->slot, nic->func, 0x04u, cmd | 0x0005u);

    outb((uint16_t)(io_base + RTL_REG_CONFIG1), 0x00u);
    outb((uint16_t)(io_base + RTL_REG_CMD), 0x10u);
    while ((inb((uint16_t)(io_base + RTL_REG_CMD)) & 0x10u) != 0u && guard-- > 0u) io_wait();

    memset(rx_ring, 0, sizeof(rx_ring));
    rx_offset = 0u; tx_cur = 0u;

    outl((uint16_t)(io_base + RTL_REG_RBSTART), (uint32_t)(uintptr_t)rx_ring);
    outw((uint16_t)(io_base + RTL_REG_IMR), 0x0005u);
    outl((uint16_t)(io_base + RTL_REG_RCR), 0x0000008Fu);
    outb((uint16_t)(io_base + RTL_REG_CMD), 0x0Cu);

    for (i = 0u; i < 6u; i++) nic_mac[i] = inb((uint16_t)(io_base + RTL_REG_MAC0 + i));

    if (nic->irq_line < 16u && nic->irq_line > 0u) {
        register_interrupt_handler((uint8_t)(IRQ0 + nic->irq_line), nic_irq_handler);
        pic_clear_mask(nic->irq_line);
    }

    active_nic = NIC_RTL8139;
    klog("[NET] RTL8139 ready (IO=0x%04X, IRQ=%u, MAC=%02X:%02X:%02X:%02X:%02X:%02X)\n",
         io_base, nic->irq_line, nic_mac[0], nic_mac[1], nic_mac[2], nic_mac[3], nic_mac[4], nic_mac[5]);
    return true;
}

static bool init_pcnet_hw(const pci_device_t *nic)
{
    uint32_t cmd, i, guard = 100000u;
    io_base = (uint16_t)(nic->bar[0] & 0xFFFCu);
    if (io_base == 0u) return false;

    cmd = pci_config_read32(nic->bus, nic->slot, nic->func, 0x04u);
    pci_config_write32(nic->bus, nic->slot, nic->func, 0x04u, cmd | 0x0005u);

    /* Сброс контроллера и переключение в 32-bit DWIO + SWSTYLE=2 */
    (void)inl((uint16_t)(io_base + PCNET_RST32));
    (void)inw((uint16_t)(io_base + 0x14u));
    outl((uint16_t)(io_base + PCNET_RDP32), 0u);
    pcnet_bcr_write(20u, 0x0102u);

    for (i = 0u; i < 6u; i++) nic_mac[i] = inb((uint16_t)(io_base + i));

    memset(pcnet_rx_ring, 0, sizeof(pcnet_rx_ring));
    memset(pcnet_tx_ring, 0, sizeof(pcnet_tx_ring));
    for (i = 0u; i < PCNET_RING_CNT; i++) {
        pcnet_rx_ring[i].addr   = (uint32_t)(uintptr_t)pcnet_rx_bufs[i];
        pcnet_rx_ring[i].length = (int16_t)(-1536);
        pcnet_rx_ring[i].status = 0x8000u;

        pcnet_tx_ring[i].addr   = (uint32_t)(uintptr_t)tx_bufs[i];
        pcnet_tx_ring[i].status = 0u;
    }
    pcnet_rx_idx = 0u;
    pcnet_tx_idx = 0u;

    memset(&pcnet_init_blk, 0, sizeof(pcnet_init_blk));
    pcnet_init_blk.mode = 0x0000u;
    pcnet_init_blk.rlen = 3u << 4; /* 2^3 = 8 */
    pcnet_init_blk.tlen = 3u << 4; /* 2^3 = 8 */
    memcpy(pcnet_init_blk.padr, nic_mac, 6u);
    pcnet_init_blk.rdra = (uint32_t)(uintptr_t)pcnet_rx_ring;
    pcnet_init_blk.tdra = (uint32_t)(uintptr_t)pcnet_tx_ring;

    {
        uint32_t init_addr = (uint32_t)(uintptr_t)&pcnet_init_blk;
        pcnet_csr_write(1u, init_addr & 0xFFFFu);
        pcnet_csr_write(2u, (init_addr >> 16) & 0xFFFFu);
    }
    pcnet_csr_write(0u, 0x0001u); /* INIT */
    while ((pcnet_csr_read(0u) & 0x0100u) == 0u && guard-- > 0u) io_wait();
    pcnet_csr_write(0u, 0x0142u); /* Clear IDON + IENA + STRT */

    if (nic->irq_line < 16u && nic->irq_line > 0u) {
        register_interrupt_handler((uint8_t)(IRQ0 + nic->irq_line), nic_irq_handler);
        pic_clear_mask(nic->irq_line);
    }

    active_nic = NIC_PCNET;
    klog("[NET] AMD PCnet-FAST III ready (IO=0x%04X, IRQ=%u, MAC=%02X:%02X:%02X:%02X:%02X:%02X)\n",
         io_base, nic->irq_line, nic_mac[0], nic_mac[1], nic_mac[2], nic_mac[3], nic_mac[4], nic_mac[5]);
    return true;
}

bool rtl8139_init(void)
{
    uint32_t cnt = pci_get_device_count(), i;
    const pci_device_t *rtl = NULL;
    const pci_device_t *pcnet = NULL;

    for (i = 0u; i < cnt; i++) {
        const pci_device_t *d = pci_get_device(i);
        if (d->vendor_id == RTL_VENDOR_ID && d->device_id == RTL_DEVICE_ID) rtl = d;
        else if (d->vendor_id == PCNET_VENDOR_ID && d->device_id == PCNET_DEVICE_ID) pcnet = d;
    }

    if (rtl != NULL)   return init_rtl8139_hw(rtl);
    if (pcnet != NULL) return init_pcnet_hw(pcnet);

    klog("[NET] No supported Ethernet NIC (RTL8139 / PCnet-FAST III) found\n");
    return false;
}

bool rtl8139_is_present(void) { return active_nic != NIC_NONE; }

void rtl8139_get_mac(uint8_t out_mac[6])
{
    if (out_mac != NULL) memcpy(out_mac, nic_mac, 6u);
}

void rtl8139_poll(void)
{
    if (active_nic == NIC_RTL8139) rtl8139_drain_rx();
    else if (active_nic == NIC_PCNET) pcnet_drain_rx();
}

bool rtl8139_send_packet(const void *data, uint16_t len)
{
    uint16_t pad_len;

    if (active_nic == NIC_NONE || data == NULL || len == 0u || len > 1514u) return false;
    pad_len = (len < 60u) ? 60u : len;

    if (active_nic == NIC_RTL8139) {
        uint8_t slot = tx_cur;
        tx_cur = (uint8_t)((tx_cur + 1u) & 3u);
        memset(tx_bufs[slot], 0, pad_len);
        memcpy(tx_bufs[slot], data, len);
        outl((uint16_t)(io_base + RTL_REG_TSAD0 + slot * 4u),
             (uint32_t)(uintptr_t)tx_bufs[slot]);
        outl((uint16_t)(io_base + RTL_REG_TSD0 + slot * 4u),
             (uint32_t)pad_len);
        return true;
    }

    if (active_nic == NIC_PCNET) {
        uint8_t slot = pcnet_tx_idx;
        uint32_t guard = 20000u;
        while ((pcnet_tx_ring[slot].status & 0x8000u) != 0u && guard-- > 0u) io_wait();
        memset(tx_bufs[slot], 0, pad_len);
        memcpy(tx_bufs[slot], data, len);
        pcnet_tx_ring[slot].length = (int16_t)(-pad_len);
        pcnet_tx_ring[slot].misc   = 0u;
        pcnet_tx_ring[slot].status = 0x8300u; /* OWN | STP | ENP */
        pcnet_csr_write(0u, pcnet_csr_read(0u) | 0x0048u); /* IENA | TDMD */
        pcnet_tx_idx = (uint8_t)((pcnet_tx_idx + 1u) % PCNET_RING_CNT);
        return true;
    }
    return false;
}
