/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * gui/wm.c — Windows 10X Fluent Compositor, Taskbar, Start Menu, Action Center, 120Hz Cursor
 */

#include "wm.h"
#include "apps.h"
#include "graphics.h"
#include "keyboard.h"
#include "mouse.h"
#include "timer.h"
#include "rtc.h"
#include "audio.h"
#include "net.h"
#include "vfs.h"
#include "string.h"

#define TITLEBAR_H    WM_TITLEBAR_HEIGHT
#define TASKBAR_H     50
#define TASKBAR_PAD_B 10
#define MAX_NOTIFS    6u

typedef struct {
    char     title[48];
    char     body[80];
    uint32_t time_ms;
} notif_item_t;

typedef struct {
    const char *label;
    uint32_t    accent;
    uint8_t     badge;
    void      (*launch)(void);
} dock_app_t;

typedef struct {
    char name[32];
    char exec_path[VFS_PATH_MAX];
    bool used;
} extra_app_t;

static wm_window_t windows[WM_MAX_WINDOWS];
static uint32_t    z_order[WM_MAX_WINDOWS];
static uint32_t    win_count = 0u;
static uint32_t    next_win_id = 1u;
static uint32_t    focused_id = 0u;

static bool        start_open = false;
static char        start_search[32];
static bool        action_open = false;
static bool        ctx_menu_open = false;
static int32_t     ctx_menu_x = 0, ctx_menu_y = 0;
static bool        alt_tab_open = false;
static uint32_t    alt_tab_idx = 0u;

static uint32_t    drag_win_id = 0u;
static int32_t     drag_off_x = 0, drag_off_y = 0;
static uint32_t    resize_win_id = 0u;
static int32_t     resize_start_w = 0, resize_start_h = 0;
static int32_t     resize_start_mx = 0, resize_start_my = 0;

static int32_t     sel_desktop_icon = -1;
static uint32_t    last_click_ms = 0u;
static int32_t     last_click_icon = -1;

static notif_item_t notifs[MAX_NOTIFS];
static uint32_t     notif_count = 0u;
static uint32_t     toast_until_ms = 0u;

static extra_app_t  extra_apps[6];
static bool         need_recomposite = true;
static uint32_t     shot_counter = 1u;

static mouse_state_t prev_ms;
static uint32_t      last_minute = 99u;
static uint32_t      last_anim_ms = 0u;

static void launch_browser(void)   { app_browser_launch(NULL); }
static void launch_store(void)     { app_store_launch(); }
static void launch_explorer(void)  { app_explorer_launch(); }
static void launch_terminal(void)  { app_terminal_launch(); }
static void launch_settings(void)  { app_settings_launch(); }
static void launch_taskmgr(void)   { app_taskmgr_launch(); }
static void launch_notepad(void)   { app_notepad_launch(NULL); }
static void launch_paint(void)     { app_paint_launch(); }
static void launch_calc(void)      { app_calc_launch(); }
static void launch_mine(void)      { app_minesweeper_launch(); }
static void launch_media(void)     { app_media_launch(); }

static const dock_app_t all_apps[11] = {
    { "Браузер",      RGB(48, 152, 255),  1u, launch_browser },
    { "Store",        RGB(44, 198, 168),  2u, launch_store },
    { "Проводник",    RGB(246, 178, 52),  3u, launch_explorer },
    { "Терминал",     RGB(56, 68, 92),    4u, launch_terminal },
    { "Параметры",    RGB(112, 134, 168), 5u, launch_settings },
    { "Диспетчер",    RGB(72, 188, 128),  6u, launch_taskmgr },
    { "Horizon Pad",  RGB(88, 146, 248),  7u, launch_notepad },
    { "Paint",        RGB(234, 96, 152),  8u, launch_paint },
    { "Калькулятор",  RGB(76, 168, 224),  9u, launch_calc },
    { "Сапёр",        RGB(224, 92, 84),  10u, launch_mine },
    { "Медиаплеер",   RGB(172, 102, 246), 11u, launch_media }
};

static int32_t ease_out_cubic_fp(uint32_t t_ms, uint32_t dur_ms)
{
    int32_t inv, cu;
    if (dur_ms == 0u || t_ms >= dur_ms) return 256;
    inv = 256 - (int32_t)((t_ms * 256u) / dur_ms);
    cu = (inv * inv * inv) >> 16;
    return 256 - cu;
}

static wm_window_t *find_win_by_id(uint32_t id)
{
    uint32_t i;
    if (id == 0u) return NULL;
    for (i = 0u; i < WM_MAX_WINDOWS; i++) {
        if (windows[i].id == id) return &windows[i];
    }
    return NULL;
}

static uint8_t badge_for_color(uint32_t accent)
{
    uint32_t i;
    for (i = 0u; i < 11u; i++) {
        if (all_apps[i].accent == accent) return all_apps[i].badge;
    }
    return 7u;
}

void wm_invalidate_all(void)
{
    need_recomposite = true;
    gfx_mark_all_dirty();
}

void wm_invalidate_window(const wm_window_t *win)
{
    if (win != NULL) {
        gfx_mark_dirty(win->x - 10, win->y - 10, win->w + 20, win->h + 20);
        need_recomposite = true;
    }
}

void wm_notify(const char *title, const char *message)
{
    uint32_t i;
    if (notif_count >= MAX_NOTIFS) {
        for (i = 1u; i < MAX_NOTIFS; i++) notifs[i - 1u] = notifs[i];
        notif_count = MAX_NOTIFS - 1u;
    }
    strncpy(notifs[notif_count].title, title ? title : "HorizonOS", 47u);
    notifs[notif_count].title[47] = '\0';
    strncpy(notifs[notif_count].body, message ? message : "", 79u);
    notifs[notif_count].body[79] = '\0';
    notifs[notif_count].time_ms = timer_get_uptime_ms();
    notif_count++;
    toast_until_ms = timer_get_uptime_ms() + 3600u;
    audio_play_sfx(AUDIO_SND_NOTIFY);
    wm_invalidate_all();
}

