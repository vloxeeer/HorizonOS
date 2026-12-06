/*
 * HorizonOS v1.0 "Aurora"
 * drivers/ata.c — Реализация ATA PIO (28-bit LBA, Primary Master IDE)
 */

#include "ata.h"
#include "io.h"
#include "string.h"
#include "serial.h"

#define ATA_PRIMARY_IO       0x1F0u
#define ATA_PRIMARY_CTRL     0x3F6u

#define ATA_REG_DATA         (ATA_PRIMARY_IO + 0u)
#define ATA_REG_ERROR        (ATA_PRIMARY_IO + 1u)
#define ATA_REG_SECCOUNT     (ATA_PRIMARY_IO + 2u)
#define ATA_REG_LBA_LO       (ATA_PRIMARY_IO + 3u)
#define ATA_REG_LBA_MID      (ATA_PRIMARY_IO + 4u)
#define ATA_REG_LBA_HI       (ATA_PRIMARY_IO + 5u)
#define ATA_REG_HDDEVSEL     (ATA_PRIMARY_IO + 6u)
#define ATA_REG_STATUS       (ATA_PRIMARY_IO + 7u)
#define ATA_REG_COMMAND      (ATA_PRIMARY_IO + 7u)

#define ATA_CMD_READ_PIO     0x20u
#define ATA_CMD_WRITE_PIO    0x30u
#define ATA_CMD_CACHE_FLUSH  0xE7u
#define ATA_CMD_IDENTIFY     0xECu

#define ATA_SR_BSY           0x80u
#define ATA_SR_DRDY          0x40u
#define ATA_SR_DF            0x20u
#define ATA_SR_DRQ           0x08u
#define ATA_SR_ERR           0x01u

static ata_drive_info_t primary_drive;

static void ata_400ns_delay(void)
{
    (void)inb(ATA_PRIMARY_CTRL);
    (void)inb(ATA_PRIMARY_CTRL);
    (void)inb(ATA_PRIMARY_CTRL);
    (void)inb(ATA_PRIMARY_CTRL);
}

static bool ata_wait_not_busy(void)
{
    uint32_t timeout = 500000u;
    while (timeout-- > 0u) {
        uint8_t st = inb(ATA_REG_STATUS);
        if ((st & ATA_SR_BSY) == 0u) {
            return true;
        }
        nop();
    }
    return false;
}

static bool ata_wait_drq(void)
{
    uint32_t timeout = 500000u;
    while (timeout-- > 0u) {
        uint8_t st = inb(ATA_REG_STATUS);
        if ((st & (ATA_SR_ERR | ATA_SR_DF)) != 0u) {
            return false;
        }
        if ((st & ATA_SR_BSY) == 0u && (st & ATA_SR_DRQ) != 0u) {
            return true;
        }
        nop();
    }
    return false;
}

void ata_init(void)
{
    uint8_t status;
    uint16_t identify[256];
    int i;

    memset(&primary_drive, 0, sizeof(primary_drive));

    /* Выбираем Primary Master (0xA0) */
    outb(ATA_REG_HDDEVSEL, 0xA0u);
    ata_400ns_delay();

    status = inb(ATA_REG_STATUS);
    if (status == 0xFFu || status == 0x00u) {
        klog("[ATA] No Primary Master IDE disk detected (RAMFS mode)\n");
        return;
    }

    outb(ATA_REG_SECCOUNT, 0u);
    outb(ATA_REG_LBA_LO,   0u);
    outb(ATA_REG_LBA_MID,  0u);
    outb(ATA_REG_LBA_HI,   0u);
    outb(ATA_REG_COMMAND,  ATA_CMD_IDENTIFY);
    ata_400ns_delay();

    status = inb(ATA_REG_STATUS);
    if (status == 0u) {
        klog("[ATA] Primary Master returned status 0 (no disk)\n");
        return;
    }

    if (!ata_wait_not_busy()) {
        klog("[ATA] Timeout waiting for IDENTIFY\n");
        return;
    }

    /* Проверяем, не ATAPI (CD-ROM) ли это */
    if (inb(ATA_REG_LBA_MID) != 0u || inb(ATA_REG_LBA_HI) != 0u) {
        klog("[ATA] Primary Master is ATAPI/non-ATA device (skipped)\n");
        return;
    }

    if (!ata_wait_drq()) {
        klog("[ATA] Primary Master IDENTIFY error\n");
        return;
    }

    for (i = 0; i < 256; i++) {
        identify[i] = inw(ATA_REG_DATA);
    }

    primary_drive.present = true;
    primary_drive.total_sectors = ((uint32_t)identify[61] << 16) | identify[60];

    /* Строка модели занимает слова 27..46 с переставленными байтами внутри слова */
    for (i = 0; i < 20; i++) {
        uint16_t w = identify[27 + i];
        primary_drive.model[i * 2]     = (char)((w >> 8) & 0xFFu);
        primary_drive.model[i * 2 + 1] = (char)(w & 0xFFu);
    }
    primary_drive.model[40] = '\0';
    for (i = 39; i >= 0 && primary_drive.model[i] == ' '; i--) {
        primary_drive.model[i] = '\0';
    }

    klog("[ATA] Primary Master: '%s' (%u sectors, %u MB)\n",
         primary_drive.model,
         primary_drive.total_sectors,
         (primary_drive.total_sectors / 2048u));
}

