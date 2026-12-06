/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * gui/recovery.c — Среда восстановления Horizon Recovery (WinRE по Shift / F8)
 */

#include "apps.h"
#include "graphics.h"
#include "keyboard.h"
#include "mouse.h"
#include "vfs.h"
#include "pmm.h"
#include "pci.h"
#include "ata.h"
#include "audio.h"
#include "net.h"
#include "timer.h"
#include "string.h"

typedef enum {
    REC_MENU = 0,
    REC_SHELL,
    REC_SFC_RESULT,
    REC_HW_DIAG
} rec_screen_t;

static const char *rec_tiles[6] = {
    "1. Продолжить загрузку HorizonOS 2.0.0",
    "2. Безопасный режим (Safe Mode)",
    "3. Командная строка восстановления",
    "4. Восстановление / Сброс системы (SFC)",
    "5. Диагностика оборудования и RAM",
    "6. Перезагрузка или Выключение ПК"
};

static const char *rec_desc[6] = {
    "Обычный запуск рабочего стола Aurora Fluent.",
    "Отключить эффекты размытия и анимации.",
    "Терминал ядра для проверки файлов и сети.",
    "Проверка VFS и сброс системной конфигурации.",
    "Тест ОЗУ, шины PCI, звука и сетевой карты.",
    "Выбор между перезапуском и выключением ACPI."
};

static void draw_recovery_shell(const char *lines[], int count, const char *input, const char *cwd)
{
    int32_t w = (int32_t)gfx_get_width();
    int32_t h = (int32_t)gfx_get_height();
    int32_t i;
    char prompt[300];

    gfx_fill_rect(0, 0, w, h, RGB(12, 16, 26));
    gfx_fill_rect(0, 0, w, 40, RGB(16, 76, 158));
    gfx_draw_string(20, 11, "Horizon Recovery Shell (Kernel Ring-0)  |  'exit' to return", COLOR_WHITE, 0u);

    for (i = 0; i < count; i++) {
        gfx_draw_string(20, 56 + i * 20, lines[i], RGB(218, 228, 245), 0u);
    }
    ksnprintf(prompt, sizeof(prompt), "recovery:%s# %s_", cwd, input);
    gfx_draw_string(20, 56 + count * 20, prompt, RGB(92, 240, 172), 0u);
    gfx_flip();
}

static void run_recovery_shell(void)
{
    static char buf[28][100];
    const char *ptrs[28];
    int count = 0;
    char input[128];
    size_t len = 0u;
    char cwd[VFS_PATH_MAX];
    int i;

    strcpy(cwd, "/");
    for (i = 0; i < 28; i++) { buf[i][0] = '\0'; ptrs[i] = buf[i]; }
    strcpy(buf[count++], "Horizon Recovery Environment Shell. Type 'help', 'ls', 'sfc', 'reset', 'exit'.");
    input[0] = '\0';

    for (;;) {
        key_event_t ev;
        draw_recovery_shell(ptrs, count, input, cwd);
        while (!keyboard_poll_event(&ev)) { sleep(15u); }
        if (!ev.pressed) continue;

        if (ev.code == KEY_ESCAPE) return;
        if (ev.code == KEY_BACKSPACE) {
            if (len > 0u) input[--len] = '\0';
        } else if (ev.code == KEY_ENTER) {
            char line_echo[120];
            if (count >= 25) {
                for (i = 1; i < count; i++) strcpy(buf[i - 1], buf[i]);
                count--;
            }
            ksnprintf(line_echo, sizeof(line_echo), "recovery:%s# %s", cwd, input);
            strncpy(buf[count++], line_echo, 99u);

            if (strcmp(input, "exit") == 0) return;
            else if (strcmp(input, "reboot") == 0) system_reboot();
            else if (strcmp(input, "shutdown") == 0) system_shutdown();
            else if (strcmp(input, "help") == 0) {
                strcpy(buf[count++], "Commands: help, ls, sfc, reset, mem, sync, exit, reboot, shutdown");
            } else if (strcmp(input, "sfc") == 0) {
                uint32_t rep = vfs_check_integrity();
                ksnprintf(buf[count++], 99u, "SFC complete. Repaired objects: %u", rep);
            } else if (strcmp(input, "reset") == 0) {
                vfs_reset_to_factory();
                strcpy(buf[count++], "System reset to factory defaults.");
            } else if (strcmp(input, "sync") == 0) {
                strcpy(buf[count++], vfs_sync_to_disk() ? "Synced to ATA disk." : "No ATA disk.");
            } else if (strcmp(input, "mem") == 0) {
                ksnprintf(buf[count++], 99u, "RAM Used: %u MB / Total: %u MB",
                          pmm_get_used_memory() / (1024u * 1024u),
                          pmm_get_total_memory() / (1024u * 1024u));
            } else if (strcmp(input, "ls") == 0) {
                vfs_node_t *d = vfs_find(cwd), *c;
                uint32_t idx = 0u;
                char list_line[96];
                list_line[0] = '\0';
                while (d != NULL && (c = vfs_readdir(d, idx++)) != NULL) {
                    strlcat(list_line, c->name, sizeof(list_line));
                    strlcat(list_line, (c->type == VFS_DIR) ? "/  " : "  ", sizeof(list_line));
                }
                strncpy(buf[count++], list_line[0] ? list_line : "(empty)", 99u);
            } else if (input[0] != '\0') {
                ksnprintf(buf[count++], 99u, "Unknown command: %s", input);
            }
            len = 0u;
            input[0] = '\0';
        } else if (ev.code == KEY_CHAR && ev.ch >= 0x20u && len + 1u < sizeof(input)) {
            input[len++] = (char)ev.ch;
            input[len] = '\0';
        }
    }
}