void wm_register_installed_app(const char *name, const char *exec_path)
{
    uint32_t i;
    if (name == NULL || exec_path == NULL) return;
    for (i = 0u; i < 6u; i++) {
        if (!extra_apps[i].used || strcmp(extra_apps[i].exec_path, exec_path) == 0) {
            extra_apps[i].used = true;
            strncpy(extra_apps[i].name, name, 31u);
            extra_apps[i].name[31] = '\0';
            strncpy(extra_apps[i].exec_path, exec_path, VFS_PATH_MAX - 1u);
            extra_apps[i].exec_path[VFS_PATH_MAX - 1u] = '\0';
            return;
        }
    }
}

wm_window_t *wm_create_window(const char *title, int32_t x, int32_t y,
                              int32_t w, int32_t h, uint32_t accent_color)
{
    int32_t slot = -1;
    uint32_t i;
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();

    for (i = 0u; i < WM_MAX_WINDOWS; i++) {
        if (windows[i].id == 0u) { slot = (int32_t)i; break; }
    }
    if (slot < 0) return NULL;

    if (w < 220) w = 220;
    if (h < 160) h = 160;
    if (x < 0) x = (scr_w - w) / 2 + (int32_t)((win_count * 16u) % 80u);
    if (y < 0) y = (scr_h - TASKBAR_H - 24 - h) / 2 + (int32_t)((win_count * 14u) % 60u);
    if (y < 8) y = 8;

    memset(&windows[slot], 0, sizeof(wm_window_t));
    windows[slot].id                 = next_win_id++;
    windows[slot].x                  = x;
    windows[slot].y                  = y;
    windows[slot].w                  = w;
    windows[slot].h                  = h;
    windows[slot].can_maximize       = true;
    windows[slot].accent_color       = accent_color ? accent_color : gfx_palette()->accent;
    windows[slot].open_anim_start_ms = timer_get_uptime_ms();
    strncpy(windows[slot].title, title ? title : "Window", WM_TITLE_MAX - 1u);

    z_order[win_count++] = windows[slot].id;
    wm_focus_window(&windows[slot]);
    start_open = false;
    action_open = false;
    ctx_menu_open = false;
    wm_invalidate_all();
    return &windows[slot];
}

void wm_set_title(wm_window_t *win, const char *title)
{
    if (win != NULL && title != NULL) {
        strncpy(win->title, title, WM_TITLE_MAX - 1u);
        win->title[WM_TITLE_MAX - 1u] = '\0';
        wm_invalidate_window(win);
    }
}

void wm_get_client_rect(const wm_window_t *win, int32_t *out_x, int32_t *out_y,
                        int32_t *out_w, int32_t *out_h)
{
    if (win == NULL) return;
    if (out_x) *out_x = win->x + WM_BORDER_SIZE;
    if (out_y) *out_y = win->y + TITLEBAR_H;
    if (out_w) *out_w = win->w - WM_BORDER_SIZE * 2;
    if (out_h) *out_h = win->h - TITLEBAR_H - WM_BORDER_SIZE;
}

bool wm_is_focused(const wm_window_t *win)
{
    return (win != NULL && win->id != 0u && win->id == focused_id);
}

void wm_focus_window(wm_window_t *win)
{
    int32_t pos = -1;
    uint32_t i;
    if (win == NULL || win->id == 0u) return;

    win->minimized = false;
    focused_id = win->id;

    for (i = 0u; i < win_count; i++) {
        if (z_order[i] == win->id) { pos = (int32_t)i; break; }
    }
    if (pos >= 0) {
        for (i = (uint32_t)pos; i + 1u < win_count; i++) z_order[i] = z_order[i + 1u];
        z_order[win_count - 1u] = win->id;
    }
    wm_invalidate_all();
}

void wm_minimize_window(wm_window_t *win)
{
    int32_t i;
    if (win == NULL || win->id == 0u) return;
    win->minimized = true;
    if (focused_id == win->id) {
        focused_id = 0u;
        for (i = (int32_t)win_count - 1; i >= 0; i--) {
            wm_window_t *w = find_win_by_id(z_order[i]);
            if (w != NULL && !w->minimized) {
                focused_id = w->id;
                break;
            }
        }
    }
    wm_invalidate_all();
}

void wm_toggle_maximize_window(wm_window_t *win)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();
    if (win == NULL || win->id == 0u || !win->can_maximize) return;
    if (!win->maximized) {
        win->saved_x = win->x;
        win->saved_y = win->y;
        win->saved_w = win->w;
        win->saved_h = win->h;
        win->x = 6;
        win->y = 6;
        win->w = scr_w - 12;
        win->h = scr_h - TASKBAR_H - TASKBAR_PAD_B - 14;
        win->maximized = true;
    } else {
        win->x = win->saved_x;
        win->y = win->saved_y;
        win->w = win->saved_w;
        win->h = win->saved_h;
        win->maximized = false;
    }
    wm_invalidate_all();
}

void wm_close_window(wm_window_t *win)
{
    int32_t pos = -1;
    uint32_t i, old_id;
    int32_t j;
    if (win == NULL || win->id == 0u) return;

    old_id = win->id;
    if (win->on_close != NULL) win->on_close(win);
    win->id = 0u;

    for (i = 0u; i < win_count; i++) {
        if (z_order[i] == old_id) { pos = (int32_t)i; break; }
    }
    if (pos >= 0) {
        for (i = (uint32_t)pos; i + 1u < win_count; i++) z_order[i] = z_order[i + 1u];
        win_count--;
    }
    if (focused_id == old_id) {
        focused_id = 0u;
        for (j = (int32_t)win_count - 1; j >= 0; j--) {
            wm_window_t *w = find_win_by_id(z_order[j]);
            if (w != NULL && !w->minimized) {
                focused_id = w->id;
                break;
            }
        }
    }
    audio_play_sfx(AUDIO_SND_CLICK);
    wm_invalidate_all();
}

void wm_close_window_by_id(uint32_t id)
{
    wm_close_window(find_win_by_id(id));
}

uint32_t wm_get_window_count(void) { return win_count; }
const wm_window_t *wm_get_window_by_index(uint32_t idx)
{
    return (idx < win_count) ? find_win_by_id(z_order[idx]) : NULL;
}

