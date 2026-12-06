/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_media.c — Аудиоплеер и визуализатор (ADSR-синтезатор)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "audio.h"
#include "timer.h"
#include "kheap.h"
#include "string.h"

typedef struct {
    wm_window_t *win;
    int32_t      track;
    bool         playing;
    uint32_t     step;
    uint32_t     last_note_ms;
} media_state_t;

static const char *track_names[3] = {
    "01. Aurora Fluent Theme",
    "02. Midnight Synth Pulse",
    "03. Horizon Kernel Chime"
};

static const uint16_t track_notes[3][8] = {
    { 523u, 659u, 784u, 988u, 784u, 659u, 587u, 523u },
    { 440u, 523u, 659u, 880u, 659u, 523u, 494u, 440u },
    { 392u, 494u, 587u, 784u, 988u, 784u, 587u, 392u }
};

static void media_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    media_state_t *st = (media_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    uint32_t now = timer_get_uptime_ms();
    int32_t i;

    if (st->playing && (uint32_t)(now - st->last_note_ms) >= 320u) {
        uint16_t freq = track_notes[st->track][st->step % 8u];
        audio_play_tone(freq, 260u);
        st->step++;
        st->last_note_ms = now;
    }

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_draw_string(cx + 18, cy + 16, track_names[st->track], pal->text_primary, 0u);
    {
        char dev[64];
        ksnprintf(dev, sizeof(dev), "Audio Device: %s | Vol: %u%%",
                  audio_get_device_name(), audio_get_volume());
        gfx_draw_string(cx + 18, cy + 40, dev, pal->text_secondary, 0u);
    }

    gfx_fill_rounded_rect_aa(cx + 18, cy + 72, cw - 36, 120, 10, pal->win_bg);
    for (i = 0; i < 16; i++) {
        int32_t bar_h = st->playing
                            ? 22 + (int32_t)(((now / 35u + (uint32_t)i * 19u) % 72u))
                            : 12;
        int32_t bx = cx + 32 + i * ((cw - 64) / 16);
        int32_t by = cy + 180 - bar_h;
        gfx_fill_rounded_rect_aa(bx, by, 14, bar_h, 4, pal->accent);
    }

    gfx_fill_rounded_rect_aa(cx + 18, cy + 210, 76, 36, 8, pal->control_bg);
    gfx_draw_string(cx + 34, cy + 219, "Prev", pal->text_primary, 0u);

    gfx_fill_rounded_rect_aa(cx + 106, cy + 210, 112, 36, 8, pal->accent);
    gfx_draw_string(cx + 132, cy + 219, st->playing ? "Pause" : "Play", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect_aa(cx + 230, cy + 210, 76, 36, 8, pal->control_bg);
    gfx_draw_string(cx + 246, cy + 219, "Next", pal->text_primary, 0u);
}

static void media_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    media_state_t *st = (media_state_t *)win->user_data;
    if (btn != WM_MOUSE_LEFT || my < 210 || my >= 246) return;

    if (mx >= 18 && mx < 94) {
        st->track = (st->track + 2) % 3;
        st->step = 0u;
    } else if (mx >= 106 && mx < 218) {
        st->playing = !st->playing;
        st->last_note_ms = 0u;
    } else if (mx >= 230 && mx < 306) {
        st->track = (st->track + 1) % 3;
        st->step = 0u;
    }
}

static void media_close(wm_window_t *win) { if (win->user_data) kfree(win->user_data); }

void app_media_launch(void)
{
    media_state_t *st = (media_state_t *)kmalloc(sizeof(media_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    st->win = wm_create_window("Аудиоплеер", 240, 110, 440, 310, RGB(172, 102, 246));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = media_paint;
    st->win->on_mouse_down = media_mouse_down;
    st->win->on_close      = media_close;
}
