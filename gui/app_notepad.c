/*
 * HorizonOS v1.0 "Aurora"
 * gui/app_notepad.c — Текстовый редактор Horizon Pad (интеграция с VFS)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "kheap.h"
#include "string.h"
#include "vfs.h"
#include "timer.h"

#define PAD_BUF_MAX 4096u

typedef enum {
    PAD_DLG_NONE = 0,
    PAD_DLG_OPEN,
    PAD_DLG_SAVE_AS
} pad_dlg_mode_t;

typedef struct {
    char           text[PAD_BUF_MAX];
    uint32_t       len;
    uint32_t       cursor;
    int32_t        scroll_line;

    char           filepath[VFS_PATH_MAX];
    bool           has_path;
    bool           modified;
    char           status[64];

    pad_dlg_mode_t dlg_mode;
    char           dlg_path[VFS_PATH_MAX];
    uint32_t       dlg_len;
} notepad_state_t;

static void notepad_load_file(notepad_state_t *st, const char *path)
{
    vfs_file_t *f = vfs_open(path, VFS_O_READ);
    if (f == NULL) {
        ksnprintf(st->status, sizeof(st->status), "Error: cannot open %s", path);
        return;
    }

    {
        uint32_t to_read = f->node->size;
        ssize_t n;
        if (to_read >= PAD_BUF_MAX) to_read = PAD_BUF_MAX - 1u;
        n = vfs_read(f, 0u, to_read, st->text);
        if (n < 0) n = 0;
        st->len = (uint32_t)n;
        st->text[st->len] = '\0';
        st->cursor = 0u;
        st->scroll_line = 0;
        strncpy(st->filepath, path, VFS_PATH_MAX - 1u);
        st->filepath[VFS_PATH_MAX - 1u] = '\0';
        st->has_path = true;
        st->modified = false;
        ksnprintf(st->status, sizeof(st->status), "Opened (%u B)", st->len);
    }
    vfs_close(f);
}

static void notepad_save_file(notepad_state_t *st, const char *path)
{
    st->text[st->len] = '\0';
    if (vfs_write_text_file(path, st->text)) {
        strncpy(st->filepath, path, VFS_PATH_MAX - 1u);
        st->filepath[VFS_PATH_MAX - 1u] = '\0';
        st->has_path = true;
        st->modified = false;
        ksnprintf(st->status, sizeof(st->status), "Saved (%u B)", st->len);
    } else {
        strcpy(st->status, "Save failed!");
    }
}

static void notepad_get_cursor_rc(const notepad_state_t *st, int32_t *out_r, int32_t *out_c)
{
    int32_t r = 0, c = 0;
    uint32_t i;
    for (i = 0u; i < st->cursor && i < st->len; i++) {
        if (st->text[i] == '\n') {
            r++;
            c = 0;
        } else {
            c++;
        }
    }
    *out_r = r;
    *out_c = c;
}

static uint32_t notepad_find_offset_for_rc(const notepad_state_t *st, int32_t target_r, int32_t target_c)
{
    int32_t r = 0, c = 0;
    uint32_t i;
    for (i = 0u; i < st->len; i++) {
        if (r == target_r && (c == target_c || st->text[i] == '\n')) {
            return i;
        }
        if (st->text[i] == '\n') {
            r++;
            c = 0;
        } else {
            c++;
        }
    }
    return st->len;
}

static void notepad_ensure_cursor_visible(notepad_state_t *st, int32_t visible_rows)
{
    int32_t cr, cc;
    notepad_get_cursor_rc(st, &cr, &cc);
    (void)cc;
    if (cr < st->scroll_line) {
        st->scroll_line = cr;
    } else if (cr >= st->scroll_line + visible_rows) {
        st->scroll_line = cr - visible_rows + 1;
    }
    if (st->scroll_line < 0) st->scroll_line = 0;
}

static void notepad_on_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    notepad_state_t *st = (notepad_state_t *)win->user_data;
    int32_t toolbar_h = 34;
    int32_t dlg_h = (st->dlg_mode != PAD_DLG_NONE) ? 28 : 0;
    int32_t edit_y = cy + toolbar_h + dlg_h;
    int32_t edit_h = ch - toolbar_h - dlg_h - 22;
    int32_t gutter_w = 40;
    int32_t visible_rows = (edit_h - 8) / FONT_HEIGHT;
    int32_t cur_r, cur_c;

    gfx_fill_rect(cx, cy, cw, ch, RGB(20, 24, 34));

    /* Панель инструментов */
    gfx_fill_rect(cx, cy, cw, toolbar_h, RGB(32, 40, 58));
    gfx_fill_rect(cx, cy + toolbar_h - 1, cw, 1, RGB(58, 72, 100));

    gfx_fill_rounded_rect(cx + 6, cy + 5, 50, 24, 4, RGB(52, 74, 114));
    gfx_draw_string(cx + 18, cy + 9, "New", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(cx + 62, cy + 5, 56, 24, 4, RGB(58, 108, 198));
    gfx_draw_string(cx + 73, cy + 9, "Open", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(cx + 124, cy + 5, 56, 24, 4, RGB(44, 138, 96));
    gfx_draw_string(cx + 135, cy + 9, "Save", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(cx + 186, cy + 5, 72, 24, 4, RGB(64, 92, 138));
    gfx_draw_string(cx + 194, cy + 9, "SaveAs", COLOR_WHITE, 0u);

    /* Имя открытого файла */
    gfx_set_clip(cx + 266, cy + 7, cw - 274, 20);
    gfx_draw_string(cx + 266, cy + 9,
                    st->has_path ? st->filepath : "(untitled)",
                    st->modified ? COLOR_YELLOW : COLOR_CYAN, 0u);
    gfx_set_clip(cx, cy, cw, ch);

    /* Строка диалога ввода пути */
    if (st->dlg_mode != PAD_DLG_NONE) {
        const char *lbl = (st->dlg_mode == PAD_DLG_OPEN) ? "Open path:" : "Save path:";
        gfx_fill_rect(cx, cy + toolbar_h, cw, dlg_h, RGB(38, 48, 72));
        gfx_draw_string(cx + 8, cy + toolbar_h + 6, lbl, COLOR_YELLOW, 0u);
        gfx_fill_rect(cx + 96, cy + toolbar_h + 3, cw - 230, 22, RGB(15, 20, 30));
        gfx_draw_string(cx + 100, cy + toolbar_h + 6, st->dlg_path, COLOR_WHITE, 0u);
        gfx_draw_string(cx + cw - 128, cy + toolbar_h + 6, "[Enter] [Esc]", COLOR_GRAY, 0u);
    }

    /* Поле номеров строк + текст */
    gfx_fill_rect(cx, edit_y, gutter_w, edit_h, RGB(26, 31, 45));
    gfx_fill_rect(cx + gutter_w, edit_y, 1, edit_h, RGB(48, 60, 86));
    gfx_fill_rect(cx + gutter_w + 1, edit_y, cw - gutter_w - 1, edit_h, RGB(17, 21, 31));

    notepad_get_cursor_rc(st, &cur_r, &cur_c);

    gfx_set_clip(cx, edit_y, cw, edit_h);
    {
        int32_t line_no = 0;
        uint32_t i = 0u;
        int32_t draw_y = edit_y + 4;

        while (i <= st->len) {
            uint32_t line_start = i;
            char line_buf[128];
            size_t bpos = 0u;

            while (i < st->len && st->text[i] != '\n') {
                if (st->text[i] != '\r' && bpos + 1u < sizeof(line_buf)) {
                    line_buf[bpos++] = st->text[i];
                }
                i++;
            }
            line_buf[bpos] = '\0';

            if (line_no >= st->scroll_line && line_no < st->scroll_line + visible_rows + 1) {
                char lnum[8];
                ksnprintf(lnum, sizeof(lnum), "%3d", line_no + 1);
                gfx_draw_string(cx + 6, draw_y, lnum,
                                (line_no == cur_r) ? COLOR_CYAN : COLOR_GRAY, 0u);
                if (line_no == cur_r) {
                    gfx_fill_rect(cx + gutter_w + 1, draw_y, cw - gutter_w - 1,
                                  FONT_HEIGHT, RGB(25, 32, 48));
                }
                gfx_draw_string(cx + gutter_w + 8, draw_y, line_buf, COLOR_WHITE, 0u);

                if (line_no == cur_r && wm_is_focused(win) &&
                    st->dlg_mode == PAD_DLG_NONE &&
                    ((timer_get_uptime_ms() / 450u) % 2u) == 0u) {
                    int32_t cur_x = cx + gutter_w + 8 + cur_c * FONT_WIDTH;
                    gfx_fill_rect(cur_x, draw_y + 1, 2, FONT_HEIGHT - 2, COLOR_CYAN);
                }
                draw_y += FONT_HEIGHT;
            }

            (void)line_start;
            if (i >= st->len) break;
            i++; /* Пропускаем '\n' */
            line_no++;
        }
    }
    gfx_set_clip(cx, cy, cw, ch);

    /* Строка статуса */
    gfx_fill_rect(cx, cy + ch - 22, cw, 22, RGB(28, 34, 50));
    {
        char info[96];
        ksnprintf(info, sizeof(info), "Ln %d, Col %d | %s%s",
                  cur_r + 1, cur_c + 1, st->status, st->modified ? " *" : "");
        gfx_draw_string(cx + 8, cy + ch - 19, info, COLOR_GRAY, 0u);
    }
}

static void notepad_on_mouse_down(wm_window_t *win, int32_t lx, int32_t ly, uint8_t btn)
{
    notepad_state_t *st = (notepad_state_t *)win->user_data;
    int32_t cx, cy, cw, ch;
    int32_t toolbar_h = 34;
    int32_t dlg_h = (st->dlg_mode != PAD_DLG_NONE) ? 28 : 0;

    if (btn != WM_MOUSE_LEFT) return;
    wm_get_client_rect(win, &cx, &cy, &cw, &ch);

    if (ly < toolbar_h) {
        if (lx >= 6 && lx < 56) {
            st->text[0] = '\0';
            st->len = 0u;
            st->cursor = 0u;
            st->scroll_line = 0;
            st->has_path = false;
            st->modified = false;
            strcpy(st->status, "New document");
        } else if (lx >= 62 && lx < 118) {
            st->dlg_mode = PAD_DLG_OPEN;
            strncpy(st->dlg_path, st->has_path ? st->filepath : "/home/", VFS_PATH_MAX - 1u);
            st->dlg_len = (uint32_t)strlen(st->dlg_path);
        } else if (lx >= 124 && lx < 180) {
            if (st->has_path) {
                notepad_save_file(st, st->filepath);
            } else {
                st->dlg_mode = PAD_DLG_SAVE_AS;
                strcpy(st->dlg_path, "/home/note.txt");
                st->dlg_len = (uint32_t)strlen(st->dlg_path);
            }
        } else if (lx >= 186 && lx < 258) {
            st->dlg_mode = PAD_DLG_SAVE_AS;
            strncpy(st->dlg_path, st->has_path ? st->filepath : "/home/note.txt", VFS_PATH_MAX - 1u);
            st->dlg_len = (uint32_t)strlen(st->dlg_path);
        }
        return;
    }

    /* Клик в тексте — позиционирование курсора */
    if (ly >= toolbar_h + dlg_h && ly < ch - 22 && lx > 40) {
        int32_t row = st->scroll_line + (ly - (toolbar_h + dlg_h + 4)) / FONT_HEIGHT;
        int32_t col = (lx - 48) / FONT_WIDTH;
        if (row < 0) row = 0;
        if (col < 0) col = 0;
        st->cursor = notepad_find_offset_for_rc(st, row, col);
    }
}

static void notepad_on_key(wm_window_t *win, const key_event_t *ev)
{
    notepad_state_t *st = (notepad_state_t *)win->user_data;
    int32_t cx, cy, cw, ch;
    int32_t visible_rows;

    wm_get_client_rect(win, &cx, &cy, &cw, &ch);
    visible_rows = (ch - 34 - 22 - 8) / FONT_HEIGHT;
    if (visible_rows < 2) visible_rows = 2;

    if (st->dlg_mode != PAD_DLG_NONE) {
        if (ev->code == KEY_ESCAPE) {
            st->dlg_mode = PAD_DLG_NONE;
        } else if (ev->code == KEY_ENTER) {
            if (st->dlg_len > 0u) {
                if (st->dlg_mode == PAD_DLG_OPEN) {
                    notepad_load_file(st, st->dlg_path);
                } else {
                    notepad_save_file(st, st->dlg_path);
                }
            }
            st->dlg_mode = PAD_DLG_NONE;
        } else if (ev->code == KEY_BACKSPACE) {
            if (st->dlg_len > 0u) st->dlg_path[--st->dlg_len] = '\0';
        } else if (ev->code == KEY_CHAR && ev->ch >= 0x20u && st->dlg_len + 1u < VFS_PATH_MAX) {
            st->dlg_path[st->dlg_len++] = (char)ev->ch;
            st->dlg_path[st->dlg_len] = '\0';
        }
        return;
    }

    if (ev->ctrl && (ev->ch == 's' || ev->ch == 'S')) {
        if (st->has_path) {
            notepad_save_file(st, st->filepath);
        } else {
            st->dlg_mode = PAD_DLG_SAVE_AS;
            strcpy(st->dlg_path, "/home/note.txt");
            st->dlg_len = (uint32_t)strlen(st->dlg_path);
        }
        return;
    }
    if (ev->ctrl && (ev->ch == 'o' || ev->ch == 'O')) {
        st->dlg_mode = PAD_DLG_OPEN;
        strcpy(st->dlg_path, "/home/");
        st->dlg_len = (uint32_t)strlen(st->dlg_path);
        return;
    }

    switch (ev->code) {
        case KEY_LEFT:
            if (st->cursor > 0u) st->cursor--;
            break;
        case KEY_RIGHT:
            if (st->cursor < st->len) st->cursor++;
            break;
        case KEY_UP: {
            int32_t r, c;
            notepad_get_cursor_rc(st, &r, &c);
            if (r > 0) st->cursor = notepad_find_offset_for_rc(st, r - 1, c);
            break;
        }
        case KEY_DOWN: {
            int32_t r, c;
            notepad_get_cursor_rc(st, &r, &c);
            st->cursor = notepad_find_offset_for_rc(st, r + 1, c);
            break;
        }
        case KEY_HOME:
            while (st->cursor > 0u && st->text[st->cursor - 1u] != '\n') st->cursor--;
            break;
        case KEY_END:
            while (st->cursor < st->len && st->text[st->cursor] != '\n') st->cursor++;
            break;
        case KEY_BACKSPACE:
            if (st->cursor > 0u) {
                memmove(&st->text[st->cursor - 1u], &st->text[st->cursor],
                        st->len - st->cursor + 1u);
                st->cursor--;
                st->len--;
                st->modified = true;
            }
            break;
        case KEY_DELETE:
            if (st->cursor < st->len) {
                memmove(&st->text[st->cursor], &st->text[st->cursor + 1u],
                        st->len - st->cursor);
                st->len--;
                st->modified = true;
            }
            break;
        case KEY_ENTER:
            if (st->len + 1u < PAD_BUF_MAX) {
                memmove(&st->text[st->cursor + 1u], &st->text[st->cursor],
                        st->len - st->cursor + 1u);
                st->text[st->cursor++] = '\n';
                st->len++;
                st->modified = true;
            }
            break;
        case KEY_TAB:
            if (st->len + 4u < PAD_BUF_MAX) {
                memmove(&st->text[st->cursor + 4u], &st->text[st->cursor],
                        st->len - st->cursor + 1u);
                memcpy(&st->text[st->cursor], "    ", 4u);
                st->cursor += 4u;
                st->len += 4u;
                st->modified = true;
            }
            break;
        case KEY_CHAR:
            if (ev->ch >= 0x20u && st->len + 1u < PAD_BUF_MAX) {
                memmove(&st->text[st->cursor + 1u], &st->text[st->cursor],
                        st->len - st->cursor + 1u);
                st->text[st->cursor++] = (char)ev->ch;
                st->len++;
                st->modified = true;
            }
            break;
        default:
            break;
    }

    notepad_ensure_cursor_visible(st, visible_rows);
}

static void notepad_on_scroll(wm_window_t *win, int32_t delta)
{
    notepad_state_t *st = (notepad_state_t *)win->user_data;
    st->scroll_line -= delta * 2;
    if (st->scroll_line < 0) st->scroll_line = 0;
}

static void notepad_on_close(wm_window_t *win)
{
    kfree(win->user_data);
}

void app_notepad_launch(const char *initial_path)
{
    wm_window_t *win = wm_create_window("Horizon Pad", 230, 96, 620, 420,
                                        RGB(86, 156, 250));
    notepad_state_t *st;

    if (win == NULL) return;
    st = (notepad_state_t *)kcalloc(1u, sizeof(notepad_state_t));
    if (st == NULL) {
        wm_close_window(win);
        return;
    }

    if (initial_path != NULL && initial_path[0] != '\0') {
        notepad_load_file(st, initial_path);
    } else {
        strcpy(st->status, "Ready");
    }

    win->user_data     = st;
    win->on_paint      = notepad_on_paint;
    win->on_mouse_down = notepad_on_mouse_down;
    win->on_key        = notepad_on_key;
    win->on_scroll     = notepad_on_scroll;
    win->on_close      = notepad_on_close;
    wm_focus_window(win);
}
