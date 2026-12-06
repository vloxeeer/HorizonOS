/*
 * HorizonOS v1.0 "Aurora"
 * include/multiboot.h — Структуры спецификации Multiboot 1 (GRUB2)
 *
 * GRUB2 при загрузке ядра передаёт ему два значения (см. boot/boot.asm):
 *   EAX = MULTIBOOT_BOOTLOADER_MAGIC (0x2BADB002) — подтверждение, что
 *         мы загружены совместимым с Multiboot загрузчиком;
 *   EBX = физический адрес структуры multiboot_info_t — «паспорт»
 *         машины: объём ОЗУ, карта памяти, параметры видеорежима
 *         (Linear Framebuffer), модули, командная строка GRUB и т.д.
 *
 * Примечание о магических числах:
 *   - MULTIBOOT_HEADER_MAGIC     = 0x1BADB002 (лежит в секции .multiboot)
 *   - MULTIBOOT_BOOTLOADER_MAGIC = 0x2BADB002 (передаётся в EAX при старте)
 *
 * Ядро обязано проверить EAX == MULTIBOOT_BOOTLOADER_MAGIC, иначе — паника.
 * Дальше kernel_main() разбирает multiboot_info_t:
 *   - flags: какие поля структуры действительны (каждый бит = одно поле);
 *   - mmap_addr/mmap_length: карта физической памяти для PMM (Фаза 2);
 *   - framebuffer_*: адрес, шаг (pitch), разрешение и глубина цвета
 *     линейного фреймбуфера для HorizonGFX (Фаза 4). GRUB сам выставит
 *     VBE-режим 1024x768x32 (или fallback 800x600x32 из grub.cfg),
 *     ядру не нужно программировать VGA/VBE вручную.
 *
 * Ссылка: GNU GRUB Multiboot Specification 0.6.96, разделы 3.1 и 3.3.
 */

#ifndef HORIZON_MULTIBOOT_H
#define HORIZON_MULTIBOOT_H

#include "types.h"

/* ------------------------------------------------------------------ */
/* Магические числа и флаги заголовка Multiboot                        */
/* ------------------------------------------------------------------ */

/* Магическое число в заголовке ядра (секция .multiboot в boot.asm). */
#define MULTIBOOT_HEADER_MAGIC     0x1BADB002u

/* Магическое число, которое загрузчик кладёт в EAX при вызове _start. */
#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002u

/* Алиас для обратной совместимости (EAX проверяем по BOOTLOADER_MAGIC). */
#define MULTIBOOT_MAGIC            MULTIBOOT_BOOTLOADER_MAGIC

/* Флаги заголовка (поле flags в multiboot_header_t, boot.asm):
 * bit 0  — выравнивание модулей по границе страницы 4 КБ;
 * bit 1  — запрос информации о памяти (mem_lower/mem_upper и mmap);
 * bit 2  — запрос видеорежима (mode_type/width/height/depth);
 * bit 16 — AOUT_KLUDGE (адресные поля header_addr..entry_addr для
 *          не-ELF форматов; для нашего ELF32-ядра НЕ выставляется). */
#define MULTIBOOT_FLAG_ALIGN       (1u << 0)
#define MULTIBOOT_FLAG_MEMINFO     (1u << 1)
#define MULTIBOOT_FLAG_VIDEO_MODE  (1u << 2)
#define MULTIBOOT_FLAG_AOUT_KLUDGE (1u << 16)

/* ------------------------------------------------------------------ */
/* Заголовок Multiboot (лежит в секции .multiboot, boot.asm)           */
/* ------------------------------------------------------------------ */
/* GRUB ищет этот заголовок в первых 8 КБ файла ядра: magic + flags +
 * checksum, причём (magic + flags + checksum) mod 2^32 == 0.
 * checksum = -(magic + flags).
 * По спецификации Multiboot 0.6.96 при flags[2] == 1 поля видеорежима
 * располагаются по смещению 32..44, даже если flags[16] == 0.        */

typedef struct {
    uint32_t magic;         /* 0x1BADB002 */
    uint32_t flags;         /* MULTIBOOT_FLAG_* */
    uint32_t checksum;      /* -(magic + flags) */
    uint32_t header_addr;   /* используются только если выставлен bit 16 */
    uint32_t load_addr;
    uint32_t load_end_addr;
    uint32_t bss_end_addr;
    uint32_t entry_addr;
    uint32_t mode_type;     /* 0 = линейный графический режим, 1 = EGA-текст */
    uint32_t width;         /* желаемая ширина (1024) */
    uint32_t height;        /* желаемая высота (768) */
    uint32_t depth;         /* желаемая глубина цвета (32) */
} __attribute__((packed)) multiboot_header_t;

/* ------------------------------------------------------------------ */
/* Флаги структуры multiboot_info_t (поле flags)                       */
/* ------------------------------------------------------------------ */
/* Каждый бит говорит: «поле X в структуре действительно».
 * Проверять нужно именно биты (согласно Multiboot Spec 0.6.96).      */

#define MB_INFO_MEMORY         (1u << 0)   /* mem_lower / mem_upper */
#define MB_INFO_BOOTDEV        (1u << 1)   /* boot_device */
#define MB_INFO_CMDLINE        (1u << 2)   /* cmdline */
#define MB_INFO_MODS           (1u << 3)   /* mods_count / mods_addr */
#define MB_INFO_AOUT_SYMS      (1u << 4)   /* таблица символов a.out */
#define MB_INFO_ELF_SHDR       (1u << 5)   /* секции ELF */
#define MB_INFO_MMAP           (1u << 6)   /* mmap_length / mmap_addr */
#define MB_INFO_DRIVES         (1u << 7)   /* drives_length / drives_addr */
#define MB_INFO_CONFIG         (1u << 8)   /* config_table */
#define MB_INFO_BOOTLOADER     (1u << 9)   /* boot_loader_name */
#define MB_INFO_APM            (1u << 10)  /* apm_table */
#define MB_INFO_VBE            (1u << 11)  /* vbe_* поля */
#define MB_INFO_FB             (1u << 12)  /* framebuffer_* поля */

