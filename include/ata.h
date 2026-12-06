/*
 * HorizonOS v1.0 "Aurora"
 * include/ata.h — Базовый драйвер жёсткого диска ATA PIO (Primary Master IDE)
 *
 * Обеспечивает обнаружение (IDENTIFY), чтение и запись 512-байтовых секторов
 * в 28-битном режиме LBA. Если виртуальный жёсткий диск не подключён
 * (как в конфигурации LiveCD ISO), ОС автоматически работает поверх HorizonRAMFS.
 */

#ifndef HORIZON_ATA_H
#define HORIZON_ATA_H

#include "types.h"

#define ATA_SECTOR_SIZE 512u

typedef struct {
    bool     present;
    uint32_t total_sectors;
    char     model[41];
} ata_drive_info_t;

/* Опрос Primary Master IDE (0x1F0) и чтение паспорта IDENTIFY. */
void ata_init(void);

/* Информация об обнаруженном диске. */
const ata_drive_info_t *ata_get_info(void);

/* Чтение и запись count секторов (1..255) с адреса LBA28. */
bool ata_read_sectors(uint32_t lba, uint8_t count, void *buffer);
bool ata_write_sectors(uint32_t lba, uint8_t count, const void *buffer);

#endif /* HORIZON_ATA_H */
