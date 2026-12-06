/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_notepad.c — Horizon Pad (текстовый редактор с VFS)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "vfs.h"
#include "audio.h"
#include "kheap.h"
#include "string.h"

#define NP_BUF_MAX 4096

typedef struct {
    wm_window_t *win;
    char         path[VFS_PATH_MAX];
    char         text[NP_BUF_MAX];
    size_t       len;
    char         status[64];
} notepad_state_t;

static void np_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    notepad_state_t *st = (notepad_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    int32_t x = cx + 14, y = cy + 48;
    size_t i = 0u;

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rect(cx, cy, cw, 38, pal->title_bg);
    gfx_fill_rounded_rect_aa(cx + 10, cy + 5, 86, 28, 6, pal->accent);
    gfx_draw_string(cx + 22, cy + 10, "Сохранить", COLOR_WHITE, 0u);
    gfx_fill_rounded_rect_aa(cx + 104, cy + 5, 68, 28, 6, pal->control_bg);
    gfx_draw_string(cx + 114, cy + 10, "Новый", pal->text_primary, 0u);
    gfx_draw_string(cx + 186, cy + 10, st->path, pal->text_secondary, 0u);

    while (i < st->len && y < cy + ch - 28) {
        char ch_str[2] = { st->text[i], '\0' };
        if (st->text[i] == '\n' || x + FONT_WIDTH >= cx + cw - 12) {
            x = cx + 14;
            y += 20;
            if (st->text[i] == '\n') { i++; continue; }
        }
        gfx_draw_string(x, y, ch_str, pal->text_primary, 0u);
        x += FONT_WIDTH;
        i++;
    }
    gfx_fill_rect(x, y, 2, 18, pal->accent);

    gfx_fill_rect(cx, cy + ch - 24, cw, 24, pal->title_bg);
    gfx_draw_string(cx + 10, cy + ch - 20, st->status, pal->text_secondary, 0u);
}

static void np_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    notepad_state_t *st = (notepad_state_t *)win->user_data;
    if (btn != WM_MOUSE_LEFT || my < 5 || my >= 33) return;

    if (mx >= 10 && mx < 96) {
        if (vfs_write_text_file(st->path, st->text)) {
            ksnprintf(st->status, sizeof(st->status), "Saved %u bytes to %s", (uint32_t)st->len, st->path);
            wm_notify("Horizon Pad", "File saved");
        }
    } else if (mx >= 104 && mx < 172) {
        st->text[0] = '\0';
        st->len = 0u;
        strcpy(st->path, "/home/Documents/untitled.txt");
        strcpy(st->status, "New document");
    }
    audio_play_sfx(AUDIO_SND_CLICK);
}

static void np_key(wm_window_t *win, const key_event_t *ev)
{
    notepad_state_t *st = (notepad_state_t *)win->user_data;
    if (!ev->pressed) return;
    if (ev->code == KEY_BACKSPACE) {
        if (st->len > 0u) st->text[--st->len] = '\0';
    } else if (ev->code == KEY_ENTER) {
        if (st->len + 1u < NP_BUF_MAX) { st->text[st->len++] = '\n'; st->text[st->len] = '\0'; }
    } else if (ev->code == KEY_CHAR && ev->ch >= 0x20u && st->len + 1u < NP_BUF_MAX) {
        st->text[st->len++] = (char)ev->ch;
        st->text[st->len] = '\0';
    }
}

static void np_close(wm_window_t *win) { if (win->user_data) kfree(win->user_data); }

void app_notepad_launch(const char *initial_path)
{
    notepad_state_t *st = (notepad_state_t *)kmalloc(sizeof(notepad_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    strcpy(st->path, initial_path ? initial_path : "/home/Documents/readme.txt");
    {
        int32_t n = vfs_read_text_file(st->path, st->text, sizeof(st->text));
        st->len = (n > 0) ? (size_t)n : 0u;
        ksnprintf(st->status, sizeof(st->status), "Loaded %u bytes", (uint32_t)st->len);
    }
    st->win = wm_create_window("Horizon Pad", 190, 92, 600, 410, RGB(88, 146, 248));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = np_paint;
    st->win->on_mouse_down = np_mouse_down;
    st->win->on_key        = np_key;
    st->win->on_close      = np_close;
}