static void draw_app_badge(int32_t x, int32_t y, int32_t sz, uint8_t badge, uint32_t accent)
{
    gfx_fill_rounded_rect_aa(x, y, sz, sz, 7, accent);
    switch (badge) {
        case 1:
            gfx_draw_circle(x + sz / 2, y + sz / 2, sz / 3, COLOR_WHITE);
            gfx_draw_aa_line(x + sz / 4, y + sz / 2, x + 3 * sz / 4, y + sz / 2, COLOR_WHITE);
            gfx_draw_aa_line(x + sz / 2, y + sz / 4, x + sz / 2, y + 3 * sz / 4, COLOR_WHITE);
            break;
        case 2:
            gfx_fill_rounded_rect_aa(x + 7, y + 10, sz - 14, sz - 15, 3, COLOR_WHITE);
            gfx_fill_rect(x + sz / 2 - 4, y + 6, 8, 4, COLOR_WHITE);
            break;
        case 3:
            gfx_fill_rounded_rect_aa(x + 5, y + 8, sz / 2 - 2, 5, 2, COLOR_WHITE);
            gfx_fill_rounded_rect_aa(x + 5, y + 11, sz - 10, sz - 17, 3, RGB(255, 232, 168));
            break;
        case 4:
            gfx_draw_string(x + 5, y + (sz - FONT_HEIGHT) / 2, ">_", COLOR_WHITE, 0u);
            break;
        case 5:
            gfx_draw_circle(x + sz / 2, y + sz / 2, sz / 4, COLOR_WHITE);
            gfx_fill_circle_aa(x + sz / 2, y + sz / 2, sz / 8, COLOR_WHITE);
            break;
        case 6:
            gfx_draw_aa_line(x + 5, y + sz / 2, x + sz / 3, y + sz / 2, COLOR_WHITE);
            gfx_draw_aa_line(x + sz / 3, y + sz / 2, x + sz / 2, y + 7, COLOR_WHITE);
            gfx_draw_aa_line(x + sz / 2, y + 7, x + 2 * sz / 3, y + sz - 7, COLOR_WHITE);
            gfx_draw_aa_line(x + 2 * sz / 3, y + sz - 7, x + sz - 5, y + sz / 2, COLOR_WHITE);
            break;
        default: {
            char ch[2] = { (char)('A' + (badge % 26u)), '\0' };
            gfx_draw_string(x + (sz - FONT_WIDTH) / 2, y + (sz - FONT_HEIGHT) / 2, ch, COLOR_WHITE, 0u);
            break;
        }
    }
}

static void draw_desktop_icons(int32_t mx, int32_t my)
{
    int32_t scr_h = (int32_t)gfx_get_height();
    int32_t col = 0, row = 0, i;
    int32_t max_rows = (scr_h - TASKBAR_H - 48) / 86;
    if (max_rows < 1) max_rows = 1;

    for (i = 0; i < 8; i++) {
        const dock_app_t *app = &all_apps[i];
        int32_t ix = 18 + col * 98;
        int32_t iy = 18 + row * 86;
        bool hover = (mx >= ix && mx < ix + 86 && my >= iy && my < iy + 78);
        int32_t lbl_w = gfx_measure_string(app->label);

        if (i == sel_desktop_icon) {
            gfx_fill_rounded_rect_aa(ix, iy, 86, 78, 8, ARGB(95, 72, 152, 255));
            gfx_draw_rounded_rect_aa(ix, iy, 86, 78, 8, ARGB(170, 140, 200, 255));
        } else if (hover) {
            gfx_fill_rounded_rect_aa(ix, iy, 86, 78, 8, ARGB(48, 255, 255, 255));
        }

        draw_app_badge(ix + 23, iy + 8, 40, app->badge, app->accent);
        gfx_draw_string(ix + 43 - lbl_w / 2 + 1, iy + 54 + 1, app->label, ARGB(150, 0, 0, 0), 0u);
        gfx_draw_string(ix + 43 - lbl_w / 2, iy + 54, app->label, COLOR_WHITE, 0u);

        row++;
        if (row >= max_rows) { row = 0; col++; }
    }
}

static void draw_window(wm_window_t *win, bool is_focused, int32_t mx, int32_t my)
{
    const gfx_palette_t *pal = gfx_palette();
    uint32_t now = timer_get_uptime_ms();
    int32_t anim = gfx_get_high_perf() ? 256 : ease_out_cubic_fp(now - win->open_anim_start_ms, 180u);
    int32_t wx = win->x;
    int32_t wy = win->y + ((256 - anim) * 14) / 256;
    int32_t ww = win->w;
    int32_t wh = win->h;
    int32_t cx = wx + WM_BORDER_SIZE, cy = wy + TITLEBAR_H;
    int32_t cw = ww - WM_BORDER_SIZE * 2, ch = wh - TITLEBAR_H - WM_BORDER_SIZE;

    gfx_draw_shadow(wx, wy, ww, wh, 10, is_focused ? 8 : 5);
    gfx_fill_rounded_rect_aa(wx, wy, ww, wh, 10, pal->win_bg);

    if (is_focused) {
        gfx_fill_acrylic(wx + 1, wy + 1, ww - 2, TITLEBAR_H - 1, 9,
                         pal->mode == THEME_DARK ? ARGB(220, 32, 40, 58) : ARGB(220, 232, 239, 250));
    } else {
        gfx_fill_rounded_rect_aa(wx + 1, wy + 1, ww - 2, TITLEBAR_H - 1, 9, pal->title_bg);
    }

    draw_app_badge(wx + 10, wy + 5, 22, badge_for_color(win->accent_color), win->accent_color);
    gfx_draw_string(wx + 40, wy + 7, win->title, pal->text_primary, 0u);

    {
        int32_t bx_close = wx + ww - 36;
        int32_t bx_max   = wx + ww - 68;
        int32_t bx_min   = wx + ww - 100;
        bool h_close = (mx >= bx_close && mx < bx_close + 28 && my >= wy + 4 && my < wy + 28);
        bool h_max   = (mx >= bx_max   && mx < bx_max + 28   && my >= wy + 4 && my < wy + 28);
        bool h_min   = (mx >= bx_min   && mx < bx_min + 28   && my >= wy + 4 && my < wy + 28);

        if (h_min) gfx_fill_rounded_rect_aa(bx_min, wy + 4, 28, 24, 6, pal->control_hover);
        gfx_fill_rect(bx_min + 9, wy + 17, 10, 2, pal->text_primary);

        if (h_max) gfx_fill_rounded_rect_aa(bx_max, wy + 4, 28, 24, 6, pal->control_hover);
        gfx_draw_rect(bx_max + 9, wy + 10, 10, 10, pal->text_primary);

        gfx_fill_rounded_rect_aa(bx_close, wy + 4, 28, 24, 6,
                                 h_close ? RGB(226, 62, 74) : pal->control_bg);
        gfx_draw_aa_line(bx_close + 9, wy + 11, bx_close + 19, wy + 21,
                         h_close ? COLOR_WHITE : pal->text_primary);
        gfx_draw_aa_line(bx_close + 19, wy + 11, bx_close + 9, wy + 21,
                         h_close ? COLOR_WHITE : pal->text_primary);
    }

    gfx_draw_rounded_rect_aa(wx, wy, ww, wh, 10, is_focused ? win->accent_color : pal->win_border);

    if (cw > 4 && ch > 4 && win->on_paint != NULL) {
        gfx_set_clip(cx, cy, cw, ch);
        win->on_paint(win, cx, cy, cw, ch);
        gfx_reset_clip();
    }

    if (!win->maximized) {
        gfx_draw_aa_line(wx + ww - 11, wy + wh - 4, wx + ww - 4, wy + wh - 11, pal->text_secondary);
        gfx_draw_aa_line(wx + ww - 7,  wy + wh - 4, wx + ww - 4, wy + wh - 7,  pal->text_secondary);
    }
}

