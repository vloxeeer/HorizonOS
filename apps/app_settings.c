/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_settings.c — Параметры системы (темы, CPUID, сеть, звук, recovery)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "pmm.h"
#include "audio.h"
#include "net.h"
#include "vfs.h"
#include "ata.h"
#include "io.h"
#include "kheap.h"
#include "string.h"

typedef struct {
    wm_window_t *win;
    int32_t      tab;
    char         msg[72];
} settings_state_t;

static const char *tab_names[5] = {
    "Персонализация", "Система", "Сеть", "Звук", "Восстановление"
};

static void settings_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    settings_state_t *st = (settings_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    int32_t side_w = 172, i;
    int32_t px = cx + side_w + 18;
    char buf[96];

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rect(cx, cy, side_w, ch, pal->win_bg);

    for (i = 0; i < 5; i++) {
        int32_t ty = cy + 16 + i * 40;
        if (i == st->tab) gfx_fill_rounded_rect_aa(cx + 10, ty, side_w - 20, 34, 7, pal->accent);
        gfx_draw_string(cx + 20, ty + 8, tab_names[i],
                        (i == st->tab) ? COLOR_WHITE : pal->text_primary, 0u);
    }

    gfx_draw_string(px, cy + 16, tab_names[st->tab], pal->accent, 0u);

    if (st->tab == 0) {
        gfx_draw_string(px, cy + 54, "Тема интерфейса:", pal->text_primary, 0u);
        gfx_fill_rounded_rect_aa(px, cy + 80, 120, 32, 6,
                                 pal->mode == THEME_DARK ? pal->accent : pal->control_bg);
        gfx_draw_string(px + 22, cy + 87, "Тёмная",
                        pal->mode == THEME_DARK ? COLOR_WHITE : pal->text_primary, 0u);

        gfx_fill_rounded_rect_aa(px + 132, cy + 80, 120, 32, 6,
                                 pal->mode == THEME_LIGHT ? pal->accent : pal->control_bg);
        gfx_draw_string(px + 154, cy + 87, "Светлая",
                        pal->mode == THEME_LIGHT ? COLOR_WHITE : pal->text_primary, 0u);

        gfx_draw_string(px, cy + 130, "Обои рабочего стола:", pal->text_primary, 0u);
        for (i = 0; i < 3; i++) {
            ksnprintf(buf, sizeof(buf), "Стиль %d", i + 1);
            gfx_fill_rounded_rect_aa(px + i * 108, cy + 156, 98, 32, 6,
                                     (gfx_get_wallpaper() == (uint8_t)i) ? pal->accent : pal->control_bg);
            gfx_draw_string(px + i * 108 + 14, cy + 163, buf,
                            (gfx_get_wallpaper() == (uint8_t)i) ? COLOR_WHITE : pal->text_primary, 0u);
        }

        gfx_fill_rounded_rect_aa(px, cy + 210, 210, 34, 6,
                                 gfx_get_night_light() ? pal->accent : pal->control_bg);
        gfx_draw_string(px + 14, cy + 218,
                        gfx_get_night_light() ? "Ночной свет: ВКЛ" : "Ночной свет: ВЫКЛ",
                        gfx_get_night_light() ? COLOR_WHITE : pal->text_primary, 0u);

        gfx_fill_rounded_rect_aa(px + 222, cy + 210, 210, 34, 6,
                                 gfx_get_high_perf() ? pal->accent : pal->control_bg);
        gfx_draw_string(px + 236, cy + 218,
                        gfx_get_high_perf() ? "Быстродействие: ВКЛ" : "Быстродействие: ВЫКЛ",
                        gfx_get_high_perf() ? COLOR_WHITE : pal->text_primary, 0u);
    } else if (st->tab == 1) {
        uint32_t eax, ebx, ecx, edx;
        char vendor[16];
        cpuid(0u, &eax, &ebx, &ecx, &edx);
        memcpy(vendor, &ebx, 4u); memcpy(vendor + 4, &edx, 4u); memcpy(vendor + 8, &ecx, 4u);
        vendor[12] = '\0';

        gfx_draw_string(px, cy + 56, "HorizonOS 2.0.0 \"Aurora Fluent Edition\"", pal->text_primary, 0u);
        ksnprintf(buf, sizeof(buf), "CPU Vendor: %s | SSE2: %s",
                  vendor, simd_is_sse2_supported() ? "Active (CR4.OSFXSR)" : "No");
        gfx_draw_string(px, cy + 88, buf, pal->text_secondary, 0u);
        ksnprintf(buf, sizeof(buf), "Display: %ux%ux%u bpp (FPS: %u)",
                  gfx_get_width(), gfx_get_height(), gfx_get_bpp(), gfx_get_fps());
        gfx_draw_string(px, cy + 116, buf, pal->text_secondary, 0u);
        ksnprintf(buf, sizeof(buf), "Memory: %u MB Total | %u MB Free",
                  pmm_get_total_memory() / (1024u * 1024u),
                  pmm_get_free_memory() / (1024u * 1024u));
        gfx_draw_string(px, cy + 144, buf, pal->text_secondary, 0u);
        ksnprintf(buf, sizeof(buf), "ATA Drive: %s",
                  ata_get_info()->present ? ata_get_info()->model : "LiveCD RAMFS");
        gfx_draw_string(px, cy + 172, buf, pal->text_secondary, 0u);
    } else if (st->tab == 2) {
        net_status_t ns; char ip[20], gw[20], dns[20];
        net_get_status(&ns);
        net_format_ip(ns.ip, ip, sizeof(ip));
        net_format_ip(ns.gateway, gw, sizeof(gw));
        net_format_ip(ns.dns, dns, sizeof(dns));

        ksnprintf(buf, sizeof(buf), "Адаптер: %s (%02X:%02X:%02X:%02X:%02X:%02X)",
                  ns.nic_present ? "Realtek RTL8139" : "Не найден",
                  ns.mac[0], ns.mac[1], ns.mac[2], ns.mac[3], ns.mac[4], ns.mac[5]);
        gfx_draw_string(px, cy + 56, buf, pal->text_primary, 0u);
        ksnprintf(buf, sizeof(buf), "IP: %s | Gateway: %s | DNS: %s", ip, gw, dns);
        gfx_draw_string(px, cy + 88, buf, pal->text_secondary, 0u);
        ksnprintf(buf, sizeof(buf), "RX: %u pkts | TX: %u pkts", ns.rx_packets, ns.tx_packets);
        gfx_draw_string(px, cy + 116, buf, pal->text_secondary, 0u);

        gfx_fill_rounded_rect_aa(px, cy + 156, 150, 34, 6, pal->accent);
        gfx_draw_string(px + 18, cy + 164, "Обновить DHCP", COLOR_WHITE, 0u);
        gfx_fill_rounded_rect_aa(px + 164, cy + 156, 150, 34, 6, pal->control_bg);
        gfx_draw_string(px + 184, cy + 164, "Ping Gateway", pal->text_primary, 0u);
    } else if (st->tab == 3) {
        ksnprintf(buf, sizeof(buf), "Устройство вывода: %s", audio_get_device_name());
        gfx_draw_string(px, cy + 56, buf, pal->text_primary, 0u);
        ksnprintf(buf, sizeof(buf), "Громкость: %u%% (%s)",
                  audio_get_volume(), audio_is_muted() ? "Без звука" : "Активен");
        gfx_draw_string(px, cy + 88, buf, pal->text_secondary, 0u);

        gfx_fill_rounded_rect_aa(px, cy + 130, 76, 34, 6, pal->control_bg);
        gfx_draw_string(px + 20, cy + 138, "Vol -", pal->text_primary, 0u);
        gfx_fill_rounded_rect_aa(px + 86, cy + 130, 76, 34, 6, pal->control_bg);
        gfx_draw_string(px + 106, cy + 138, "Vol +", pal->text_primary, 0u);
        gfx_fill_rounded_rect_aa(px + 172, cy + 130, 96, 34, 6, pal->control_bg);
        gfx_draw_string(px + 188, cy + 138, "Mute", pal->text_primary, 0u);
        gfx_fill_rounded_rect_aa(px + 278, cy + 130, 128, 34, 6, pal->accent);
        gfx_draw_string(px + 292, cy + 138, "Тест звука", COLOR_WHITE, 0u);
    } else if (st->tab == 4) {
        gfx_draw_string(px, cy + 56, "Целостность файлов и накопитель:", pal->text_primary, 0u);
        gfx_fill_rounded_rect_aa(px, cy + 92, 190, 34, 6, pal->accent);
        gfx_draw_string(px + 14, cy + 100, "Проверить VFS (SFC)", COLOR_WHITE, 0u);
        gfx_fill_rounded_rect_aa(px + 202, cy + 92, 180, 34, 6, pal->control_bg);
        gfx_draw_string(px + 220, cy + 100, "Синхр. ATA диск", pal->text_primary, 0u);
    }

    if (st->msg[0] != '\0') {
        gfx_draw_string(px, cy + ch - 34, st->msg, pal->accent, 0u);
    }
}

