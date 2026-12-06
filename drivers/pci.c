/*
 * HorizonOS v1.0 "Aurora"
 * drivers/pci.c — Перечисление устройств на шине PCI
 */

#include "pci.h"
#include "io.h"
#include "string.h"
#include "serial.h"

static pci_device_t pci_devices[PCI_MAX_DEVICES];
static uint32_t     pci_device_count = 0u;

static uint32_t pci_make_address(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    return (uint32_t)(0x80000000u |
                      ((uint32_t)bus << 16) |
                      ((uint32_t)(slot & 0x1Fu) << 11) |
                      ((uint32_t)(func & 0x07u) << 8) |
                      (uint32_t)(offset & 0xFCu));
}

uint32_t pci_config_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    outl(PCI_CONFIG_ADDR, pci_make_address(bus, slot, func, offset));
    return inl(PCI_CONFIG_DATA);
}

uint16_t pci_config_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    uint32_t val = pci_config_read32(bus, slot, func, offset);
    return (uint16_t)((val >> ((offset & 2u) * 8u)) & 0xFFFFu);
}

uint8_t pci_config_read8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    uint32_t val = pci_config_read32(bus, slot, func, offset);
    return (uint8_t)((val >> ((offset & 3u) * 8u)) & 0xFFu);
}

void pci_config_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val)
{
    outl(PCI_CONFIG_ADDR, pci_make_address(bus, slot, func, offset));
    outl(PCI_CONFIG_DATA, val);
}

static void pci_scan_bus(uint8_t bus);

static void pci_check_function(uint8_t bus, uint8_t slot, uint8_t func)
{
    uint16_t vendor = pci_config_read16(bus, slot, func, 0x00u);
    uint16_t device;
    uint8_t class_code, subclass, prog_if, rev, hdr;
    pci_device_t *dev;
    int i;

    if (vendor == 0xFFFFu) {
        return;
    }

    device     = pci_config_read16(bus, slot, func, 0x02u);
    rev        = pci_config_read8(bus, slot, func, 0x08u);
    prog_if    = pci_config_read8(bus, slot, func, 0x09u);
    subclass   = pci_config_read8(bus, slot, func, 0x0Au);
    class_code = pci_config_read8(bus, slot, func, 0x0Bu);
    hdr        = pci_config_read8(bus, slot, func, 0x0Eu);

    if (pci_device_count < PCI_MAX_DEVICES) {
        dev = &pci_devices[pci_device_count++];
        dev->bus         = bus;
        dev->slot        = slot;
        dev->func        = func;
        dev->vendor_id   = vendor;
        dev->device_id   = device;
        dev->class_code  = class_code;
        dev->subclass    = subclass;
        dev->prog_if     = prog_if;
        dev->revision_id = rev;
        dev->header_type = hdr;
        dev->irq_line    = pci_config_read8(bus, slot, func, 0x3Cu);
        for (i = 0; i < 6; i++) {
            dev->bar[i] = ((hdr & 0x7Fu) == 0u)
                              ? pci_config_read32(bus, slot, func, (uint8_t)(0x10u + i * 4))
                              : 0u;
        }
    }

    /* Если это PCI-to-PCI мост (class 0x06, subclass 0x04), сканируем вторичную шину */
    if (class_code == 0x06u && subclass == 0x04u) {
        uint8_t secondary_bus = pci_config_read8(bus, slot, func, 0x19u);
        if (secondary_bus != 0u && secondary_bus != bus) {
            pci_scan_bus(secondary_bus);
        }
    }
}

static void pci_scan_device(uint8_t bus, uint8_t slot)
{
    uint16_t vendor = pci_config_read16(bus, slot, 0u, 0x00u);
    uint8_t header_type;
    uint8_t func;

    if (vendor == 0xFFFFu) {
        return;
    }

    pci_check_function(bus, slot, 0u);
    header_type = pci_config_read8(bus, slot, 0u, 0x0Eu);

    /* Бит 7 header_type означает многофункциональное устройство (до 8 функций) */
    if ((header_type & 0x80u) != 0u) {
        for (func = 1u; func < 8u; func++) {
            if (pci_config_read16(bus, slot, func, 0x00u) != 0xFFFFu) {
                pci_check_function(bus, slot, func);
            }
        }
    }
}