static void draw_taskbar(int32_t mx, int32_t my)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();
    const gfx_palette_t *pal = gfx_palette();
    uint32_t dock_count = 6u;
    uint32_t total_slots = dock_count + win_count;
    int32_t dock_w = (int32_t)(total_slots * 44u + 28u);
    int32_t dock_x = (scr_w - dock_w) / 2;
    int32_t bar_y  = scr_h - TASKBAR_H - TASKBAR_PAD_B;
    uint32_t i;

    if (dock_x < 12) dock_x = 12;
    gfx_draw_shadow(dock_x, bar_y, dock_w, TASKBAR_H, 14, 7);
    gfx_fill_acrylic(dock_x, bar_y, dock_w, TASKBAR_H, 14, pal->taskbar_tint);

    {
        int32_t sx = dock_x + 12, sy = bar_y + 7;
        bool hover = (mx >= sx && mx < sx + 36 && my >= sy && my < sy + 36);
        if (start_open || hover) {
            gfx_fill_rounded_rect_aa(sx, sy, 36, 36, 8, ARGB(95, 76, 154, 255));
        }
        gfx_fill_rounded_rect_aa(sx + 7,  sy + 7,  10, 10, 2, RGB(58, 152, 255));
        gfx_fill_rounded_rect_aa(sx + 19, sy + 7,  10, 10, 2, RGB(64, 212, 232));
        gfx_fill_rounded_rect_aa(sx + 7,  sy + 19, 10, 10, 2, RGB(88, 124, 246));
        gfx_fill_rounded_rect_aa(sx + 19, sy + 19, 10, 10, 2, RGB(104, 232, 198));
    }

    for (i = 0u; i < 5u; i++) {
        int32_t ix = dock_x + 12 + (int32_t)((i + 1u) * 44u);
        int32_t iy = bar_y + 7;
        bool hover = (mx >= ix && mx < ix + 36 && my >= iy && my < iy + 36);
        if (hover) gfx_fill_rounded_rect_aa(ix, iy, 36, 36, 8, pal->control_hover);
        draw_app_badge(ix + 2, iy + 2, 32, all_apps[i].badge, all_apps[i].accent);
    }

    for (i = 0u; i < win_count; i++) {
        const wm_window_t *w = find_win_by_id(z_order[i]);
        int32_t ix = dock_x + 12 + (int32_t)((dock_count + i) * 44u);
        int32_t iy = bar_y + 7;
        bool is_foc = (w != NULL && w->id == focused_id && !w->minimized);
        uint32_t col = w ? w->accent_color : pal->accent;
        if (is_foc) gfx_fill_rounded_rect_aa(ix, iy, 36, 36, 8, ARGB(95, 255, 255, 255));
        draw_app_badge(ix + 3, iy + 3, 30, badge_for_color(col), col);
        gfx_fill_rounded_rect_aa(ix + (is_foc ? 8 : 13), iy + 34, is_foc ? 20 : 10, 3, 1,
                                 is_foc ? pal->accent : pal->text_secondary);
    }

    {
        int32_t tray_w = 248;
        int32_t tray_x = scr_w - tray_w - 14;
        rtc_time_t rt;
        net_status_t ns;
        char clk[16], dat[16];

        rtc_read(&rt);
        net_get_status(&ns);
        ksnprintf(clk, sizeof(clk), "%02u:%02u", rt.hour, rt.minute);
        ksnprintf(dat, sizeof(dat), "%02u.%02u", rt.day, rt.month);

        gfx_draw_shadow(tray_x, bar_y, tray_w, TASKBAR_H, 14, 6);
        gfx_fill_acrylic(tray_x, bar_y, tray_w, TASKBAR_H, 14, pal->taskbar_tint);

        gfx_draw_string(tray_x + 12, bar_y + 16, ns.nic_present ? "NET" : "OFF",
                        ns.nic_present ? RGB(72, 224, 152) : pal->text_secondary, 0u);
        gfx_draw_string(tray_x + 54, bar_y + 16, audio_is_muted() ? "MUTE" : "VOL",
                        audio_is_muted() ? RGB(236, 98, 98) : pal->text_primary, 0u);
        gfx_fill_rounded_rect_aa(tray_x + 102, bar_y + 10, 34, 30, 6, pal->control_bg);
        gfx_draw_string(tray_x + 109, bar_y + 16,
                        keyboard_get_layout() == KBD_LAYOUT_RU ? "RU" : "EN",
                        pal->text_primary, 0u);
        gfx_draw_string(tray_x + 148, bar_y + 7,  clk, pal->text_primary, 0u);
        gfx_draw_string(tray_x + 148, bar_y + 25, dat, pal->text_secondary, 0u);
        gfx_fill_rounded_rect_aa(tray_x + 208, bar_y + 10, 30, 30, 6,
                                 action_open ? pal->accent : pal->control_bg);
        gfx_fill_circle_aa(tray_x + 223, bar_y + 25, 5,
                           (notif_count > 0u) ? RGB(255, 198, 68) : COLOR_WHITE);
    }
}