const ata_drive_info_t *ata_get_info(void)
{
    return &primary_drive;
}

bool ata_read_sectors(uint32_t lba, uint8_t count, void *buffer)
{
    uint16_t *dst = (uint16_t *)buffer;
    uint8_t s;
    int i;

    if (!primary_drive.present || count == 0u || buffer == NULL) {
        return false;
    }
    if (lba >= primary_drive.total_sectors) {
        return false;
    }

    if (!ata_wait_not_busy()) {
        return false;
    }

    outb(ATA_REG_HDDEVSEL, (uint8_t)(0xE0u | ((lba >> 24) & 0x0Fu)));
    ata_400ns_delay();
    outb(ATA_REG_SECCOUNT, count);
    outb(ATA_REG_LBA_LO,   (uint8_t)(lba & 0xFFu));
    outb(ATA_REG_LBA_MID,  (uint8_t)((lba >> 8) & 0xFFu));
    outb(ATA_REG_LBA_HI,   (uint8_t)((lba >> 16) & 0xFFu));
    outb(ATA_REG_COMMAND,  ATA_CMD_READ_PIO);

    for (s = 0u; s < count; s++) {
        if (!ata_wait_drq()) {
            return false;
        }
        for (i = 0; i < 256; i++) {
            *dst++ = inw(ATA_REG_DATA);
        }
        ata_400ns_delay();
    }
    return true;
}

bool ata_write_sectors(uint32_t lba, uint8_t count, const void *buffer)
{
    const uint16_t *src = (const uint16_t *)buffer;
    uint8_t s;
    int i;

    if (!primary_drive.present || count == 0u || buffer == NULL) {
        return false;
    }
    if (lba >= primary_drive.total_sectors) {
        return false;
    }

    if (!ata_wait_not_busy()) {
        return false;
    }

    outb(ATA_REG_HDDEVSEL, (uint8_t)(0xE0u | ((lba >> 24) & 0x0Fu)));
    ata_400ns_delay();
    outb(ATA_REG_SECCOUNT, count);
    outb(ATA_REG_LBA_LO,   (uint8_t)(lba & 0xFFu));
    outb(ATA_REG_LBA_MID,  (uint8_t)((lba >> 8) & 0xFFu));
    outb(ATA_REG_LBA_HI,   (uint8_t)((lba >> 16) & 0xFFu));
    outb(ATA_REG_COMMAND,  ATA_CMD_WRITE_PIO);

    for (s = 0u; s < count; s++) {
        if (!ata_wait_drq()) {
            return false;
        }
        for (i = 0; i < 256; i++) {
            outw(ATA_REG_DATA, *src++);
        }
        ata_400ns_delay();
    }

    outb(ATA_REG_COMMAND, ATA_CMD_CACHE_FLUSH);
    ata_wait_not_busy();
    return true;
}