static void pci_scan_bus(uint8_t bus)
{
    uint8_t slot;
    for (slot = 0u; slot < 32u; slot++) {
        pci_scan_device(bus, slot);
    }
}

void pci_init(void)
{
    uint8_t root_hdr;
    uint32_t i;

    pci_device_count = 0u;
    memset(pci_devices, 0, sizeof(pci_devices));

    root_hdr = pci_config_read8(0u, 0u, 0u, 0x0Eu);
    if ((root_hdr & 0x80u) == 0u) {
        pci_scan_bus(0u);
    } else {
        uint8_t func;
        for (func = 0u; func < 8u; func++) {
            if (pci_config_read16(0u, 0u, func, 0x00u) == 0xFFFFu) {
                break;
            }
            pci_scan_bus(func);
        }
    }

    klog("[PCI] Found %u device(s):\n", pci_device_count);
    for (i = 0u; i < pci_device_count; i++) {
        const pci_device_t *d = &pci_devices[i];
        klog("  %02X:%02X.%u [%04X:%04X] %s - %s\n",
             d->bus, d->slot, d->func, d->vendor_id, d->device_id,
             pci_vendor_name(d->vendor_id),
             pci_class_name(d->class_code, d->subclass));
    }
}

uint32_t pci_get_device_count(void)
{
    return pci_device_count;
}

const pci_device_t *pci_get_device(uint32_t index)
{
    if (index >= pci_device_count) {
        return NULL;
    }
    return &pci_devices[index];
}

const char *pci_vendor_name(uint16_t vendor_id)
{
    switch (vendor_id) {
        case 0x8086u: return "Intel Corp.";
        case 0x80EEu: return "Oracle VirtualBox";
        case 0x1234u: return "QEMU / Bochs";
        case 0x1AF4u: return "Red Hat VirtIO";
        case 0x1B36u: return "QEMU PCI";
        case 0x15ADu: return "VMware Inc.";
        case 0x10ECu: return "Realtek";
        case 0x1022u: return "AMD";
        case 0x10DEu: return "NVIDIA";
        case 0x1002u: return "ATI / AMD";
        case 0x106Bu: return "Apple Inc.";
        default:      return "Unknown Vendor";
    }
}

const char *pci_class_name(uint8_t class_code, uint8_t subclass)
{
    switch (class_code) {
        case 0x00u: return "Unclassified Device";
        case 0x01u:
            if (subclass == 0x01u) return "IDE Storage Controller";
            if (subclass == 0x06u) return "SATA AHCI Controller";
            if (subclass == 0x08u) return "NVMe Controller";
            return "Mass Storage Controller";
        case 0x02u:
            if (subclass == 0x00u) return "Ethernet Controller";
            return "Network Controller";
        case 0x03u:
            if (subclass == 0x00u) return "VGA Compatible Controller";
            return "Display Controller";
        case 0x04u:
            if (subclass == 0x01u) return "Multimedia Audio Device";
            if (subclass == 0x03u) return "HD Audio Device";
            return "Multimedia Controller";
        case 0x05u: return "Memory Controller";
        case 0x06u:
            if (subclass == 0x00u) return "Host Bridge";
            if (subclass == 0x01u) return "ISA Bridge";
            if (subclass == 0x04u) return "PCI-to-PCI Bridge";
            if (subclass == 0x80u) return "Other Bridge Device";
            return "Bridge Device";
        case 0x07u: return "Communication Controller";
        case 0x08u: return "Base System Peripheral";
        case 0x0Cu:
            if (subclass == 0x03u) return "USB Controller";
            if (subclass == 0x05u) return "SMBus Controller";
            return "Serial Bus Controller";
        default:    return "Generic PCI Device";
    }
}