static void draw_start_menu(int32_t mx, int32_t my)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();
    const gfx_palette_t *pal = gfx_palette();
    int32_t mw = 480, mh = 430;
    int32_t sx = (scr_w - mw) / 2;
    int32_t sy = scr_h - TASKBAR_H - TASKBAR_PAD_B - mh - 12;
    int32_t i, vis = 0;

    gfx_draw_shadow(sx, sy, mw, mh, 14, 10);
    gfx_fill_acrylic(sx, sy, mw, mh, 14,
                     pal->mode == THEME_DARK ? ARGB(235, 22, 27, 40) : ARGB(238, 244, 248, 255));

    gfx_fill_rounded_rect_aa(sx + 20, sy + 18, mw - 40, 36, 8, pal->control_bg);
    gfx_draw_string(sx + 32, sy + 27,
                    start_search[0] ? start_search : "Поиск приложений (введите с клавиатуры)...",
                    start_search[0] ? pal->text_primary : pal->text_secondary, 0u);

    for (i = 0; i < 11; i++) {
        int32_t col, row, ax, ay, lw;
        bool hover;
        if (start_search[0] != '\0' && strcasestr(all_apps[i].label, start_search) == NULL) continue;
        col = vis % 4; row = vis / 4;
        ax = sx + 22 + col * 110; ay = sy + 72 + row * 94;
        hover = (mx >= ax && mx < ax + 104 && my >= ay && my < ay + 86);
        if (hover) gfx_fill_rounded_rect_aa(ax, ay, 104, 86, 8, pal->control_hover);
        draw_app_badge(ax + 32, ay + 10, 40, all_apps[i].badge, all_apps[i].accent);
        lw = gfx_measure_string(all_apps[i].label);
        gfx_draw_string(ax + 52 - lw / 2, ay + 58, all_apps[i].label, pal->text_primary, 0u);
        vis++;
    }

    gfx_fill_rect_alpha(sx + 16, sy + mh - 58, mw - 32, 1, pal->win_border);
    gfx_draw_string(sx + 24, sy + mh - 38, "Horizon User", pal->text_primary, 0u);

    gfx_fill_rounded_rect_aa(sx + 202, sy + mh - 46, 88, 32, 6, pal->control_bg);
    gfx_draw_string(sx + 210, sy + mh - 39, "Recovery", pal->text_primary, 0u);

    gfx_fill_rounded_rect_aa(sx + 298, sy + mh - 46, 82, 32, 6, pal->control_bg);
    gfx_draw_string(sx + 308, sy + mh - 39, "Рестарт", pal->text_primary, 0u);

    gfx_fill_rounded_rect_aa(sx + 388, sy + mh - 46, 72, 32, 6, RGB(196, 56, 70));
    gfx_draw_string(sx + 398, sy + mh - 39, "Выкл.", COLOR_WHITE, 0u);
}

static void draw_action_center(void)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();
    const gfx_palette_t *pal = gfx_palette();
    int32_t aw = 320, ah = 390;
    int32_t ax = scr_w - aw - 14;
    int32_t ay = scr_h - TASKBAR_H - TASKBAR_PAD_B - ah - 12;
    uint32_t i;

    gfx_draw_shadow(ax, ay, aw, ah, 14, 9);
    gfx_fill_acrylic(ax, ay, aw, ah, 14,
                     pal->mode == THEME_DARK ? ARGB(236, 24, 29, 44) : ARGB(238, 245, 249, 255));
    gfx_draw_string(ax + 18, ay + 14, "Центр уведомлений", pal->text_primary, 0u);

    {
        const char *qlabels[4] = {
            pal->mode == THEME_DARK ? "Тема: Dark" : "Тема: Light",
            gfx_get_night_light() ? "Ноч. свет ON" : "Ноч. свет",
            gfx_get_high_perf() ? "Макс. FPS ON" : "Макс. FPS",
            audio_is_muted() ? "Звук: Выкл" : "Звук: Вкл"
        };
        bool qact[4] = {
            pal->mode == THEME_LIGHT, gfx_get_night_light(),
            gfx_get_high_perf(), !audio_is_muted()
        };
        int32_t q;
        for (q = 0; q < 4; q++) {
            int32_t qx = ax + 16 + (q % 2) * 146;
            int32_t qy = ay + 48 + (q / 2) * 48;
            gfx_fill_rounded_rect_aa(qx, qy, 138, 40, 8,
                                     qact[q] ? pal->accent : pal->control_bg);
            gfx_draw_string(qx + 10, qy + 11, qlabels[q],
                            qact[q] ? COLOR_WHITE : pal->text_primary, 0u);
        }
    }

    gfx_draw_string(ax + 18, ay + 154, "События системы:", pal->text_secondary, 0u);
    for (i = 0u; i < notif_count && i < 4u; i++) {
        int32_t ny = ay + 180 + (int32_t)i * 48;
        const notif_item_t *n = &notifs[notif_count - 1u - i];
        gfx_fill_rounded_rect_aa(ax + 16, ny, aw - 32, 42, 6, pal->win_surface);
        gfx_draw_string(ax + 24, ny + 4,  n->title, pal->accent, 0u);
        gfx_draw_string(ax + 24, ny + 22, n->body,  pal->text_secondary, 0u);
    }
}

