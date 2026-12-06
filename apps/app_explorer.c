/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_explorer.c — Проводник HorizonFS с боковым деревом и действиями
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "vfs.h"
#include "audio.h"
#include "timer.h"
#include "kheap.h"
#include "string.h"

typedef struct {
    wm_window_t *win;
    char         cwd[VFS_PATH_MAX];
    int32_t      sel_idx;
    uint32_t     last_click_ms;
    int32_t      last_click_idx;
    uint32_t     new_counter;
    char         status[64];
} explorer_state_t;

static const char *sidebar_paths[6] = {
    "/", "/home", "/home/Desktop", "/home/Documents", "/home/Downloads", "/apps"
};
static const char *sidebar_names[6] = {
    "Root /", "Home", "Desktop", "Documents", "Downloads", "Apps"
};

static void explorer_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    explorer_state_t *st = (explorer_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    vfs_node_t *dir = vfs_find(st->cwd);
    uint32_t i = 0u;
    int32_t side_w = 152, y;

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rect(cx, cy, cw, 40, pal->title_bg);
    gfx_fill_rounded_rect_aa(cx + 8,   cy + 6, 48, 28, 6, pal->control_bg);
    gfx_draw_string(cx + 20, cy + 11, "Up", pal->text_primary, 0u);
    gfx_fill_rounded_rect_aa(cx + 64,  cy + 6, 76, 28, 6, pal->control_bg);
    gfx_draw_string(cx + 72, cy + 11, "+File", pal->text_primary, 0u);
    gfx_fill_rounded_rect_aa(cx + 148, cy + 6, 68, 28, 6, pal->control_bg);
    gfx_draw_string(cx + 156, cy + 11, "+Dir", pal->text_primary, 0u);
    gfx_fill_rounded_rect_aa(cx + 224, cy + 6, 62, 28, 6, RGB(196, 68, 78));
    gfx_draw_string(cx + 234, cy + 11, "Del", COLOR_WHITE, 0u);
    gfx_fill_rounded_rect_aa(cx + 294, cy + 6, cw - 304, 28, 6, pal->win_bg);
    gfx_draw_string(cx + 302, cy + 11, st->cwd, pal->accent, 0u);

    gfx_fill_rect(cx, cy + 40, side_w, ch - 64, pal->win_bg);
    for (i = 0u; i < 6u; i++) {
        int32_t sy = cy + 50 + (int32_t)i * 34;
        bool act = (strcmp(st->cwd, sidebar_paths[i]) == 0);
        if (act) gfx_fill_rounded_rect_aa(cx + 8, sy, side_w - 16, 28, 6, pal->accent);
        gfx_draw_string(cx + 18, sy + 5, sidebar_names[i],
                        act ? COLOR_WHITE : pal->text_primary, 0u);
    }

    y = cy + 50;
    if (dir != NULL) {
        vfs_node_t *child;
        uint32_t idx = 0u;
        while ((child = vfs_readdir(dir, idx)) != NULL && y + 26 < cy + ch - 24) {
            int32_t rx = cx + side_w + 10;
            int32_t rw = cw - side_w - 20;
            char sz_buf[32];
            if ((int32_t)idx == st->sel_idx) {
                gfx_fill_rounded_rect_aa(rx, y, rw, 26, 6, pal->accent);
            }
            gfx_draw_string(rx + 10, y + 4, (child->type == VFS_DIR) ? "[DIR]" : "[FILE]",
                            ((int32_t)idx == st->sel_idx) ? COLOR_WHITE : RGB(246, 186, 66), 0u);
            gfx_draw_string(rx + 84, y + 4, child->name,
                            ((int32_t)idx == st->sel_idx) ? COLOR_WHITE : pal->text_primary, 0u);
            if (child->type == VFS_FILE) {
                ksnprintf(sz_buf, sizeof(sz_buf), "%u B", child->size);
                gfx_draw_string(rx + rw - 88, y + 4, sz_buf,
                                ((int32_t)idx == st->sel_idx) ? COLOR_WHITE : pal->text_secondary, 0u);
            }
            y += 28;
            idx++;
        }
    }

    gfx_fill_rect(cx, cy + ch - 24, cw, 24, pal->title_bg);
    gfx_draw_string(cx + 10, cy + ch - 20, st->status, pal->text_secondary, 0u);
}

