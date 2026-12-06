/*
 * HorizonOS v1.0 "Aurora"
 * kernel/kernel.c — Главная точка входа ядра (kernel_main)
 *
 * Последовательность инициализации:
 *   1. COM1 Serial & ранний лог (klog)
 *   2. GDT + TSS, IDT + PIC 8259A
 *   3. Физическая память (PMM), Paging (VMM) и куча ядра (kheap)
 *   4. CMOS RTC, шина PCI, контроллер ATA PIO, системный таймер PIT 1000 Гц
 *   5. PS/2 клавиатура, VFS/HorizonRAMFS, вытесняющий планировщик (task_init)
 *   6. Графический движок HorizonGFX + PS/2 мышь (или текстовый Safe Mode)
 *   7. Запуск рабочего стола HorizonWM и главного цикла событий
 */

#include "types.h"
#include "io.h"
#include "multiboot.h"
#include "string.h"
#include "serial.h"
#include "gdt.h"
#include "idt.h"
#include "pmm.h"
#include "vmm.h"
#include "kheap.h"
#include "rtc.h"
#include "pci.h"
#include "ata.h"
#include "timer.h"
#include "keyboard.h"
#include "mouse.h"
#include "speaker.h"
#include "task.h"
#include "vfs.h"
#include "graphics.h"
#include "wm.h"
#include "apps.h"

/* Вспомогательный текстовый буфер VGA 80x25 для Safe Mode / диагностики */
static void vga_text_clear_and_print(const char *title, const char *subtitle)
{
    volatile uint16_t *vga = (volatile uint16_t *)(uintptr_t)0xB8000u;
    uint32_t i;
    for (i = 0u; i < 80u * 25u; i++) {
        vga[i] = (uint16_t)((0x1Fu << 8) | ' ');
    }
    for (i = 0u; title[i] != '\0' && i < 78u; i++) {
        vga[80u + 2u + i] = (uint16_t)((0x1Eu << 8) | (uint8_t)title[i]);
    }
    for (i = 0u; subtitle[i] != '\0' && i < 78u; i++) {
        vga[3u * 80u + 2u + i] = (uint16_t)((0x17u << 8) | (uint8_t)subtitle[i]);
    }
}

void system_reboot(void)
{
    uint32_t timeout = 100000u;
    struct {
        uint16_t limit;
        uint32_t base;
    } __attribute__((packed)) null_idt = { 0u, 0u };

    cli();
    klog("[PWR] Rebooting HorizonOS...\n");

    /* Сброс через контроллер клавиатуры 8042 (порт 0x64, команда 0xFE) */
    while ((inb(0x64u) & 0x02u) != 0u && timeout > 0u) {
        io_wait();
        timeout--;
    }
    outb(0x64u, 0xFEu);

    /* Запасной способ: Triple Fault */
    __asm__ volatile ("lidt %0\n\tint $3" : : "m"(null_idt));

    for (;;) {
        hlt();
    }
}

void system_shutdown(void)
{
    cli();
    klog("[PWR] Shutting down HorizonOS...\n");

    /* Порты ACPI выключения QEMU, Bochs и VirtualBox */
    outw(0x604u,  0x2000u);
    outw(0xB004u, 0x2000u);
    outw(0x4004u, 0x3400u);

    if (gfx_is_initialized()) {
        const char *msg = "HorizonOS halted. It is now safe to turn off power.";
        gfx_clear(RGB(12, 18, 32));
        gfx_draw_string(((int32_t)gfx_get_width() - gfx_measure_string(msg)) / 2,
                        (int32_t)gfx_get_height() / 2 - 8,
                        msg, COLOR_CYAN, 0u);
        gfx_flip();
    } else {
        vga_text_clear_and_print("HorizonOS v1.0 \"Aurora\"",
                                 "System halted. It is safe to power off.");
    }

    for (;;) {
        hlt();
    }
}

/* Фоновый поток простоя (idle) для замера загрузки CPU и энергосбережения */
static void idle_worker_thread(void)
{
    for (;;) {
        hlt();
    }
}

/* Фоновый системный поток-счётчик (показывает реальную вытесняющую многозадачность в ps/SysMon) */
static void heartbeat_worker_thread(void)
{
    for (;;) {
        task_sleep(500u);
    }
}

