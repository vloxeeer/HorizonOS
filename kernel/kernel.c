/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * kernel/kernel.c — Главная точка входа ядра (Multiboot1, SSE2, PAT WC, Splash, WinRE, WM)
 */

#include "types.h"
#include "multiboot.h"
#include "serial.h"
#include "gdt.h"
#include "idt.h"
#include "pmm.h"
#include "vmm.h"
#include "kheap.h"
#include "timer.h"
#include "rtc.h"
#include "keyboard.h"
#include "mouse.h"
#include "pci.h"
#include "ata.h"
#include "vfs.h"
#include "audio.h"
#include "net.h"
#include "task.h"
#include "graphics.h"
#include "wm.h"
#include "apps.h"
#include "io.h"
#include "string.h"

static volatile bool pending_recovery_flag = false;

static bool cmdline_has_recovery(const multiboot_info_t *mbi)
{
    if (mbi == NULL || (mbi->flags & MB_INFO_CMDLINE) == 0u || mbi->cmdline == 0u) return false;
    return strstr((const char *)(uintptr_t)mbi->cmdline, "recovery") != NULL;
}

void system_reboot(void)
{
    uint8_t status = 0x02u;
    klog("[POWER] Rebooting system...\n");
    vfs_sync_to_disk();
    cli();
    while ((status & 0x02u) != 0u) {
        status = inb(0x64u);
    }
    outb(0x64u, 0xFEu);
    for (;;) hlt();
}

void system_reboot_to_recovery(void)
{
    pending_recovery_flag = true;
}

void system_shutdown(void)
{
    klog("[POWER] Shutting down system...\n");
    vfs_sync_to_disk();
    cli();
    /* ACPI / QEMU / Bochs / VirtualBox shutdown ports */
    outw(0x4004u, 0x3400u); /* VirtualBox ACPI */
    outw(0x604u,  0x2000u); /* QEMU */
    outw(0xB004u, 0x2000u); /* Bochs / Older QEMU */
    for (;;) hlt();
}

void app_run_hpkg(const char *path)
{
    if (path != NULL) {
        app_notepad_launch(path);
    }
}

void kernel_main(uint32_t magic, multiboot_info_t *mbi)
{
    bool force_recovery = false;
    bool recovery_key_held = false;
    int32_t scr_w = 1280, scr_h = 720;

    serial_init();
    klog("\n=== HorizonOS 2.0.0 \"Aurora Fluent Edition\" Booting ===\n");

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        klog("[FATAL] Invalid Multiboot magic: 0x%08X\n", magic);
        for (;;) hlt();
    }

    force_recovery = cmdline_has_recovery(mbi);
    if ((mbi->flags & MB_INFO_FB) != 0u && mbi->framebuffer_width > 0u && mbi->framebuffer_height > 0u) {
        scr_w = (int32_t)mbi->framebuffer_width;
        scr_h = (int32_t)mbi->framebuffer_height;
    }

    gdt_init();
    idt_init();
    pmm_init(mbi);
    vmm_init(mbi);
    kheap_init();
    timer_init(TIMER_HZ);
    rtc_init();
    keyboard_init();
    mouse_init(scr_w, scr_h);

    /* Разрешаем аппаратные прерывания для PIT, клавиатуры, мыши */
    sti();

    if (!gfx_init(mbi)) {
        klog("[FATAL] Linear Framebuffer 32bpp not available!\n");
        for (;;) hlt();
    }

    boot_splash_draw_progress("Scanning PCI & Storage...", 22u);
    if (keyboard_poll_early_recovery_key()) recovery_key_held = true;

    pci_init();
    ata_init();
    vfs_init();

    boot_splash_draw_progress("Initializing Audio Subsystem...", 48u);
    if (keyboard_poll_early_recovery_key()) recovery_key_held = true;

    audio_init();
    audio_play_sfx(AUDIO_SND_STARTUP);

    boot_splash_draw_progress("Bringing up HorizonNet (RTL8139 / TCP/IP)...", 72u);
    if (keyboard_poll_early_recovery_key()) recovery_key_held = true;

    net_init();

    boot_splash_draw_progress("Starting Multitasking Scheduler...", 90u);
    task_init();
    if (keyboard_poll_early_recovery_key()) recovery_key_held = true;

    boot_splash_finish();
    if (keyboard_poll_early_recovery_key()) recovery_key_held = true;

    if (force_recovery || recovery_key_held) {
        klog("[BOOT] Entering Horizon Recovery Environment (WinRE)...\n");
        recovery_run(force_recovery);
    }

    wm_init();

    for (;;) {
        if (pending_recovery_flag) {
            pending_recovery_flag = false;
            gfx_cursor_restore();
            recovery_run(false);
            wm_invalidate_all();
        }
        wm_step();
        task_reap_terminated();
        sleep(6u);
    }
}