static void explorer_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    explorer_state_t *st = (explorer_state_t *)win->user_data;
    vfs_node_t *dir = vfs_find(st->cwd);
    if (btn != WM_MOUSE_LEFT) return;

    if (my >= 6 && my < 34) {
        if (mx >= 8 && mx < 56) {
            char *sl = strrchr(st->cwd, '/');
            if (sl != NULL && sl != st->cwd) *sl = '\0';
            else strcpy(st->cwd, "/");
            st->sel_idx = -1;
        } else if (mx >= 64 && mx < 140) {
            char path[VFS_PATH_MAX];
            ksnprintf(path, sizeof(path), "%s%snote_%u.txt",
                      st->cwd, strcmp(st->cwd, "/") == 0 ? "" : "/", st->new_counter++);
            vfs_write_text_file(path, "Created in Horizon Explorer\n");
            strcpy(st->status, "File created");
        } else if (mx >= 148 && mx < 216) {
            char path[VFS_PATH_MAX];
            ksnprintf(path, sizeof(path), "%s%sfolder_%u",
                      st->cwd, strcmp(st->cwd, "/") == 0 ? "" : "/", st->new_counter++);
            vfs_mkdir(path);
            strcpy(st->status, "Folder created");
        } else if (mx >= 224 && mx < 286 && st->sel_idx >= 0 && dir != NULL) {
            vfs_node_t *c = vfs_readdir(dir, (uint32_t)st->sel_idx);
            if (c != NULL) {
                char full[VFS_PATH_MAX];
                vfs_get_path(c, full, sizeof(full));
                vfs_delete(full);
                st->sel_idx = -1;
                strcpy(st->status, "Item deleted");
            }
        }
        audio_play_sfx(AUDIO_SND_CLICK);
        return;
    }

    if (mx < 152 && my >= 50) {
        int32_t si = (my - 50) / 34;
        if (si >= 0 && si < 6) {
            strcpy(st->cwd, sidebar_paths[si]);
            st->sel_idx = -1;
            audio_play_sfx(AUDIO_SND_CLICK);
        }
        return;
    }

    if (mx >= 160 && my >= 50 && dir != NULL) {
        int32_t idx = (my - 50) / 28;
        vfs_node_t *c = vfs_readdir(dir, (uint32_t)idx);
        if (c != NULL) {
            uint32_t now = timer_get_uptime_ms();
            st->sel_idx = idx;
            if (idx == st->last_click_idx && (uint32_t)(now - st->last_click_ms) < 420u) {
                char full[VFS_PATH_MAX];
                vfs_get_path(c, full, sizeof(full));
                if (c->type == VFS_DIR) {
                    strcpy(st->cwd, full);
                    st->sel_idx = -1;
                } else {
                    app_notepad_launch(full);
                }
                st->last_click_idx = -1;
            } else {
                st->last_click_idx = idx;
                st->last_click_ms = now;
            }
        }
    }
}

static void explorer_close(wm_window_t *win)
{
    if (win->user_data != NULL) kfree(win->user_data);
}

void app_explorer_launch(void)
{
    explorer_state_t *st = (explorer_state_t *)kmalloc(sizeof(explorer_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    strcpy(st->cwd, "/home");
    st->sel_idx = -1;
    st->last_click_idx = -1;
    st->new_counter = 1u;
    strcpy(st->status, "Double-click folder to open, file to edit in Horizon Pad");
    st->win = wm_create_window("Проводник", 140, 72, 680, 430, RGB(246, 178, 52));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = explorer_paint;
    st->win->on_mouse_down = explorer_mouse_down;
    st->win->on_close      = explorer_close;
}
