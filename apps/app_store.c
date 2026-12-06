/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_store.c — Horizon Store (менеджер пакетов .hpkg в /apps/)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "vfs.h"
#include "audio.h"
#include "kheap.h"
#include "string.h"

typedef struct {
    const char *id;
    const char *name;
    const char *ver;
    const char *desc;
    const char *payload;
    uint32_t    color;
} store_pkg_t;

static const store_pkg_t catalog[5] = {
    { "sysbench",   "SysBench CPU",      "2.0", "Benchmark SSE2, PMM & RTC precision.",
      "HPKG=SysBench\nVERSION=2.0\nCATEGORY=Benchmark\nSTATUS=Installed\n", RGB(56, 152, 255) },
    { "hexdump",    "HexView Pro",       "1.4", "Inspect binary files & MBR headers.",
      "HPKG=HexView\nVERSION=1.4\nCATEGORY=Utility\nSTATUS=Installed\n", RGB(126, 98, 245) },
    { "aurorapack", "Aurora Theme Pack", "2.1", "Extra Fluent wallpapers & sound pack.",
      "HPKG=AuroraPack\nVERSION=2.1\nCATEGORY=Personalization\nSTATUS=Installed\n", RGB(48, 204, 174) },
    { "netdiag",    "Horizon NetDiag",   "2.0", "Packet tracer & RTL8139 diagnostics.",
      "HPKG=NetDiag\nVERSION=2.0\nCATEGORY=Network\nSTATUS=Installed\n", RGB(242, 168, 52) },
    { "devdocs",    "Kernel DevDocs",    "2.0", "Reference manual for HorizonFS & IDT.",
      "HPKG=DevDocs\nVERSION=2.0\nCATEGORY=Docs\nSTATUS=Installed\n", RGB(224, 92, 128) }
};

typedef struct {
    wm_window_t *win;
    char         status[64];
} store_state_t;

static bool is_pkg_installed(const char *id)
{
    char path[96];
    ksnprintf(path, sizeof(path), "/apps/%s.hpkg", id);
    return vfs_find(path) != NULL;
}

static void store_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    store_state_t *st = (store_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    int32_t i;

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rect(cx, cy, cw, 56, pal->title_bg);
    gfx_draw_string(cx + 18, cy + 10, "Horizon Store  |  Пакеты приложений (.hpkg -> /apps/)",
                    pal->text_primary, 0u);
    gfx_draw_string(cx + 18, cy + 32, st->status, pal->accent, 0u);

    for (i = 0; i < 5; i++) {
        int32_t py = cy + 68 + i * 72;
        bool inst = is_pkg_installed(catalog[i].id);
        gfx_fill_rounded_rect_aa(cx + 16, py, cw - 32, 62, 8, pal->win_bg);
        gfx_fill_rounded_rect_aa(cx + 28, py + 12, 38, 38, 8, catalog[i].color);
        gfx_draw_string(cx + 80, py + 10, catalog[i].name, pal->text_primary, 0u);
        gfx_draw_string(cx + 80, py + 32, catalog[i].desc, pal->text_secondary, 0u);

        if (inst) {
            gfx_fill_rounded_rect_aa(cx + cw - 196, py + 15, 76, 32, 6, pal->control_bg);
            gfx_draw_string(cx + cw - 180, py + 22, "Open", pal->text_primary, 0u);
            gfx_fill_rounded_rect_aa(cx + cw - 110, py + 15, 78, 32, 6, RGB(196, 68, 78));
            gfx_draw_string(cx + cw - 98, py + 22, "Remove", COLOR_WHITE, 0u);
        } else {
            gfx_fill_rounded_rect_aa(cx + cw - 126, py + 15, 94, 32, 6, pal->accent);
            gfx_draw_string(cx + cw - 108, py + 22, "Install", COLOR_WHITE, 0u);
        }
    }
}

static void store_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    store_state_t *st = (store_state_t *)win->user_data;
    int32_t cw = win->w - 2, i;
    if (btn != WM_MOUSE_LEFT) return;

    for (i = 0; i < 5; i++) {
        int32_t py = 68 + i * 72;
        if (my >= py + 15 && my < py + 47) {
            char path[96];
            ksnprintf(path, sizeof(path), "/apps/%s.hpkg", catalog[i].id);
            if (is_pkg_installed(catalog[i].id)) {
                if (mx >= cw - 196 && mx < cw - 120) {
                    app_run_hpkg(path);
                    return;
                }
                if (mx >= cw - 110 && mx < cw - 32) {
                    vfs_delete(path);
                    ksnprintf(st->status, sizeof(st->status), "Removed %s.hpkg", catalog[i].id);
                    audio_play_sfx(AUDIO_SND_CLICK);
                    return;
                }
            } else if (mx >= cw - 126 && mx < cw - 32) {
                vfs_write_text_file(path, catalog[i].payload);
                wm_register_installed_app(catalog[i].name, path);
                ksnprintf(st->status, sizeof(st->status), "Installed %s (%s)", catalog[i].name, path);
                wm_notify("Package installed", catalog[i].name);
                return;
            }
        }
    }
}

static void store_close(wm_window_t *win)
{
    if (win->user_data != NULL) kfree(win->user_data);
}

void app_store_launch(void)
{
    store_state_t *st = (store_state_t *)kmalloc(sizeof(store_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    strcpy(st->status, "Ready. Packages are installed to HorizonFS /apps/");
    st->win = wm_create_window("Horizon Store", 150, 64, 660, 460, RGB(44, 198, 168));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = store_paint;
    st->win->on_mouse_down = store_mouse_down;
    st->win->on_close      = store_close;
}
