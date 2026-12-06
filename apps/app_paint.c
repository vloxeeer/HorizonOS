/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_paint.c — Растровый редактор Paint с экспортом .bmp в VFS
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "mouse.h"
#include "audio.h"
#include "kheap.h"
#include "string.h"

#define PAINT_CW 460
#define PAINT_CH 300

typedef struct {
    wm_window_t *win;
    uint32_t    *canvas;
    uint32_t     brush_col;
    int32_t      brush_rad;
    bool         drawing;
    char         status[48];
} paint_state_t;

static const uint32_t palette_cols[8] = {
    RGB(20, 24, 34), RGB(255, 255, 255), RGB(236, 72, 88), RGB(56, 146, 255),
    RGB(62, 212, 146), RGB(250, 198, 56), RGB(176, 98, 246), RGB(246, 132, 62)
};

static void paint_dot(paint_state_t *st, int32_t x, int32_t y)
{
    int32_t dy, dx, r = st->brush_rad;
    for (dy = -r; dy <= r; dy++) {
        for (dx = -r; dx <= r; dx++) {
            int32_t px = x + dx, py = y + dy;
            if (dx * dx + dy * dy <= r * r &&
                px >= 0 && px < PAINT_CW && py >= 0 && py < PAINT_CH) {
                st->canvas[py * PAINT_CW + px] = st->brush_col;
            }
        }
    }
}

static void paint_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    paint_state_t *st = (paint_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    mouse_state_t ms;
    int32_t i, y;

    mouse_get_state(&ms);
    if (st->drawing && ms.left_btn) {
        int32_t lx = (ms.x - (win->x + WM_BORDER_SIZE)) - 14;
        int32_t ly = (ms.y - (win->y + WM_TITLEBAR_HEIGHT)) - 48;
        paint_dot(st, lx, ly);
    } else if (!ms.left_btn) {
        st->drawing = false;
    }

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rect(cx, cy, cw, 40, pal->title_bg);

    for (i = 0; i < 8; i++) {
        gfx_fill_rounded_rect_aa(cx + 10 + i * 28, cy + 8, 22, 22, 4, palette_cols[i]);
        if (st->brush_col == palette_cols[i]) {
            gfx_draw_rounded_rect_aa(cx + 9 + i * 28, cy + 7, 24, 24, 4, COLOR_WHITE);
        }
    }
    gfx_fill_rounded_rect_aa(cx + 250, cy + 6, 56, 28, 6, pal->control_bg);
    gfx_draw_string(cx + 258, cy + 11, "Clear", pal->text_primary, 0u);
    gfx_fill_rounded_rect_aa(cx + 314, cy + 6, 92, 28, 6, pal->accent);
    gfx_draw_string(cx + 324, cy + 11, "Save BMP", COLOR_WHITE, 0u);

    for (y = 0; y < PAINT_CH && cy + 48 + y < cy + ch - 24; y++) {
        memcpy(gfx_get_backbuffer() + (uint32_t)(cy + 48 + y) * gfx_get_width() + (uint32_t)(cx + 14),
               st->canvas + y * PAINT_CW, PAINT_CW * 4u);
    }

    gfx_fill_rect(cx, cy + ch - 24, cw, 24, pal->title_bg);
    gfx_draw_string(cx + 10, cy + ch - 20, st->status, pal->text_secondary, 0u);
}

static void paint_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    paint_state_t *st = (paint_state_t *)win->user_data;
    if (btn != WM_MOUSE_LEFT) return;

    if (my >= 6 && my < 34) {
        if (mx >= 10 && mx < 10 + 8 * 28) {
            st->brush_col = palette_cols[(mx - 10) / 28];
        } else if (mx >= 250 && mx < 306) {
            fast_memset32_sse2(st->canvas, COLOR_WHITE, PAINT_CW * PAINT_CH);
            strcpy(st->status, "Canvas cleared");
        } else if (mx >= 314 && mx < 406) {
            gfx_save_bmp_rect("/home/Pictures/drawing.bmp", win->x + 15, win->y + 80, PAINT_CW, PAINT_CH);
            strcpy(st->status, "Saved /home/Pictures/drawing.bmp");
            wm_notify("Paint", "Saved /home/Pictures/drawing.bmp");
        }
        audio_play_sfx(AUDIO_SND_CLICK);
        return;
    }

    if (mx >= 14 && mx < 14 + PAINT_CW && my >= 48 && my < 48 + PAINT_CH) {
        st->drawing = true;
        paint_dot(st, mx - 14, my - 48);
    }
}

static void paint_mouse_up(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    paint_state_t *st = (paint_state_t *)win->user_data;
    (void)mx; (void)my; (void)btn;
    st->drawing = false;
}

static void paint_close(wm_window_t *win)
{
    paint_state_t *st = (paint_state_t *)win->user_data;
    if (st != NULL) {
        if (st->canvas != NULL) kfree(st->canvas);
        kfree(st);
    }
}

void app_paint_launch(void)
{
    paint_state_t *st = (paint_state_t *)kmalloc(sizeof(paint_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    st->canvas = (uint32_t *)kmalloc(PAINT_CW * PAINT_CH * 4u);
    if (st->canvas == NULL) { kfree(st); return; }
    fast_memset32_sse2(st->canvas, COLOR_WHITE, PAINT_CW * PAINT_CH);
    st->brush_col = palette_cols[3];
    st->brush_rad = 4;
    strcpy(st->status, "Hold left mouse button to draw");
    st->win = wm_create_window("Horizon Paint", 200, 80, 492, 412, RGB(234, 96, 152));
    if (st->win == NULL) { kfree(st->canvas); kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = paint_paint;
    st->win->on_mouse_down = paint_mouse_down;
    st->win->on_mouse_up   = paint_mouse_up;
    st->win->on_close      = paint_close;
}