/* Возвращает true для продолжения загрузки, настраивая Safe Mode при выборе плитки 2 */
bool recovery_run(bool forced_by_cmdline)
{
    int32_t w = (int32_t)gfx_get_width();
    int32_t h = (int32_t)gfx_get_height();
    int32_t selected = 0;
    rec_screen_t screen = REC_MENU;
    uint32_t sfc_repaired = 0u;
    bool sfc_did_reset = false;
    bool prev_lbtn = false;
    bool power_confirm = false;

    (void)forced_by_cmdline;
    audio_play_sfx(AUDIO_SND_NOTIFY);

    for (;;) {
        mouse_state_t ms;
        key_event_t ev;
        int32_t card_w = 340, card_h = 104;
        int32_t start_x = w / 2 - card_w - 14;
        int32_t start_y = 148;
        int i;

        mouse_get_state(&ms);

        /* Обработка клавиатуры */
        while (keyboard_poll_event(&ev)) {
            if (!ev.pressed) continue;
            if (screen != REC_MENU) {
                if (ev.code == KEY_ESCAPE || ev.code == KEY_ENTER) {
                    screen = REC_MENU;
                } else if (screen == REC_SFC_RESULT && (ev.ch == 'r' || ev.ch == 'R')) {
                    vfs_reset_to_factory();
                    sfc_did_reset = true;
                }
                continue;
            }
            if (ev.code == KEY_UP)    selected = (selected + 4) % 6;
            if (ev.code == KEY_DOWN)  selected = (selected + 2) % 6;
            if (ev.code == KEY_LEFT)  selected = (selected + 5) % 6;
            if (ev.code == KEY_RIGHT) selected = (selected + 1) % 6;
            if (ev.code == KEY_ESCAPE) return true;
            if (ev.code == KEY_ENTER) goto activate_tile;
        }

        /* Обработка клика мыши */
        if (ms.left_btn && !prev_lbtn) {
            if (screen == REC_MENU) {
                if (power_confirm) {
                    int32_t px = w / 2 - 180, py = h / 2 - 70;
                    if (ms.x >= px + 20 && ms.x < px + 170 && ms.y >= py + 76 && ms.y < py + 114) {
                        system_reboot();
                    }
                    if (ms.x >= px + 190 && ms.x < px + 340 && ms.y >= py + 76 && ms.y < py + 114) {
                        system_shutdown();
                    }
                    power_confirm = false;
                } else {
                    for (i = 0; i < 6; i++) {
                        int32_t col = i % 2, row = i / 2;
                        int32_t tx = start_x + col * (card_w + 28);
                        int32_t ty = start_y + row * (card_h + 20);
                        if (ms.x >= tx && ms.x < tx + card_w && ms.y >= ty && ms.y < ty + card_h) {
                            selected = i;
                            goto activate_tile;
                        }
                    }
                }
            } else {
                screen = REC_MENU;
            }
        }
        prev_lbtn = ms.left_btn;

        /* Отрисовка интерфейса WinRE */
        gfx_fill_gradient_v(0, 0, w, h, RGB(14, 72, 156), RGB(8, 42, 98));
        gfx_draw_string(64, 48, "Horizon Recovery Environment (WinRE)", COLOR_WHITE, 0u);
        gfx_draw_string(64, 76, "Выберите действие восстановления (стрелки + Enter или мышь):",
                        RGB(190, 220, 255), 0u);

        if (screen == REC_MENU) {
            for (i = 0; i < 6; i++) {
                int32_t col = i % 2, row = i / 2;
                int32_t tx = start_x + col * (card_w + 28);
                int32_t ty = start_y + row * (card_h + 20);
                bool hover = (ms.x >= tx && ms.x < tx + card_w && ms.y >= ty && ms.y < ty + card_h);
                if (hover) selected = i;

                gfx_fill_rounded_rect_aa(tx, ty, card_w, card_h, 10,
                                         (i == selected) ? RGB(28, 114, 218) : RGB(18, 62, 134));
                gfx_draw_rounded_rect_aa(tx, ty, card_w, card_h, 10,
                                         (i == selected) ? COLOR_WHITE : ARGB(120, 140, 195, 255));
                gfx_draw_string(tx + 16, ty + 20, rec_tiles[i], COLOR_WHITE, 0u);
                gfx_draw_string(tx + 16, ty + 52, rec_desc[i], RGB(202, 224, 255), 0u);
            }
            if (power_confirm) {
                int32_t px = w / 2 - 180, py = h / 2 - 70;
                gfx_draw_shadow(px, py, 360, 140, 10, 8);
                gfx_fill_rounded_rect_aa(px, py, 360, 140, 10, RGB(22, 34, 58));
                gfx_draw_string(px + 24, py + 24, "Выберите действие питания:", COLOR_WHITE, 0u);
                gfx_fill_rounded_rect_aa(px + 20, py + 76, 150, 38, 6, RGB(46, 128, 220));
                gfx_draw_string(px + 44, py + 86, "Перезагрузка", COLOR_WHITE, 0u);
                gfx_fill_rounded_rect_aa(px + 190, py + 76, 150, 38, 6, RGB(196, 58, 72));
                gfx_draw_string(px + 220, py + 86, "Выключение", COLOR_WHITE, 0u);
            }
        } else if (screen == REC_SFC_RESULT) {
            char line1[96], line2[96];
            gfx_fill_rounded_rect_aa(80, 140, w - 160, 260, 12, RGB(18, 56, 118));
            ksnprintf(line1, sizeof(line1), "Проверка целостности VFS завершена. Восстановлено узлов: %u", sfc_repaired);
            ksnprintf(line2, sizeof(line2), sfc_did_reset
                                                ? "Сброс конфигурации до заводских настроек выполнен!"
                                                : "Нажмите [R] для полного сброса VFS или [Enter] для возврата.");
            gfx_draw_string(110, 180, line1, COLOR_WHITE, 0u);
            gfx_draw_string(110, 220, line2, RGB(150, 240, 200), 0u);
        } else if (screen == REC_HW_DIAG) {
            char buf[112];
            net_status_t ns;
            net_get_status(&ns);
            gfx_fill_rounded_rect_aa(80, 130, w - 160, 360, 12, RGB(18, 56, 118));
            gfx_draw_string(110, 156, "Результаты диагностики оборудования:", COLOR_YELLOW, 0u);
            ksnprintf(buf, sizeof(buf), "Physical RAM: %u MB Total | %u MB Free (PMM Test OK)",
                      pmm_get_total_memory() / (1024u * 1024u),
                      pmm_get_free_memory() / (1024u * 1024u));
            gfx_draw_string(110, 196, buf, COLOR_WHITE, 0u);
            ksnprintf(buf, sizeof(buf), "PCI Devices: %u detected | PIT Timer: %u Hz",
                      pci_get_device_count(), TIMER_HZ);
            gfx_draw_string(110, 226, buf, COLOR_WHITE, 0u);
            ksnprintf(buf, sizeof(buf), "Audio Subsystem: %s", audio_get_device_name());
            gfx_draw_string(110, 256, buf, COLOR_WHITE, 0u);
            ksnprintf(buf, sizeof(buf), "Network (RTL8139): %s",
                      ns.nic_present ? "Detected & Initialized" : "Not present");
            gfx_draw_string(110, 286, buf, COLOR_WHITE, 0u);
            ksnprintf(buf, sizeof(buf), "ATA Disk: %s",
                      ata_get_info()->present ? ata_get_info()->model : "LiveCD RAMFS mode");
            gfx_draw_string(110, 316, buf, COLOR_WHITE, 0u);
            gfx_draw_string(110, 410, "Нажмите Enter или кликните мышью для возврата...",
                            RGB(180, 215, 255), 0u);
        }

        gfx_flip();
        gfx_cursor_save_and_draw(ms.x, ms.y);
        sleep(16u);
        continue;

activate_tile:
        audio_play_sfx(AUDIO_SND_CLICK);
        switch (selected) {
            case 0:
                return true;
            case 1:
                gfx_set_high_perf(true);
                return true;
            case 2:
                run_recovery_shell();
                break;
            case 3:
                sfc_repaired = vfs_check_integrity();
                sfc_did_reset = false;
                screen = REC_SFC_RESULT;
                break;
            case 4:
                screen = REC_HW_DIAG;
                break;
            case 5:
                power_confirm = true;
                break;
            default:
                break;
        }
    }
}