/* ------------------------------------------------------------------ */
/* Типы фреймбуфера Multiboot (поле framebuffer_type)                  */
/* ------------------------------------------------------------------ */

#define MB_FB_TYPE_INDEXED     0u  /* палитровый режим */
#define MB_FB_TYPE_RGB         1u  /* прямой RGB-цвет (наш основной режим) */
#define MB_FB_TYPE_EGA_TEXT    2u  /* текстовый режим EGA (Safe Mode) */

/* ------------------------------------------------------------------ */
/* Структура multiboot_info_t — «паспорт» машины от GRUB               */
/* ------------------------------------------------------------------ */
/* Порядок полей и размеры строго соответствуют спецификации
 * Multiboot 0.6.96 (смещения 0..115).
 * __attribute__((packed)) запрещает компилятору вставлять
 * выравнивающие пробелы между полями.                                */

typedef struct {
    uint32_t flags;             /* +0: биты MB_INFO_* */

    uint32_t mem_lower;         /* +4: КБ ОЗУ ниже 1 МБ (обычно 640) */
    uint32_t mem_upper;         /* +8: КБ ОЗУ выше 1 МБ */

    uint32_t boot_device;       /* +12: устройство загрузки */

    uint32_t cmdline;           /* +16: адрес строки команд GRUB */

    uint32_t mods_count;        /* +20: число загруженных модулей */
    uint32_t mods_addr;         /* +24: адрес массива multiboot_mod_t */

    uint32_t syms[4];           /* +28: таблица символов ELF/a.out */

    uint32_t mmap_length;       /* +44: длина карты памяти в байтах */
    uint32_t mmap_addr;         /* +48: адрес буфера multiboot_mmap_entry_t */

    uint32_t drives_length;     /* +52 */
    uint32_t drives_addr;       /* +56 */

    uint32_t config_table;      /* +60 */
    uint32_t boot_loader_name;  /* +64: строка, например "GRUB 2.12" */

    uint32_t apm_table;         /* +68 */

    /* VBE-информация (бит 11 флага MB_INFO_VBE) */
    uint32_t vbe_control_info;  /* +72 */
    uint32_t vbe_mode_info;     /* +76 */
    uint16_t vbe_mode;          /* +80 */
    uint16_t vbe_interface_seg; /* +82 */
    uint16_t vbe_interface_off; /* +84 */
    uint16_t vbe_interface_len; /* +86 */

    /* Линейный фреймбуфер (бит 12 флага MB_INFO_FB) */
    uint64_t framebuffer_addr;  /* +88: 64-битный физ. адрес LFB */
    uint32_t framebuffer_pitch; /* +96: байт на строку (может быть > width*4) */
    uint32_t framebuffer_width; /* +100: ширина в пикселях (или символах) */
    uint32_t framebuffer_height;/* +104: высота в пикселях (или строках) */
    uint8_t  framebuffer_bpp;   /* +108: бит на пиксель (32 у нас) */
    uint8_t  framebuffer_type;  /* +109: MB_FB_TYPE_* */
    union {                     /* +110..115: информация о цвете */
        struct {
            uint32_t framebuffer_palette_addr;
            uint16_t framebuffer_palette_num_colors;
        } __attribute__((packed));
        struct {
            uint8_t red_field_position;
            uint8_t red_mask_size;
            uint8_t green_field_position;
            uint8_t green_mask_size;
            uint8_t blue_field_position;
            uint8_t blue_mask_size;
        } __attribute__((packed));
    } framebuffer_color_info;
} __attribute__((packed)) multiboot_info_t;

/* ------------------------------------------------------------------ */
/* Запись карты памяти (multiboot_mmap_entry)                          */
/* ------------------------------------------------------------------ */

#define MB_MMAP_TYPE_AVAILABLE    1u  /* доступная ОЗУ — можно выделять */
#define MB_MMAP_TYPE_RESERVED     2u  /* зарезервировано (BIOS/ACPI/MMIO) */
#define MB_MMAP_TYPE_ACPI_RECLAIM 3u  /* ACPI reclaimable */
#define MB_MMAP_TYPE_ACPI_NVS     4u  /* ACPI NVS */
#define MB_MMAP_TYPE_BADRAM       5u  /* дефектная ОЗУ — НЕ трогать! */

typedef struct {
    uint32_t size;   /* размер записи без поля size (обычно 20) */
    uint64_t addr;   /* физический адрес начала региона */
    uint64_t len;    /* длина региона в байтах */
    uint32_t type;   /* MB_MMAP_TYPE_* */
} __attribute__((packed)) multiboot_mmap_entry_t;

/* ------------------------------------------------------------------ */
/* Модуль, загруженный GRUB (для будущих расширений)                  */
/* ------------------------------------------------------------------ */

typedef struct {
    uint32_t mod_start;
    uint32_t mod_end;
    uint32_t string;   /* указатель на имя модуля */
    uint32_t reserved;
} __attribute__((packed)) multiboot_mod_t;

#endif /* HORIZON_MULTIBOOT_H */