static void draw_context_menu(int32_t mx, int32_t my)
{
    static const char *items[5] = {
        "Обновить рабочий стол",
        "Создать заметку",
        "Следующие обои",
        "Снимок экрана (.bmp)",
        "Параметры экрана"
    };
    const gfx_palette_t *pal = gfx_palette();
    int32_t cw = 230, ch = 176, i;

    gfx_draw_shadow(ctx_menu_x, ctx_menu_y, cw, ch, 10, 7);
    gfx_fill_acrylic(ctx_menu_x, ctx_menu_y, cw, ch, 10,
                     pal->mode == THEME_DARK ? ARGB(240, 26, 32, 48) : ARGB(240, 248, 251, 255));
    for (i = 0; i < 5; i++) {
        int32_t iy = ctx_menu_y + 8 + i * 32;
        bool hover = (mx >= ctx_menu_x + 6 && mx < ctx_menu_x + cw - 6 && my >= iy && my < iy + 28);
        if (hover) gfx_fill_rounded_rect_aa(ctx_menu_x + 6, iy, cw - 12, 28, 6, pal->accent);
        gfx_draw_string(ctx_menu_x + 16, iy + 5, items[i],
                        hover ? COLOR_WHITE : pal->text_primary, 0u);
    }
}

static void render_scene(int32_t mx, int32_t my)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();
    uint32_t i;

    gfx_blit_wallpaper(0, 0, scr_w, scr_h);
    draw_desktop_icons(mx, my);

    for (i = 0u; i < win_count; i++) {
        wm_window_t *w = find_win_by_id(z_order[i]);
        if (w != NULL && !w->minimized) {
            draw_window(w, w->id == focused_id, mx, my);
        }
    }

    if (start_open)    draw_start_menu(mx, my);
    if (action_open)   draw_action_center();
    if (ctx_menu_open) draw_context_menu(mx, my);

    if (notif_count > 0u && timer_get_uptime_ms() < toast_until_ms && !action_open) {
        const notif_item_t *t = &notifs[notif_count - 1u];
        const gfx_palette_t *pal = gfx_palette();
        int32_t tx = scr_w - 310, ty = 16;
        gfx_draw_shadow(tx, ty, 294, 58, 10, 6);
        gfx_fill_acrylic(tx, ty, 294, 58, 10, pal->win_surface);
        gfx_draw_string(tx + 14, ty + 8,  t->title, pal->accent, 0u);
        gfx_draw_string(tx + 14, ty + 30, t->body,  pal->text_primary, 0u);
    }

    if (alt_tab_open && win_count > 0u) {
        const gfx_palette_t *pal = gfx_palette();
        int32_t bw = (int32_t)(win_count * 120u + 24u);
        int32_t bx = (scr_w - bw) / 2, by = (scr_h - 90) / 2;
        gfx_draw_shadow(bx, by, bw, 90, 12, 8);
        gfx_fill_acrylic(bx, by, bw, 90, 12, pal->taskbar_tint);
        for (i = 0u; i < win_count; i++) {
            const wm_window_t *w = find_win_by_id(z_order[i]);
            int32_t cx = bx + 12 + (int32_t)i * 120;
            if (i == (alt_tab_idx % win_count)) {
                gfx_fill_rounded_rect_aa(cx, by + 10, 112, 70, 8, pal->accent);
            }
            if (w != NULL) {
                draw_app_badge(cx + 40, by + 16, 32, badge_for_color(w->accent_color), pal->control_bg);
                gfx_draw_string(cx + 8, by + 54, w->title, COLOR_WHITE, 0u);
            }
        }
    }

    draw_taskbar(mx, my);
}

