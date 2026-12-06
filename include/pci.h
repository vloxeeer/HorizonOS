/*
 * HorizonOS v1.0 "Aurora"
 * include/pci.h — Сканер шины PCI (Configuration Mechanism #1: 0xCF8 / 0xCFC)
 */

#ifndef HORIZON_PCI_H
#define HORIZON_PCI_H

#include "types.h"

#define PCI_CONFIG_ADDR 0xCF8u
#define PCI_CONFIG_DATA 0xCFCu
#define PCI_MAX_DEVICES 64u

typedef struct {
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint8_t  class_code;
    uint8_t  subclass;
    uint8_t  prog_if;
    uint8_t  revision_id;
    uint8_t  header_type;
    uint8_t  irq_line;
    uint32_t bar[6];
} pci_device_t;

/* Чтение и запись конфигурационного пространства PCI */
uint32_t pci_config_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint16_t pci_config_read16(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
uint8_t  pci_config_read8(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
void     pci_config_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val);

/* Сканирование шины PCI и сохранение списка найденных устройств. */
void pci_init(void);

/* Доступ к списку найденных устройств. */
uint32_t            pci_get_device_count(void);
const pci_device_t *pci_get_device(uint32_t index);

/* Человекочитаемые названия производителей и классов устройств. */
const char *pci_vendor_name(uint16_t vendor_id);
const char *pci_class_name(uint8_t class_code, uint8_t subclass);

#endif /* HORIZON_PCI_H */
