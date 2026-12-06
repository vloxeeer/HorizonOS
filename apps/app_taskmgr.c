/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_taskmgr.c — Диспетчер задач (графики FPS/RAM/Сеть, процессы, PCI)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "pmm.h"
#include "kheap.h"
#include "task.h"
#include "pci.h"
#include "net.h"
#include "timer.h"
#include "audio.h"
#include "string.h"

#define TM_SAMPLES 48

typedef struct {
    wm_window_t *win;
    int32_t      tab;
    uint8_t      fps_hist[TM_SAMPLES];
    uint8_t      ram_hist[TM_SAMPLES];
    uint32_t     last_sample_ms;
} taskmgr_state_t;

static void tm_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    taskmgr_state_t *st = (taskmgr_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    uint32_t now = timer_get_uptime_ms();
    int32_t i;
    char buf[96];

    if ((uint32_t)(now - st->last_sample_ms) >= 350u) {
        uint32_t total = pmm_get_total_memory();
        uint32_t used  = pmm_get_used_memory();
        uint32_t fps   = gfx_get_fps();
        for (i = 1; i < TM_SAMPLES; i++) {
            st->fps_hist[i - 1] = st->fps_hist[i];
            st->ram_hist[i - 1] = st->ram_hist[i];
        }
        st->fps_hist[TM_SAMPLES - 1] = (uint8_t)(fps > 120u ? 120u : fps);
        st->ram_hist[TM_SAMPLES - 1] = (uint8_t)(total ? (used * 100u) / total : 10u);
        st->last_sample_ms = now;
    }

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rect(cx, cy, cw, 40, pal->title_bg);
    {
        const char *tabs[3] = { "Производительность", "Процессы", "Устройства PCI" };
        for (i = 0; i < 3; i++) {
            int32_t tx = cx + 12 + i * 176;
            gfx_fill_rounded_rect_aa(tx, cy + 6, 168, 28, 6, (st->tab == i) ? pal->accent : pal->control_bg);
            gfx_draw_string(tx + 12, cy + 11, tabs[i],
                            (st->tab == i) ? COLOR_WHITE : pal->text_primary, 0u);
        }
    }

    if (st->tab == 0) {
        net_status_t ns;
        kheap_stats_t ks;
        net_get_status(&ns);
        kheap_get_stats(&ks);

        ksnprintf(buf, sizeof(buf), "FPS: %u Hz | CPU: %u%% | Uptime: %u s | Heap: %u KB",
                  gfx_get_fps(), task_get_cpu_usage(), now / 1000u, ks.used_size / 1024u);
        gfx_draw_string(cx + 18, cy + 52, buf, pal->text_primary, 0u);

        gfx_fill_rounded_rect_aa(cx + 18, cy + 80, cw - 36, 110, 8, pal->win_bg);
        gfx_draw_string(cx + 28, cy + 88, "Frame Rate (0..120 FPS)", pal->accent, 0u);
        for (i = 1; i < TM_SAMPLES; i++) {
            int32_t x0 = cx + 28 + ((i - 1) * (cw - 60)) / (TM_SAMPLES - 1);
            int32_t x1 = cx + 28 + (i * (cw - 60)) / (TM_SAMPLES - 1);
            int32_t y0 = cy + 180 - (st->fps_hist[i - 1] * 68) / 120;
            int32_t y1 = cy + 180 - (st->fps_hist[i] * 68) / 120;
            gfx_draw_aa_line(x0, y0, x1, y1, RGB(64, 212, 168));
        }

        gfx_fill_rounded_rect_aa(cx + 18, cy + 204, cw - 36, 110, 8, pal->win_bg);
        ksnprintf(buf, sizeof(buf), "RAM Usage: %u / %u MB (%u%%)",
                  pmm_get_used_memory() / (1024u * 1024u),
                  pmm_get_total_memory() / (1024u * 1024u),
                  st->ram_hist[TM_SAMPLES - 1]);
        gfx_draw_string(cx + 28, cy + 212, buf, RGB(96, 168, 255), 0u);
        for (i = 1; i < TM_SAMPLES; i++) {
            int32_t x0 = cx + 28 + ((i - 1) * (cw - 60)) / (TM_SAMPLES - 1);
            int32_t x1 = cx + 28 + (i * (cw - 60)) / (TM_SAMPLES - 1);
            int32_t y0 = cy + 304 - (st->ram_hist[i - 1] * 68) / 100;
            int32_t y1 = cy + 304 - (st->ram_hist[i] * 68) / 100;
            gfx_draw_aa_line(x0, y0, x1, y1, RGB(96, 168, 255));
        }

        ksnprintf(buf, sizeof(buf), "Network: RX %u B/s | TX %u B/s | Windows: %u",
                  ns.rx_bps, ns.tx_bps, wm_get_window_count());
        gfx_draw_string(cx + 18, cy + 332, buf, pal->text_secondary, 0u);
    } else if (st->tab == 1) {
        task_info_t list[16];
        uint32_t cnt = task_list_snapshot(list, 14u), idx;
        gfx_draw_string(cx + 18, cy + 52, "PID   Name                  State      Ticks", pal->accent, 0u);
        for (idx = 0u; idx < cnt; idx++) {
            ksnprintf(buf, sizeof(buf), "%-5u %-21s %-10s %u",
                      list[idx].id, list[idx].name,
                      (list[idx].state == TASK_RUNNING) ? "Running" : "Ready", list[idx].cpu_ticks);
            gfx_draw_string(cx + 18, cy + 80 + (int32_t)idx * 22, buf, pal->text_primary, 0u);
        }
    } else {
        uint32_t idx;
        gfx_draw_string(cx + 18, cy + 52, "Bus:Slot  Vendor:Dev  Vendor & Class", pal->accent, 0u);
        for (idx = 0u; idx < pci_get_device_count() && idx < 14u; idx++) {
            const pci_device_t *d = pci_get_device(idx);
            if (d != NULL) {
                ksnprintf(buf, sizeof(buf), "%02X:%02X.%u   %04X:%04X   %s / %s",
                          d->bus, d->slot, d->func, d->vendor_id, d->device_id,
                          pci_vendor_name(d->vendor_id), pci_class_name(d->class_code, d->subclass));
                gfx_draw_string(cx + 18, cy + 80 + (int32_t)idx * 22, buf, pal->text_primary, 0u);
            }
        }
    }
}

static void tm_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    taskmgr_state_t *st = (taskmgr_state_t *)win->user_data;
    if (btn != WM_MOUSE_LEFT) return;
    if (my >= 6 && my < 34) {
        int32_t t = (mx - 12) / 176;
        if (t >= 0 && t < 3) { st->tab = t; audio_play_sfx(AUDIO_SND_CLICK); }
    }
}

static void tm_close(wm_window_t *win) { if (win->user_data) kfree(win->user_data); }

void app_taskmgr_launch(void)
{
    taskmgr_state_t *st = (taskmgr_state_t *)kmalloc(sizeof(taskmgr_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    st->win = wm_create_window("Диспетчер задач", 210, 90, 620, 420, RGB(72, 188, 128));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = tm_paint;
    st->win->on_mouse_down = tm_mouse_down;
    st->win->on_close      = tm_close;
}
