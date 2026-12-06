/*
 * HorizonOS v1.0 "Aurora"
 * gui/app_explorer.c — Файловый менеджер Horizon Explorer
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "kheap.h"
#include "string.h"
#include "vfs.h"
#include "timer.h"

#define EXP_MAX_ENTRIES 64u
#define EXP_PREVIEW_MAX 1024u

typedef enum {
    EXP_INPUT_NONE = 0,
    EXP_INPUT_NEW_FILE,
    EXP_INPUT_NEW_DIR
} exp_input_mode_t;

typedef struct {
    char             cwd[VFS_PATH_MAX];
    vfs_node_t      *entries[EXP_MAX_ENTRIES];
    uint32_t         entry_count;
    int32_t          selected;
    int32_t          scroll;

    char             preview_text[EXP_PREVIEW_MAX];
    char             status_msg[80];

    exp_input_mode_t input_mode;
    char             input_name[VFS_NAME_MAX];
    uint32_t         input_len;

    uint32_t         last_click_ms;
    int32_t          last_click_idx;
} explorer_state_t;

static void explorer_refresh(explorer_state_t *st)
{
    vfs_node_t *dir = vfs_find(st->cwd);
    vfs_node_t *child;
    uint32_t i = 0u;

    st->entry_count = 0u;
    if (dir == NULL || dir->type != VFS_DIR) {
        strcpy(st->cwd, "/");
        dir = vfs_get_root();
    }
    if (dir == NULL) return;

    while ((child = vfs_readdir(dir, i++)) != NULL && st->entry_count < EXP_MAX_ENTRIES) {
        st->entries[st->entry_count++] = child;
    }

    if (st->selected >= (int32_t)st->entry_count) {
        st->selected = (st->entry_count > 0u) ? ((int32_t)st->entry_count - 1) : -1;
    }

    st->preview_text[0] = '\0';
    if (st->selected >= 0 && st->selected < (int32_t)st->entry_count) {
        vfs_node_t *sel = st->entries[st->selected];
        if (sel->type == VFS_FILE && sel->data != NULL && sel->size > 0u) {
            size_t copy_len = (sel->size < EXP_PREVIEW_MAX - 1u) ? sel->size : (EXP_PREVIEW_MAX - 1u);
            memcpy(st->preview_text, sel->data, copy_len);
            st->preview_text[copy_len] = '\0';
        } else if (sel->type == VFS_DIR) {
            ksnprintf(st->preview_text, sizeof(st->preview_text),
                      "[Directory: %s]\nDouble-click to open.", sel->name);
        } else {
            strcpy(st->preview_text, "(empty file)");
        }
    }
}

static void explorer_open_selected(explorer_state_t *st)
{
    vfs_node_t *sel;
    char full_path[VFS_PATH_MAX];

    if (st->selected < 0 || st->selected >= (int32_t)st->entry_count) return;
    sel = st->entries[st->selected];

    if (!vfs_resolve_path(st->cwd, sel->name, full_path, sizeof(full_path))) return;

    if (sel->type == VFS_DIR) {
        strcpy(st->cwd, full_path);
        st->selected = 0;
        st->scroll = 0;
        explorer_refresh(st);
    } else {
        app_notepad_launch(full_path);
    }
}

static void explorer_go_up(explorer_state_t *st)
{
    char up_path[VFS_PATH_MAX];
    if (vfs_resolve_path(st->cwd, "..", up_path, sizeof(up_path))) {
        strcpy(st->cwd, up_path);
        st->selected = 0;
        st->scroll = 0;
        explorer_refresh(st);
    }
}

static void explorer_on_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    explorer_state_t *st = (explorer_state_t *)win->user_data;
    int32_t toolbar_h = 36;
    int32_t left_w = (cw * 54) / 100;
    int32_t right_x = cx + left_w;
    int32_t right_w = cw - left_w;
    int32_t body_y = cy + toolbar_h;
    int32_t body_h = ch - toolbar_h - 24;
    int32_t row_h = 24;
    int32_t i;

    gfx_fill_rect(cx, cy, cw, ch, RGB(20, 25, 38));

    /* Панель инструментов */
    gfx_fill_rect(cx, cy, cw, toolbar_h, RGB(30, 38, 56));
    gfx_fill_rect(cx, cy + toolbar_h - 1, cw, 1, RGB(58, 72, 102));

    /* Кнопка Up */
    gfx_fill_rounded_rect(cx + 6, cy + 6, 42, 24, 4, RGB(52, 74, 114));
    gfx_draw_string(cx + 18, cy + 10, "Up", COLOR_WHITE, 0u);

    /* Поле текущего пути */
    gfx_fill_rounded_rect(cx + 54, cy + 6, cw - 304, 24, 4, RGB(15, 20, 32));
    gfx_draw_rounded_rect(cx + 54, cy + 6, cw - 304, 24, 4, RGB(64, 82, 116));
    gfx_set_clip(cx + 60, cy + 8, cw - 316, 20);
    gfx_draw_string(cx + 60, cy + 10, st->cwd, COLOR_CYAN, 0u);
    gfx_set_clip(cx, cy, cw, ch);

    /* Кнопки действий справа */
    gfx_fill_rounded_rect(cx + cw - 244, cy + 6, 58, 24, 4, RGB(44, 128, 98));
    gfx_draw_string(cx + cw - 237, cy + 10, "+File", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(cx + cw - 180, cy + 6, 54, 24, 4, RGB(196, 138, 42));
    gfx_draw_string(cx + cw - 173, cy + 10, "+Dir", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(cx + cw - 120, cy + 6, 56, 24, 4, RGB(58, 108, 198));
    gfx_draw_string(cx + cw - 112, cy + 10, "Open", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(cx + cw - 58, cy + 6, 52, 24, 4, RGB(176, 58, 68));
    gfx_draw_string(cx + cw - 48, cy + 10, "Del", COLOR_WHITE, 0u);

    /* Левая панель: список файлов */
    gfx_fill_rect(cx, body_y, left_w, body_h, RGB(18, 22, 34));
    gfx_fill_rect(right_x - 1, body_y, 1, body_h, RGB(52, 66, 94));

    gfx_set_clip(cx, body_y, left_w - 1, body_h);
    for (i = st->scroll; i < (int32_t)st->entry_count; i++) {
        int32_t ry = body_y + 4 + (i - st->scroll) * row_h;
        vfs_node_t *ent = st->entries[i];
        char sz_buf[16];
        if (ry > body_y + body_h) break;

        if (i == st->selected) {
            gfx_fill_rect(cx + 2, ry, left_w - 5, row_h - 2, RGB(44, 80, 145));
        }

        if (ent->type == VFS_DIR) {
            gfx_fill_rounded_rect(cx + 8, ry + 4, 14, 12, 2, RGB(240, 182, 64));
            gfx_draw_string(cx + 28, ry + 3, ent->name, RGB(255, 224, 130), 0u);
            gfx_draw_string(cx + left_w - 50, ry + 3, "<DIR>", COLOR_GRAY, 0u);
        } else {
            gfx_fill_rect(cx + 9, ry + 3, 12, 14, RGB(195, 220, 255));
            gfx_draw_string(cx + 28, ry + 3, ent->name, COLOR_WHITE, 0u);
            ksnprintf(sz_buf, sizeof(sz_buf), "%u B", ent->size);
            gfx_draw_string(cx + left_w - 58, ry + 3, sz_buf, COLOR_GRAY, 0u);
        }
    }
    gfx_set_clip(cx, cy, cw, ch);

    /* Правая панель: просмотр файла и метаданные */
    gfx_fill_rect(right_x, body_y, right_w, body_h, RGB(22, 28, 42));
    gfx_draw_string(right_x + 10, body_y + 8, "Preview:", COLOR_CYAN, 0u);
    gfx_fill_rect(right_x + 8, body_y + 26, right_w - 16, 1, RGB(50, 64, 92));

    gfx_set_clip(right_x + 8, body_y + 32, right_w - 16, body_h - 40);
    {
        int32_t py = body_y + 34;
        const char *p = st->preview_text;
        char line_buf[48];
        while (*p != '\0' && py < body_y + body_h - 14) {
            size_t len = 0u;
            int32_t max_chars = (right_w - 20) / FONT_WIDTH;
            if (max_chars < 8) max_chars = 8;
            if (max_chars > 46) max_chars = 46;
            while (*p != '\0' && *p != '\n' && (int32_t)len < max_chars) {
                if (*p != '\r') line_buf[len++] = *p;
                p++;
            }
            if (*p == '\n') p++;
            line_buf[len] = '\0';
            gfx_draw_string(right_x + 10, py, line_buf, COLOR_LIGHT_GRAY, 0u);
            py += FONT_HEIGHT;
        }
    }
    gfx_set_clip(cx, cy, cw, ch);

    /* Нижняя строка состояния или диалог создания файла/папки */
    gfx_fill_rect(cx, cy + ch - 24, cw, 24, RGB(28, 34, 50));
    if (st->input_mode != EXP_INPUT_NONE) {
        const char *lbl = (st->input_mode == EXP_INPUT_NEW_FILE) ? "New file: " : "New dir: ";
        gfx_draw_string(cx + 8, cy + ch - 20, lbl, COLOR_YELLOW, 0u);
        gfx_draw_string(cx + 92, cy + ch - 20, st->input_name, COLOR_WHITE, 0u);
        gfx_draw_string(cx + cw - 150, cy + ch - 20, "[Enter] OK  [Esc]", COLOR_GRAY, 0u);
    } else if (st->selected >= 0 && st->selected < (int32_t)st->entry_count) {
        vfs_node_t *sel = st->entries[st->selected];
        char date_s[16], info[96];
        rtc_format_date(&sel->created, date_s, sizeof(date_s));
        ksnprintf(info, sizeof(info), "%s | %u bytes | %s | %s",
                  sel->name, sel->size, date_s, st->status_msg);
        gfx_draw_string(cx + 8, cy + ch - 20, info, COLOR_GRAY, 0u);
    } else {
        gfx_draw_string(cx + 8, cy + ch - 20, st->status_msg, COLOR_GRAY, 0u);
    }
}

static void explorer_on_mouse_down(wm_window_t *win, int32_t lx, int32_t ly, uint8_t btn)
{
    explorer_state_t *st = (explorer_state_t *)win->user_data;
    int32_t cx, cy, cw, ch;
    int32_t left_w;

    if (btn != WM_MOUSE_LEFT) return;
    wm_get_client_rect(win, &cx, &cy, &cw, &ch);
    left_w = (cw * 54) / 100;

    /* Нажатия по панели инструментов */
    if (ly >= 0 && ly < 36) {
        if (lx >= 6 && lx < 48) {
            explorer_go_up(st);
        } else if (lx >= cw - 244 && lx < cw - 186) {
            st->input_mode = EXP_INPUT_NEW_FILE;
            st->input_name[0] = '\0';
            st->input_len = 0u;
        } else if (lx >= cw - 180 && lx < cw - 126) {
            st->input_mode = EXP_INPUT_NEW_DIR;
            st->input_name[0] = '\0';
            st->input_len = 0u;
        } else if (lx >= cw - 120 && lx < cw - 64) {
            explorer_open_selected(st);
        } else if (lx >= cw - 58 && lx < cw - 6) {
            if (st->selected >= 0 && st->selected < (int32_t)st->entry_count) {
                char path[VFS_PATH_MAX];
                if (vfs_resolve_path(st->cwd, st->entries[st->selected]->name, path, sizeof(path))) {
                    if (vfs_delete(path)) {
                        strcpy(st->status_msg, "Deleted");
                    } else {
                        strcpy(st->status_msg, "Cannot delete (non-empty?)");
                    }
                    explorer_refresh(st);
                }
            }
        }
        return;
    }

    /* Клик по элементу списка слева */
    if (lx < left_w && ly >= 36 && ly < ch - 24) {
        int32_t idx = st->scroll + (ly - 40) / 24;
        if (idx >= 0 && idx < (int32_t)st->entry_count) {
            uint32_t now_ms = timer_get_uptime_ms();
            st->selected = idx;
            explorer_refresh(st);
            if (st->last_click_idx == idx && (now_ms - st->last_click_ms) < 480u) {
                st->last_click_idx = -1;
                explorer_open_selected(st);
            } else {
                st->last_click_idx = idx;
                st->last_click_ms = now_ms;
            }
        }
    }
}

static void explorer_on_key(wm_window_t *win, const key_event_t *ev)
{
    explorer_state_t *st = (explorer_state_t *)win->user_data;

    if (st->input_mode != EXP_INPUT_NONE) {
        if (ev->code == KEY_ESCAPE) {
            st->input_mode = EXP_INPUT_NONE;
        } else if (ev->code == KEY_ENTER) {
            if (st->input_len > 0u) {
                char full[VFS_PATH_MAX];
                if (vfs_resolve_path(st->cwd, st->input_name, full, sizeof(full))) {
                    if (st->input_mode == EXP_INPUT_NEW_FILE) {
                        vfs_create(full);
                        strcpy(st->status_msg, "File created");
                    } else {
                        vfs_mkdir(full);
                        strcpy(st->status_msg, "Folder created");
                    }
                    explorer_refresh(st);
                }
            }
            st->input_mode = EXP_INPUT_NONE;
        } else if (ev->code == KEY_BACKSPACE) {
            if (st->input_len > 0u) st->input_name[--st->input_len] = '\0';
        } else if (ev->code == KEY_CHAR && ev->ch >= 0x20u &&
                   ev->ch != '/' && st->input_len + 1u < VFS_NAME_MAX) {
            st->input_name[st->input_len++] = (char)ev->ch;
            st->input_name[st->input_len] = '\0';
        }
        return;
    }

    switch (ev->code) {
        case KEY_UP:
            if (st->selected > 0) {
                st->selected--;
                explorer_refresh(st);
            }
            break;
        case KEY_DOWN:
            if (st->selected + 1 < (int32_t)st->entry_count) {
                st->selected++;
                explorer_refresh(st);
            }
            break;
        case KEY_ENTER:
            explorer_open_selected(st);
            break;
        case KEY_BACKSPACE:
            explorer_go_up(st);
            break;
        default:
            break;
    }
}

static void explorer_on_scroll(wm_window_t *win, int32_t delta)
{
    explorer_state_t *st = (explorer_state_t *)win->user_data;
    st->scroll -= delta;
    if (st->scroll < 0) st->scroll = 0;
    if (st->scroll > (int32_t)st->entry_count - 1) {
        st->scroll = (st->entry_count > 1u) ? ((int32_t)st->entry_count - 1) : 0;
    }
}

static void explorer_on_close(wm_window_t *win)
{
    kfree(win->user_data);
}

void app_explorer_launch(void)
{
    wm_window_t *win = wm_create_window("Horizon Explorer", 180, 72, 660, 440,
                                        RGB(240, 172, 54));
    explorer_state_t *st;

    if (win == NULL) return;
    st = (explorer_state_t *)kcalloc(1u, sizeof(explorer_state_t));
    if (st == NULL) {
        wm_close_window(win);
        return;
    }

    strcpy(st->cwd, "/");
    strcpy(st->status_msg, "HorizonRAMFS ready");
    st->last_click_idx = -1;
    explorer_refresh(st);

    win->user_data     = st;
    win->on_paint      = explorer_on_paint;
    win->on_mouse_down = explorer_on_mouse_down;
    win->on_key        = explorer_on_key;
    win->on_scroll     = explorer_on_scroll;
    win->on_close      = explorer_on_close;
    wm_focus_window(win);
}
