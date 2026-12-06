/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_minesweeper.c — Сапёр (9x9, 10 мин, флаги ПКМ)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "timer.h"
#include "audio.h"
#include "kheap.h"
#include "string.h"

#define MS_N 9
#define MS_MINES 10

typedef struct {
    wm_window_t *win;
    uint8_t      mines[MS_N][MS_N];
    uint8_t      adj[MS_N][MS_N];
    uint8_t      state[MS_N][MS_N];
    bool         game_over;
    bool         won;
    uint32_t     seed;
} mine_state_t;

static uint32_t ms_rand(mine_state_t *st)
{
    st->seed = st->seed * 1664525u + 1013904223u;
    return (st->seed >> 16) & 0x7FFFu;
}

static void ms_reset(mine_state_t *st)
{
    int r, c, placed = 0;
    memset(st->mines, 0, sizeof(st->mines));
    memset(st->adj,   0, sizeof(st->adj));
    memset(st->state, 0, sizeof(st->state));
    st->game_over = false;
    st->won = false;
    if (st->seed == 0u) st->seed = timer_get_uptime_ms() + 1337u;

    while (placed < MS_MINES) {
        r = (int)(ms_rand(st) % MS_N);
        c = (int)(ms_rand(st) % MS_N);
        if (st->mines[r][c] == 0u) { st->mines[r][c] = 1u; placed++; }
    }
    for (r = 0; r < MS_N; r++) {
        for (c = 0; c < MS_N; c++) {
            int dr, dc;
            uint8_t cnt = 0u;
            for (dr = -1; dr <= 1; dr++) {
                for (dc = -1; dc <= 1; dc++) {
                    int nr = r + dr, nc = c + dc;
                    if (nr >= 0 && nr < MS_N && nc >= 0 && nc < MS_N && st->mines[nr][nc]) cnt++;
                }
            }
            st->adj[r][c] = cnt;
        }
    }
}

static void ms_reveal(mine_state_t *st, int r, int c)
{
    int dr, dc;
    if (r < 0 || r >= MS_N || c < 0 || c >= MS_N) return;
    if (st->state[r][c] != 0u) return;
    st->state[r][c] = 1u;
    if (st->mines[r][c]) { st->game_over = true; audio_play_sfx(AUDIO_SND_ERROR); return; }
    if (st->adj[r][c] == 0u) {
        for (dr = -1; dr <= 1; dr++)
            for (dc = -1; dc <= 1; dc++)
                ms_reveal(st, r + dr, c + dc);
    }
}

static void ms_check_win(mine_state_t *st)
{
    int r, c, hidden = 0;
    for (r = 0; r < MS_N; r++)
        for (c = 0; c < MS_N; c++)
            if (st->state[r][c] != 1u) hidden++;
    if (hidden == MS_MINES && !st->game_over) {
        st->won = true;
        st->game_over = true;
        audio_play_sfx(AUDIO_SND_STARTUP);
    }
}

static void ms_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    mine_state_t *st = (mine_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    int r, c;
    const char *msg = st->won ? "Победа!" : (st->game_over ? "Взрыв! Игра окончена" : "ЛКМ: открыть | ПКМ: флаг");

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rounded_rect_aa(cx + 14, cy + 10, 108, 30, 6, pal->accent);
    gfx_draw_string(cx + 24, cy + 16, "Новая игра", COLOR_WHITE, 0u);
    gfx_draw_string(cx + 134, cy + 16, msg, pal->text_primary, 0u);

    for (r = 0; r < MS_N; r++) {
        for (c = 0; c < MS_N; c++) {
            int32_t bx = cx + 18 + c * 32;
            int32_t by = cy + 54 + r * 32;
            if (st->state[r][c] == 1u) {
                gfx_fill_rounded_rect_aa(bx, by, 29, 29, 4,
                                         st->mines[r][c] ? RGB(220, 60, 72) : pal->win_bg);
                if (st->mines[r][c]) {
                    gfx_draw_string(bx + 9, by + 6, "*", COLOR_WHITE, 0u);
                } else if (st->adj[r][c] > 0u) {
                    char d[2] = { (char)('0' + st->adj[r][c]), '\0' };
                    gfx_draw_string(bx + 9, by + 6, d, pal->accent, 0u);
                }
            } else {
                gfx_fill_rounded_rect_aa(bx, by, 29, 29, 4, pal->control_bg);
                if (st->state[r][c] == 2u) gfx_draw_string(bx + 9, by + 6, "F", RGB(246, 178, 52), 0u);
                else if (st->game_over && st->mines[r][c]) gfx_draw_string(bx + 9, by + 6, "*", RGB(220, 70, 80), 0u);
            }
        }
    }
}

static void ms_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    mine_state_t *st = (mine_state_t *)win->user_data;
    if (btn == WM_MOUSE_LEFT && mx >= 14 && mx < 122 && my >= 10 && my < 40) {
        ms_reset(st);
        audio_play_sfx(AUDIO_SND_CLICK);
        return;
    }
    if (st->game_over) return;
    if (mx >= 18 && my >= 54) {
        int c = (mx - 18) / 32, r = (my - 54) / 32;
        if (r >= 0 && r < MS_N && c >= 0 && c < MS_N) {
            if (btn == WM_MOUSE_LEFT && st->state[r][c] == 0u) {
                ms_reveal(st, r, c);
                ms_check_win(st);
                audio_play_sfx(AUDIO_SND_CLICK);
            } else if (btn == WM_MOUSE_RIGHT && st->state[r][c] != 1u) {
                st->state[r][c] = (st->state[r][c] == 2u) ? 0u : 2u;
                audio_play_sfx(AUDIO_SND_CLICK);
            }
        }
    }
}

static void ms_close(wm_window_t *win) { if (win->user_data) kfree(win->user_data); }

void app_minesweeper_launch(void)
{
    mine_state_t *st = (mine_state_t *)kmalloc(sizeof(mine_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    ms_reset(st);
    st->win = wm_create_window("Сапёр", 310, 96, 330, 396, RGB(224, 92, 84));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = ms_paint;
    st->win->on_mouse_down = ms_mouse_down;
    st->win->on_close      = ms_close;
}
