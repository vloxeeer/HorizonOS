/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_calc.c — Калькулятор Fluent Design
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "audio.h"
#include "kheap.h"
#include "string.h"

typedef struct {
    wm_window_t *win;
    int32_t      acc;
    int32_t      cur;
    char         op;
    bool         fresh;
    char         disp[32];
} calc_state_t;

static const char *btn_labels[16] = {
    "7", "8", "9", "/",
    "4", "5", "6", "*",
    "1", "2", "3", "-",
    "C", "0", "=", "+"
};

static void calc_update_disp(calc_state_t *st)
{
    ksnprintf(st->disp, sizeof(st->disp), "%d", st->cur);
}

static void calc_apply(calc_state_t *st)
{
    if (st->op == '+') st->acc += st->cur;
    else if (st->op == '-') st->acc -= st->cur;
    else if (st->op == '*') st->acc *= st->cur;
    else if (st->op == '/') st->acc = (st->cur != 0) ? (st->acc / st->cur) : 0;
    else st->acc = st->cur;
    st->cur = st->acc;
    calc_update_disp(st);
}

static void calc_press(calc_state_t *st, char ch)
{
    if (ch >= '0' && ch <= '9') {
        if (st->fresh) { st->cur = 0; st->fresh = false; }
        st->cur = st->cur * 10 + (ch - '0');
        calc_update_disp(st);
    } else if (ch == 'C' || ch == 'c') {
        st->acc = 0; st->cur = 0; st->op = 0; st->fresh = true;
        calc_update_disp(st);
    } else if (ch == '=') {
        calc_apply(st);
        st->op = 0;
        st->fresh = true;
    } else if (ch == '+' || ch == '-' || ch == '*' || ch == '/') {
        if (!st->fresh) calc_apply(st);
        else st->acc = st->cur;
        st->op = ch;
        st->fresh = true;
    }
    audio_play_sfx(AUDIO_SND_CLICK);
}

static void calc_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    calc_state_t *st = (calc_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    int32_t i;

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rounded_rect_aa(cx + 12, cy + 12, cw - 24, 54, 8, pal->win_bg);
    gfx_draw_string(cx + cw - 24 - gfx_measure_string(st->disp), cy + 30,
                    st->disp, pal->text_primary, 0u);

    for (i = 0; i < 16; i++) {
        int32_t col = i % 4, row = i / 4;
        int32_t bw = (cw - 36) / 4, bh = (ch - 96) / 4;
        int32_t bx = cx + 12 + col * (bw + 4);
        int32_t by = cy + 78 + row * (bh + 4);
        bool is_op = (col == 3 || i == 14);
        gfx_fill_rounded_rect_aa(bx, by, bw, bh, 7, is_op ? pal->accent : pal->control_bg);
        gfx_draw_string(bx + bw / 2 - 5, by + bh / 2 - 9, btn_labels[i],
                        is_op ? COLOR_WHITE : pal->text_primary, 0u);
    }
}

static void calc_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    calc_state_t *st = (calc_state_t *)win->user_data;
    int32_t cw = win->w - 2, ch = win->h - WM_TITLEBAR_HEIGHT - 1;
    int32_t bw = (cw - 36) / 4, bh = (ch - 96) / 4;
    if (btn != WM_MOUSE_LEFT || my < 78) return;
    {
        int32_t col = (mx - 12) / (bw + 4);
        int32_t row = (my - 78) / (bh + 4);
        if (col >= 0 && col < 4 && row >= 0 && row < 4) {
            calc_press(st, btn_labels[row * 4 + col][0]);
        }
    }
}

static void calc_key(wm_window_t *win, const key_event_t *ev)
{
    calc_state_t *st = (calc_state_t *)win->user_data;
    if (!ev->pressed) return;
    if (ev->code == KEY_ENTER) calc_press(st, '=');
    else if (ev->code == KEY_ESCAPE) calc_press(st, 'C');
    else if (ev->code == KEY_CHAR) calc_press(st, (char)ev->ch);
}

static void calc_close(wm_window_t *win) { if (win->user_data) kfree(win->user_data); }

void app_calc_launch(void)
{
    calc_state_t *st = (calc_state_t *)kmalloc(sizeof(calc_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    st->fresh = true;
    calc_update_disp(st);
    st->win = wm_create_window("Калькулятор", 280, 120, 290, 360, RGB(76, 168, 224));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = calc_paint;
    st->win->on_mouse_down = calc_mouse_down;
    st->win->on_key        = calc_key;
    st->win->on_close      = calc_close;
}