/* Безопасный текстовый режим Safe Mode (при запуске GRUB без графики) */
static void run_safe_mode_console(void)
{
    volatile uint16_t *vga = (volatile uint16_t *)(uintptr_t)0xB8000u;
    int row = 5;
    char cmd[64];
    size_t pos = 0u;
    const char *info = "Commands: help, mem, uptime, reboot, shutdown";

    vga_text_clear_and_print("HorizonOS v1.0 \"Aurora\" — Safe Mode Console",
                             "VESA LFB disabled. Running interactive text shell on VGA + COM1.");
    {
        uint32_t i;
        for (i = 0u; info[i] != '\0' && i < 76u; i++) {
            vga[4u * 80u + 2u + i] = (uint16_t)((0x1Bu << 8) | (uint8_t)info[i]);
        }
    }

    for (;;) {
        uint8_t ch;
        /* Рисуем строку ввода */
        {
            uint32_t c;
            const char *prompt = "safe> ";
            for (c = 0u; c < 76u; c++) {
                char out = ' ';
                if (c < 6u) out = prompt[c];
                else if (c - 6u < pos) out = cmd[c - 6u];
                vga[(uint32_t)row * 80u + 2u + c] = (uint16_t)((0x1Fu << 8) | (uint8_t)out);
            }
        }

        ch = keyboard_getchar();
        if (ch == '\n') {
            cmd[pos] = '\0';
            if (strcmp(cmd, "reboot") == 0) system_reboot();
            if (strcmp(cmd, "shutdown") == 0) system_shutdown();
            if (strcmp(cmd, "mem") == 0) {
                klog("[SAFE] RAM: %u / %u MB\n",
                     pmm_get_used_memory() / (1024u * 1024u),
                     pmm_get_total_memory() / (1024u * 1024u));
            } else if (strcmp(cmd, "uptime") == 0) {
                klog("[SAFE] Uptime: %u s\n", timer_get_uptime_sec());
            } else if (strcmp(cmd, "help") == 0) {
                klog("[SAFE] Commands: help, mem, uptime, reboot, shutdown\n");
            }
            pos = 0u;
            row++;
            if (row >= 24) row = 5;
        } else if (ch == '\b') {
            if (pos > 0u) pos--;
        } else if (ch >= 0x20u && pos + 1u < sizeof(cmd)) {
            cmd[pos++] = (char)ch;
        }
    }
}

static bool cmdline_has_token(const char *cmdline, const char *token)
{
    size_t tlen = strlen(token);
    const char *p = cmdline;
    if (cmdline == NULL || tlen == 0u) return false;
    while (*p != '\0') {
        if (strncmp(p, token, tlen) == 0 &&
            (p == cmdline || p[-1] == ' ') &&
            (p[tlen] == '\0' || p[tlen] == ' ')) {
            return true;
        }
        p++;
    }
    return false;
}

void kernel_main(uint32_t magic, multiboot_info_t *mbi)
{
    multiboot_info_t mbi_copy;
    char cmdline_buf[256];
    bool safe_mode = false;
    bool debug_mode = false;

    serial_init();
    klog("============================================================\n");
    klog("  HorizonOS v1.0 \"Aurora\" booting...\n");
    klog("============================================================\n");

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC || mbi == NULL) {
        klog("[BOOT] WARNING: Invalid Multiboot magic 0x%08x\n", magic);
        memset(&mbi_copy, 0, sizeof(mbi_copy));
    } else {
        mbi_copy = *mbi;
    }

    cmdline_buf[0] = '\0';
    if ((mbi_copy.flags & MB_INFO_CMDLINE) != 0u && mbi_copy.cmdline != 0u) {
        const char *raw_cmd = (const char *)(uintptr_t)mbi_copy.cmdline;
        strncpy(cmdline_buf, raw_cmd, sizeof(cmdline_buf) - 1u);
        cmdline_buf[sizeof(cmdline_buf) - 1u] = '\0';
        klog("[BOOT] Cmdline: %s\n", cmdline_buf);
    }
    safe_mode  = cmdline_has_token(cmdline_buf, "safe");
    debug_mode = cmdline_has_token(cmdline_buf, "debug");

    gdt_init();
    idt_init();
    pmm_init(&mbi_copy);
    vmm_init(&mbi_copy);
    kheap_init();

    rtc_init();
    pci_init();
    ata_init();
    timer_init(TIMER_HZ);
    keyboard_init();
    vfs_init();
    task_init();

    /* Создаём системные фоновые потоки */
    {
        task_t *idle = create_kernel_thread("idle_worker", idle_worker_thread);
        task_mark_idle(idle);
    }
    create_kernel_thread("sys_heartbeat", heartbeat_worker_thread);

    if (debug_mode) {
        klog("[BOOT] Debug mode active. PCI devices: %u, RAM: %u MB\n",
             pci_get_device_count(), pmm_get_total_memory() / (1024u * 1024u));
    }

    /* Графический режим и мышь (если не выбран Safe Mode) */
    if (!safe_mode && gfx_init(&mbi_copy)) {
        mouse_init(gfx_get_width(), gfx_get_height());
        sti();

        /* Сохраняем снимок журнала загрузки в RAMFS */
        {
            size_t log_len = 0u;
            const char *log_txt = serial_get_log_buffer(&log_len);
            if (log_txt != NULL && log_len > 0u) {
                vfs_write_text_file("/system/boot.log", log_txt);
            }
        }

        speaker_play_startup_melody();
        wm_init();
        app_terminal_launch();

        klog("[BOOT] HorizonWM desktop active (%ux%ux%u). Entering event loop.\n",
             gfx_get_width(), gfx_get_height(), gfx_get_bpp());

        for (;;) {
            wm_step();
            task_reap_terminated();
            task_sleep(14u);
        }
    } else {
        sti();
        klog("[BOOT] Entering Safe Mode console.\n");
        run_safe_mode_console();
    }
}