static void handle_mouse_down(int32_t mx, int32_t my, uint8_t btn)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();
    int32_t bar_y = scr_h - TASKBAR_H - TASKBAR_PAD_B;
    int32_t j;
    uint32_t i;

    if (ctx_menu_open) {
        if (btn == WM_MOUSE_LEFT && mx >= ctx_menu_x && mx < ctx_menu_x + 230 &&
            my >= ctx_menu_y && my < ctx_menu_y + 176) {
            int32_t item = (my - ctx_menu_y - 8) / 32;
            ctx_menu_open = false;
            if (item == 0) wm_invalidate_all();
            else if (item == 1) app_notepad_launch(NULL);
            else if (item == 2) gfx_set_wallpaper((uint8_t)(gfx_get_wallpaper() + 1u));
            else if (item == 3) {
                char path[64];
                ksnprintf(path, sizeof(path), "/home/Pictures/shot_%u.bmp", shot_counter++);
                gfx_save_bmp_rect(path, 0, 0, scr_w, scr_h);
                wm_notify("Screenshot saved", path);
            } else if (item == 4) app_settings_launch();
            return;
        }
        ctx_menu_open = false;
    }

    if (start_open) {
        int32_t mw = 480, mh = 430;
        int32_t sx = (scr_w - mw) / 2, sy = bar_y - mh - 12;
        if (mx >= sx && mx < sx + mw && my >= sy && my < sy + mh) {
            int32_t vis = 0;
            if (my >= sy + mh - 46 && my < sy + mh - 14) {
                if (mx >= sx + 202 && mx < sx + 290) { start_open = false; system_reboot_to_recovery(); return; }
                if (mx >= sx + 298 && mx < sx + 380) system_reboot();
                if (mx >= sx + 388 && mx < sx + 460) system_shutdown();
            }
            for (j = 0; j < 11; j++) {
                int32_t col, row, ax, ay;
                if (start_search[0] != '\0' && strcasestr(all_apps[j].label, start_search) == NULL) continue;
                col = vis % 4; row = vis / 4;
                ax = sx + 22 + col * 110; ay = sy + 72 + row * 94;
                if (mx >= ax && mx < ax + 104 && my >= ay && my < ay + 86) {
                    start_open = false;
                    audio_play_sfx(AUDIO_SND_CLICK);
                    all_apps[j].launch();
                    return;
                }
                vis++;
            }
            return;
        }
        start_open = false;
    }

    if (action_open) {
        int32_t aw = 320, ah = 390;
        int32_t ax = scr_w - aw - 14, ay = bar_y - ah - 12;
        if (mx >= ax && mx < ax + aw && my >= ay && my < ay + ah) {
            int32_t q;
            for (q = 0; q < 4; q++) {
                int32_t qx = ax + 16 + (q % 2) * 146;
                int32_t qy = ay + 48 + (q / 2) * 48;
                if (mx >= qx && mx < qx + 138 && my >= qy && my < qy + 40) {
                    if (q == 0) gfx_set_theme(gfx_get_theme() == THEME_DARK ? THEME_LIGHT : THEME_DARK);
                    else if (q == 1) gfx_set_night_light(!gfx_get_night_light());
                    else if (q == 2) gfx_set_high_perf(!gfx_get_high_perf());
                    else if (q == 3) audio_toggle_mute();
                    audio_play_sfx(AUDIO_SND_CLICK);
                    wm_invalidate_all();
                    return;
                }
            }
            return;
        }
        action_open = false;
    }

    if (my >= bar_y && my < bar_y + TASKBAR_H) {
        uint32_t total_slots = 6u + win_count;
        int32_t dock_w = (int32_t)(total_slots * 44u + 28u);
        int32_t dock_x = (scr_w - dock_w) / 2;
        int32_t tray_x = scr_w - 248 - 14;
        if (dock_x < 12) dock_x = 12;

        if (mx >= dock_x + 12 && mx < dock_x + 48) {
            start_open = !start_open;
            start_search[0] = '\0';
            audio_play_sfx(AUDIO_SND_CLICK);
            wm_invalidate_all();
            return;
        }
        for (i = 0u; i < 5u; i++) {
            int32_t ix = dock_x + 12 + (int32_t)((i + 1u) * 44u);
            if (mx >= ix && mx < ix + 36) {
                audio_play_sfx(AUDIO_SND_CLICK);
                all_apps[i].launch();
                return;
            }
        }
        for (i = 0u; i < win_count; i++) {
            int32_t ix = dock_x + 12 + (int32_t)((6u + i) * 44u);
            if (mx >= ix && mx < ix + 36) {
                wm_window_t *w = find_win_by_id(z_order[i]);
                if (w != NULL) {
                    if (w->id == focused_id && !w->minimized) wm_minimize_window(w);
                    else wm_focus_window(w);
                }
                return;
            }
        }
        if (mx >= tray_x) {
            if (mx >= tray_x + 50 && mx < tray_x + 98) audio_toggle_mute();
            else if (mx >= tray_x + 100 && mx < tray_x + 140) keyboard_toggle_layout();
            else if (mx >= tray_x + 200) action_open = !action_open;
            audio_play_sfx(AUDIO_SND_CLICK);
            wm_invalidate_all();
            return;
        }
    }

    for (j = (int32_t)win_count - 1; j >= 0; j--) {
        wm_window_t *w = find_win_by_id(z_order[j]);
        if (w == NULL || w->minimized) continue;
        if (mx >= w->x && mx < w->x + w->w && my >= w->y && my < w->y + w->h) {
            wm_focus_window(w);
            if (my < w->y + TITLEBAR_H) {
                if (btn == WM_MOUSE_LEFT) {
                    if (mx >= w->x + w->w - 36 && mx < w->x + w->w - 8) { wm_close_window(w); return; }
                    if (mx >= w->x + w->w - 68 && mx < w->x + w->w - 40) { wm_toggle_maximize_window(w); return; }
                    if (mx >= w->x + w->w - 100 && mx < w->x + w->w - 72) { wm_minimize_window(w); return; }
                    if (!w->maximized) {
                        drag_win_id = w->id;
                        drag_off_x = mx - w->x;
                        drag_off_y = my - w->y;
                    }
                }
            } else if (!w->maximized && btn == WM_MOUSE_LEFT &&
                       mx >= w->x + w->w - 14 && my >= w->y + w->h - 14) {
                resize_win_id = w->id;
                resize_start_w = w->w; resize_start_h = w->h;
                resize_start_mx = mx; resize_start_my = my;
            } else if (w->on_mouse_down != NULL) {
                w->on_mouse_down(w, mx - (w->x + WM_BORDER_SIZE), my - (w->y + TITLEBAR_H), btn);
            }
            wm_invalidate_all();
            return;
        }
    }

    {
        int32_t max_rows = (scr_h - TASKBAR_H - 48) / 86;
        int32_t col = 0, row = 0;
        if (max_rows < 1) max_rows = 1;
        for (j = 0; j < 8; j++) {
            int32_t ix = 18 + col * 98, iy = 18 + row * 86;
            if (mx >= ix && mx < ix + 86 && my >= iy && my < iy + 78) {
                uint32_t now = timer_get_uptime_ms();
                sel_desktop_icon = j;
                if (btn == WM_MOUSE_LEFT && last_click_icon == j && (uint32_t)(now - last_click_ms) < 420u) {
                    audio_play_sfx(AUDIO_SND_CLICK);
                    all_apps[j].launch();
                    last_click_icon = -1;
                } else {
                    last_click_icon = j;
                    last_click_ms = now;
                }
                wm_invalidate_all();
                return;
            }
            row++;
            if (row >= max_rows) { row = 0; col++; }
        }
    }

    sel_desktop_icon = -1;
    if (btn == WM_MOUSE_RIGHT) {
        ctx_menu_open = true;
        ctx_menu_x = (mx + 230 > scr_w) ? (scr_w - 234) : mx;
        ctx_menu_y = (my + 176 > bar_y) ? (bar_y - 180) : my;
    }
    wm_invalidate_all();
}

void wm_init(void)
{
    memset(windows, 0, sizeof(windows));
    memset(notifs, 0, sizeof(notifs));
    memset(extra_apps, 0, sizeof(extra_apps));
    win_count = 0u;
    focused_id = 0u;
    start_open = false;
    action_open = false;
    ctx_menu_open = false;
    need_recomposite = true;
    mouse_get_state(&prev_ms);
    wm_notify("HorizonOS 2.0.0", "Aurora Fluent Edition ready");
}