static void settings_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    settings_state_t *st = (settings_state_t *)win->user_data;
    int32_t px = 190;
    if (btn != WM_MOUSE_LEFT) return;

    if (mx < 172) {
        int32_t t = (my - 16) / 40;
        if (t >= 0 && t < 5) { st->tab = t; st->msg[0] = '\0'; audio_play_sfx(AUDIO_SND_CLICK); }
        return;
    }

    if (st->tab == 0) {
        if (my >= 80 && my < 112) {
            if (mx >= px && mx < px + 120) gfx_set_theme(THEME_DARK);
            else if (mx >= px + 132 && mx < px + 252) gfx_set_theme(THEME_LIGHT);
        } else if (my >= 156 && my < 188) {
            int32_t i = (mx - px) / 108;
            if (i >= 0 && i < 3) gfx_set_wallpaper((uint8_t)i);
        } else if (my >= 210 && my < 244) {
            if (mx >= px && mx < px + 210) gfx_set_night_light(!gfx_get_night_light());
            else if (mx >= px + 222 && mx < px + 432) gfx_set_high_perf(!gfx_get_high_perf());
        }
    } else if (st->tab == 2 && my >= 156 && my < 190) {
        if (mx >= px && mx < px + 150) {
            strcpy(st->msg, net_dhcp_renew() ? "DHCP обновлён успешно" : "Используется NAT fallback");
        } else if (mx >= px + 164 && mx < px + 314) {
            net_status_t ns; net_get_status(&ns);
            int32_t rtt = net_ping(ns.gateway, 1200u);
            if (rtt >= 0) ksnprintf(st->msg, sizeof(st->msg), "Ping Gateway OK: %d ms", rtt);
            else strcpy(st->msg, "Ping Gateway timeout");
        }
    } else if (st->tab == 3 && my >= 130 && my < 164) {
        if (mx >= px && mx < px + 76) {
            uint8_t v = audio_get_volume(); audio_set_volume(v > 10u ? v - 10u : 0u);
        } else if (mx >= px + 86 && mx < px + 162) {
            uint8_t v = audio_get_volume(); audio_set_volume(v + 10u <= 100u ? v + 10u : 100u);
        } else if (mx >= px + 172 && mx < px + 268) {
            audio_toggle_mute();
        } else if (mx >= px + 278 && mx < px + 406) {
            audio_play_sfx(AUDIO_SND_STARTUP);
            strcpy(st->msg, "Воспроизведён тестовый аккорд");
        }
    } else if (st->tab == 4 && my >= 92 && my < 126) {
        if (mx >= px && mx < px + 190) {
            ksnprintf(st->msg, sizeof(st->msg), "SFC проверка завершена: исправлено %u", vfs_check_integrity());
        } else if (mx >= px + 202 && mx < px + 382) {
            strcpy(st->msg, vfs_sync_to_disk() ? "Данные записаны на ATA диск" : "Диск ATA не найден");
        }
    }
    audio_play_sfx(AUDIO_SND_CLICK);
}

static void settings_close(wm_window_t *win) { if (win->user_data) kfree(win->user_data); }

void app_settings_launch(void)
{
    settings_state_t *st = (settings_state_t *)kmalloc(sizeof(settings_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    st->win = wm_create_window("Параметры", 160, 74, 670, 410, RGB(112, 134, 168));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = settings_paint;
    st->win->on_mouse_down = settings_mouse_down;
    st->win->on_close      = settings_close;
}
