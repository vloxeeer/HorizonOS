/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/wm.h — Windows 10X Fluent Window Manager
 */

#ifndef HORIZON_WM_H
#define HORIZON_WM_H

#include "types.h"
#include "keyboard.h"

#define WM_MAX_WINDOWS     16u
#define WM_TITLE_MAX       64u
#define WM_TITLEBAR_HEIGHT 32
#define WM_BORDER_SIZE     1
#define WM_TASKBAR_HEIGHT  46

#define WM_MOUSE_LEFT   1u
#define WM_MOUSE_RIGHT  2u
#define WM_MOUSE_MIDDLE 4u

struct wm_window;

typedef void (*wm_paint_cb_t)(struct wm_window *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch);
typedef void (*wm_mouse_btn_cb_t)(struct wm_window *win, int32_t lx, int32_t ly, uint8_t btn);
typedef void (*wm_mouse_move_cb_t)(struct wm_window *win, int32_t lx, int32_t ly);
typedef void (*wm_scroll_cb_t)(struct wm_window *win, int32_t delta);
typedef void (*wm_key_cb_t)(struct wm_window *win, const key_event_t *ev);
typedef void (*wm_close_cb_t)(struct wm_window *win);

typedef struct wm_window {
    uint32_t id;
    char     title[WM_TITLE_MAX];
    int32_t  x, y, w, h;
    int32_t  saved_x, saved_y, saved_w, saved_h;
    bool     minimized;
    bool     maximized;
    bool     can_maximize;
    uint32_t accent_color;
    uint32_t open_anim_start_ms;
    void    *user_data;

    wm_paint_cb_t      on_paint;
    wm_mouse_btn_cb_t  on_mouse_down;
    wm_mouse_btn_cb_t  on_mouse_up;
    wm_mouse_move_cb_t on_mouse_move;
    wm_scroll_cb_t     on_scroll;
    wm_key_cb_t        on_key;
    wm_close_cb_t      on_close;
} wm_window_t;

void wm_init(void);
wm_window_t *wm_create_window(const char *title, int32_t x, int32_t y,
                              int32_t w, int32_t h, uint32_t accent_color);
void wm_close_window(wm_window_t *win);
void wm_focus_window(wm_window_t *win);
void wm_minimize_window(wm_window_t *win);
void wm_toggle_maximize_window(wm_window_t *win);
void wm_set_title(wm_window_t *win, const char *title);
void wm_get_client_rect(const wm_window_t *win,
                        int32_t *out_x, int32_t *out_y,
                        int32_t *out_w, int32_t *out_h);
bool wm_is_focused(const wm_window_t *win);

/* Пометить область экрана/окна на перерисовку */
void wm_invalidate_all(void);
void wm_invalidate_window(const wm_window_t *win);

/* Toast-уведомления и регистрация приложений из Horizon Store */
void wm_notify(const char *title, const char *message);
void wm_register_installed_app(const char *name, const char *exec_path);
uint32_t wm_get_window_count(void);
const wm_window_t *wm_get_window_by_index(uint32_t idx);
void wm_close_window_by_id(uint32_t id);

/* Основной тик композитора */
void wm_step(void);

#endif /* HORIZON_WM_H */