void wm_step(void)
{
    mouse_state_t ms;
    key_event_t ev;
    rtc_time_t rt;
    uint32_t now = timer_get_uptime_ms();
    bool cursor_moved;

    net_poll();
    mouse_get_state(&ms);
    cursor_moved = (ms.x != prev_ms.x || ms.y != prev_ms.y);

    if (drag_win_id != 0u) {
        if (!ms.left_btn) drag_win_id = 0u;
        else if (cursor_moved) {
            wm_window_t *w = find_win_by_id(drag_win_id);
            if (w != NULL) {
                w->x = ms.x - drag_off_x;
                w->y = (ms.y - drag_off_y < 0) ? 0 : (ms.y - drag_off_y);
                need_recomposite = true;
            }
        }
    } else if (resize_win_id != 0u) {
        if (!ms.left_btn) resize_win_id = 0u;
        else if (cursor_moved) {
            wm_window_t *w = find_win_by_id(resize_win_id);
            if (w != NULL) {
                int32_t nw = resize_start_w + (ms.x - resize_start_mx);
                int32_t nh = resize_start_h + (ms.y - resize_start_my);
                w->w = (nw < 240) ? 240 : nw;
                w->h = (nh < 170) ? 170 : nh;
                need_recomposite = true;
            }
        }
    }

    if (ms.left_btn && !prev_ms.left_btn)  handle_mouse_down(ms.x, ms.y, WM_MOUSE_LEFT);
    if (ms.right_btn && !prev_ms.right_btn) handle_mouse_down(ms.x, ms.y, WM_MOUSE_RIGHT);
    if (!ms.left_btn && prev_ms.left_btn && focused_id != 0u) {
        wm_window_t *w = find_win_by_id(focused_id);
        if (w != NULL && w->on_mouse_up != NULL && !w->minimized) {
            w->on_mouse_up(w, ms.x - (w->x + WM_BORDER_SIZE), ms.y - (w->y + TITLEBAR_H), WM_MOUSE_LEFT);
            need_recomposite = true;
        }
    }
    if (ms.scroll_delta != 0 && focused_id != 0u) {
        wm_window_t *w = find_win_by_id(focused_id);
        if (w != NULL && w->on_scroll != NULL && !w->minimized) {
            w->on_scroll(w, ms.scroll_delta);
            need_recomposite = true;
        }
    }

    while (keyboard_poll_event(&ev)) {
        if (!ev.pressed) {
            if (alt_tab_open && !ev.alt) {
                alt_tab_open = false;
                if (win_count > 0u) wm_focus_window(find_win_by_id(z_order[alt_tab_idx % win_count]));
                need_recomposite = true;
            }
            continue;
        }
        if (ev.code == KEY_LWIN) {
            start_open = !start_open;
            start_search[0] = '\0';
            need_recomposite = true;
            continue;
        }
        if (ev.code == KEY_PRTSC) {
            char path[64];
            ksnprintf(path, sizeof(path), "/home/Pictures/shot_%u.bmp", shot_counter++);
            gfx_save_bmp_rect(path, 0, 0, (int32_t)gfx_get_width(), (int32_t)gfx_get_height());
            wm_notify("Screenshot saved", path);
            continue;
        }
        if (ev.ctrl && ev.shift && ev.code == KEY_ESCAPE) { app_taskmgr_launch(); continue; }
        if (ev.win && (ev.ch == 'e' || ev.ch == 'E'))      { app_explorer_launch(); continue; }
        if (ev.win && (ev.ch == 'r' || ev.ch == 'R'))      { app_terminal_launch(); continue; }
        if (ev.alt && ev.code == KEY_F4) {
            if (focused_id != 0u) wm_close_window_by_id(focused_id);
            continue;
        }
        if (ev.alt && ev.code == KEY_TAB) {
            if (win_count > 1u) {
                if (!alt_tab_open) { alt_tab_open = true; alt_tab_idx = win_count - 2u; }
                else alt_tab_idx = (alt_tab_idx + win_count - 1u) % win_count;
                need_recomposite = true;
            }
            continue;
        }
        if (start_open) {
            size_t sl = strlen(start_search);
            if (ev.code == KEY_ESCAPE) start_open = false;
            else if (ev.code == KEY_BACKSPACE && sl > 0u) start_search[sl - 1u] = '\0';
            else if (ev.code == KEY_CHAR && ev.ch >= 0x20u && sl + 1u < sizeof(start_search)) {
                start_search[sl] = (char)ev.ch; start_search[sl + 1u] = '\0';
            }
            need_recomposite = true;
            continue;
        }
        if (focused_id != 0u) {
            wm_window_t *w = find_win_by_id(focused_id);
            if (w != NULL && w->on_key != NULL && !w->minimized) {
                w->on_key(w, &ev);
                need_recomposite = true;
            }
        }
    }

    if (!need_recomposite && (uint32_t)(now - last_anim_ms) >= 45u) {
        uint32_t wi;
        for (wi = 0u; wi < win_count; wi++) {
            const wm_window_t *w = find_win_by_id(z_order[wi]);
            if (w != NULL && !w->minimized &&
                ((uint32_t)(now - w->open_anim_start_ms) < 220u ||
                 w->accent_color == all_apps[5].accent ||
                 w->accent_color == all_apps[10].accent)) {
                need_recomposite = true;
                break;
            }
        }
        if (toast_until_ms > 0u && now >= toast_until_ms) {
            toast_until_ms = 0u;
            need_recomposite = true;
        }
        last_anim_ms = now;
    }

    rtc_read(&rt);
    if (rt.minute != last_minute) {
        last_minute = rt.minute;
        need_recomposite = true;
    }

    if (need_recomposite) {
        gfx_cursor_restore();
        render_scene(ms.x, ms.y);
        gfx_mark_all_dirty();
        gfx_present_dirty();
        gfx_cursor_save_and_draw(ms.x, ms.y);
        need_recomposite = false;
    } else if (cursor_moved) {
        if (start_open || ctx_menu_open ||
            ms.y >= (int32_t)gfx_get_height() - TASKBAR_H - TASKBAR_PAD_B - 4) {
            gfx_cursor_restore();
            render_scene(ms.x, ms.y);
            gfx_mark_all_dirty();
            gfx_present_dirty();
            gfx_cursor_save_and_draw(ms.x, ms.y);
        } else {
            gfx_cursor_restore();
            gfx_cursor_save_and_draw(ms.x, ms.y);
        }
    }

    prev_ms = ms;
}
