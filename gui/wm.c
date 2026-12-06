/*
 * HorizonOS v1.0 "Aurora"
 * gui/wm.c — Композитный оконный менеджер HorizonWM (рабочий стол, окна, панель задач, меню Пуск)
 */

#include "wm.h"
#include "apps.h"
#include "graphics.h"
#include "kheap.h"
#include "string.h"
#include "rtc.h"
#include "timer.h"
#include "keyboard.h"
#include "mouse.h"
#include "speaker.h"
#include "task.h"

/* Цветовая тема HorizonOS "Aurora" */
#define WM_COL_BG_TOP        RGB(10, 17, 38)
#define WM_COL_BG_MID        RGB(19, 44, 84)
#define WM_COL_BG_BOT        RGB(14, 66, 92)
#define WM_COL_WIN_BG        RGB(22, 27, 42)
#define WM_COL_WIN_BORDER    RGB(62, 82, 120)
#define WM_COL_WIN_BORDER_HI RGB(92, 152, 255)
#define WM_COL_TITLE_ACT_L   RGB(30, 68, 138)
#define WM_COL_TITLE_ACT_R   RGB(44, 114, 178)
#define WM_COL_TITLE_INACT   RGB(36, 43, 62)

typedef struct {
    const char *label;
    uint32_t    color;
    void      (*launch)(void);
} desktop_shortcut_t;

static wm_window_t *windows[WM_MAX_WINDOWS];
static uint32_t     window_count = 0u;
static uint32_t     next_win_id  = 1u;

/* Состояние перетаскивания и ввода мыши */
static wm_window_t *drag_window     = NULL;
static int32_t      drag_offset_x   = 0;
static int32_t      drag_offset_y   = 0;
static wm_window_t *active_mouse_win = NULL;

static bool         prev_left_btn   = false;
static bool         prev_right_btn  = false;
static bool         prev_mid_btn    = false;
static int32_t      prev_mouse_x    = -1;
static int32_t      prev_mouse_y    = -1;

/* Меню "Horizon" (Пуск) и выбор иконки на рабочем столе */
static bool         start_menu_open   = false;
static int32_t      selected_shortcut = -1;
static uint32_t     last_icon_click_ms = 0u;
static int32_t      last_icon_idx     = -1;

/* Кэш времени RTC (обновляется раз в 250 мс) */
static rtc_time_t   cached_rtc;
static uint32_t     last_rtc_poll_ms = 0u;

static void launch_notepad_empty(void)
{
    app_notepad_launch(NULL);
}

static const desktop_shortcut_t shortcuts[5] = {
    { "Terminal",   RGB(40, 175, 130),  app_terminal_launch },
    { "Explorer",   RGB(240, 172, 54),  app_explorer_launch },
    { "HorizonPad", RGB(86, 156, 250),  launch_notepad_empty },
    { "Calculator", RGB(178, 108, 245), app_calc_launch },
    { "SysMonitor", RGB(236, 88, 108),  app_sysmon_launch }
};

/* Прямоугольники иконок рабочего стола */
static void get_shortcut_rect(int32_t idx, int32_t *rx, int32_t *ry, int32_t *rw, int32_t *rh)
{
    *rx = 22;
    *ry = 22 + idx * 96;
    *rw = 88;
    *rh = 82;
}

static bool pt_in_rect(int32_t px, int32_t py, int32_t x, int32_t y, int32_t w, int32_t h)
{
    return (px >= x && px < x + w && py >= y && py < y + h);
}

void wm_init(void)
{
    memset(windows, 0, sizeof(windows));
    window_count = 0u;
    drag_window = NULL;
    active_mouse_win = NULL;
    start_menu_open = false;
    rtc_read(&cached_rtc);
    last_rtc_poll_ms = timer_get_uptime_ms();
}

wm_window_t *wm_create_window(const char *title, int32_t x, int32_t y,
                              int32_t w, int32_t h, uint32_t accent_color)
{
    wm_window_t *win;
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();

    if (window_count >= WM_MAX_WINDOWS) {
        return NULL;
    }

    win = (wm_window_t *)kcalloc(1u, sizeof(wm_window_t));
    if (win == NULL) {
        return NULL;
    }

    if (w < 180) w = 180;
    if (h < 120) h = 120;
    if (w > scr_w - 20) w = scr_w - 20;
    if (h > scr_h - WM_TASKBAR_HEIGHT - 16) h = scr_h - WM_TASKBAR_HEIGHT - 16;

    if (x < 0) x = (scr_w - w) / 2;
    if (y < 0) y = (scr_h - WM_TASKBAR_HEIGHT - h) / 2;
    if (x + w > scr_w) x = scr_w - w;
    if (y + h > scr_h - WM_TASKBAR_HEIGHT) y = scr_h - WM_TASKBAR_HEIGHT - h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    win->id           = next_win_id++;
    strncpy(win->title, (title != NULL) ? title : "Horizon Window", WM_TITLE_MAX - 1u);
    win->title[WM_TITLE_MAX - 1u] = '\0';
    win->x            = x;
    win->y            = y;
    win->w            = w;
    win->h            = h;
    win->can_maximize = true;
    win->accent_color = (accent_color != 0u) ? accent_color : COLOR_BLUE;

    windows[window_count++] = win;
    start_menu_open = false;
    return win;
}

static int32_t wm_find_index(const wm_window_t *win)
{
    uint32_t i;
    for (i = 0u; i < window_count; i++) {
        if (windows[i] == win) {
            return (int32_t)i;
        }
    }
    return -1;
}

void wm_focus_window(wm_window_t *win)
{
    int32_t idx = wm_find_index(win);
    uint32_t i;

    if (idx < 0) {
        return;
    }
    win->minimized = false;
    if ((uint32_t)idx == window_count - 1u) {
        return;
    }

    for (i = (uint32_t)idx; i + 1u < window_count; i++) {
        windows[i] = windows[i + 1u];
    }
    windows[window_count - 1u] = win;
}

void wm_minimize_window(wm_window_t *win)
{
    if (win != NULL) {
        win->minimized = true;
        if (drag_window == win) {
            drag_window = NULL;
        }
    }
}

void wm_toggle_maximize_window(wm_window_t *win)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();

    if (win == NULL || !win->can_maximize) {
        return;
    }

    if (!win->maximized) {
        win->saved_x = win->x;
        win->saved_y = win->y;
        win->saved_w = win->w;
        win->saved_h = win->h;
        win->x = 0;
        win->y = 0;
        win->w = scr_w;
        win->h = scr_h - WM_TASKBAR_HEIGHT;
        win->maximized = true;
    } else {
        win->x = win->saved_x;
        win->y = win->saved_y;
        win->w = win->saved_w;
        win->h = win->saved_h;
        win->maximized = false;
    }
}

void wm_close_window(wm_window_t *win)
{
    int32_t idx = wm_find_index(win);
    uint32_t i;

    if (idx < 0) {
        return;
    }

    if (drag_window == win) drag_window = NULL;
    if (active_mouse_win == win) active_mouse_win = NULL;

    if (win->on_close != NULL) {
        win->on_close(win);
    }

    for (i = (uint32_t)idx; i + 1u < window_count; i++) {
        windows[i] = windows[i + 1u];
    }
    window_count--;
    windows[window_count] = NULL;

    kfree(win);
}

void wm_set_title(wm_window_t *win, const char *title)
{
    if (win != NULL && title != NULL) {
        strncpy(win->title, title, WM_TITLE_MAX - 1u);
        win->title[WM_TITLE_MAX - 1u] = '\0';
    }
}

void wm_get_client_rect(const wm_window_t *win,
                        int32_t *out_x, int32_t *out_y,
                        int32_t *out_w, int32_t *out_h)
{
    if (win == NULL) return;
    if (out_x) *out_x = win->x + WM_BORDER_SIZE;
    if (out_y) *out_y = win->y + WM_TITLEBAR_HEIGHT;
    if (out_w) *out_w = win->w - WM_BORDER_SIZE * 2;
    if (out_h) *out_h = win->h - WM_TITLEBAR_HEIGHT - WM_BORDER_SIZE;
}

static wm_window_t *wm_top_visible_window(void)
{
    int32_t i;
    for (i = (int32_t)window_count - 1; i >= 0; i--) {
        if (!windows[i]->minimized) {
            return windows[i];
        }
    }
    return NULL;
}

bool wm_is_focused(const wm_window_t *win)
{
    return (win != NULL && win == wm_top_visible_window());
}

/* Отрисовка мини-пиктограммы для ярлыков рабочего стола и меню Пуск */
static void draw_app_icon(int32_t x, int32_t y, int32_t size, int32_t app_idx, uint32_t accent)
{
    gfx_fill_rounded_rect(x, y, size, size, 8, accent);
    gfx_draw_rounded_rect(x, y, size, size, 8, ARGB(90, 255, 255, 255));

    switch (app_idx) {
        case 0: /* Terminal: >_ */
            gfx_fill_rect(x + 6, y + 8, size - 12, size - 16, RGB(14, 22, 32));
            gfx_draw_string(x + 9, y + (size - 16) / 2, ">_", RGB(90, 255, 165), 0u);
            break;
        case 1: /* Explorer: папка */
            gfx_fill_rect(x + 8, y + 10, 14, 5, RGB(255, 235, 150));
            gfx_fill_rounded_rect(x + 7, y + 13, size - 14, size - 21, 3, RGB(255, 220, 110));
            break;
        case 2: /* Horizon Pad: лист с текстом */
            gfx_fill_rect(x + 9, y + 7, size - 18, size - 14, COLOR_WHITE);
            gfx_fill_rect(x + 12, y + 12, size - 24, 2, RGB(70, 120, 220));
            gfx_fill_rect(x + 12, y + 17, size - 24, 2, RGB(140, 155, 180));
            gfx_fill_rect(x + 12, y + 22, size - 28, 2, RGB(140, 155, 180));
            break;
        case 3: /* Calculator: экран + сетка кнопок */
            gfx_fill_rect(x + 9, y + 8, size - 18, 8, RGB(215, 245, 225));
            gfx_fill_rect(x + 9, y + 19, 7, 6, COLOR_WHITE);
            gfx_fill_rect(x + 19, y + 19, 7, 6, COLOR_WHITE);
            gfx_fill_rect(x + 9, y + 28, 7, 6, COLOR_WHITE);
            gfx_fill_rect(x + 19, y + 28, 7, 6, RGB(255, 196, 80));
            break;
        case 4: /* System Monitor: пульс-график */
            gfx_fill_rect(x + 7, y + 9, size - 14, size - 18, RGB(22, 24, 38));
            gfx_draw_line(x + 9, y + size / 2 + 3, x + 15, y + size / 2 - 6, RGB(100, 245, 160));
            gfx_draw_line(x + 15, y + size / 2 - 6, x + 20, y + size / 2 + 6, RGB(100, 245, 160));
            gfx_draw_line(x + 20, y + size / 2 + 6, x + size - 9, y + size / 2 - 2, RGB(100, 245, 160));
            break;
        default:
            break;
    }
}

static void draw_desktop_background(void)
{
    int32_t w = (int32_t)gfx_get_width();
    int32_t h = (int32_t)gfx_get_height();
    int32_t i;

    /* Двухступенчатый северный градиент Aurora */
    gfx_fill_gradient_v(0, 0, w, h / 2, WM_COL_BG_TOP, WM_COL_BG_MID);
    gfx_fill_gradient_v(0, h / 2, w, h - h / 2, WM_COL_BG_MID, WM_COL_BG_BOT);

    /* Полупрозрачное северное сияние и декоративный логотип справа */
    gfx_fill_rounded_rect_alpha(w - 340, 48, 300, 120, 16, ARGB(36, 48, 220, 210));
    gfx_fill_rounded_rect_alpha(w - 290, 96, 260, 110, 16, ARGB(28, 120, 140, 255));

    gfx_draw_string(w - 280, 68, "HorizonOS v1.0", ARGB(210, 225, 240, 255), 0u);
    gfx_draw_string(w - 280, 88, "\"Aurora\" x86 Kernel", ARGB(160, 140, 220, 255), 0u);
    gfx_draw_string(w - 280, 112, "32-bit Protected Mode", ARGB(140, 180, 210, 240), 0u);

    /* Иконки на рабочем столе */
    for (i = 0; i < 5; i++) {
        int32_t rx, ry, rw, rh;
        int32_t lbl_w;
        get_shortcut_rect(i, &rx, &ry, &rw, &rh);
        if (ry + rh > h - WM_TASKBAR_HEIGHT - 4) continue;

        if (selected_shortcut == i) {
            gfx_fill_rounded_rect_alpha(rx, ry, rw, rh, 8, ARGB(90, 80, 150, 255));
            gfx_draw_rounded_rect(rx, ry, rw, rh, 8, ARGB(190, 140, 195, 255));
        }

        draw_app_icon(rx + (rw - 42) / 2, ry + 8, 42, i, shortcuts[i].color);

        lbl_w = gfx_measure_string(shortcuts[i].label);
        gfx_draw_string(rx + (rw - lbl_w) / 2 + 1, ry + 57,
                        shortcuts[i].label, ARGB(180, 0, 0, 0), 0u);
        gfx_draw_string(rx + (rw - lbl_w) / 2, ry + 56,
                        shortcuts[i].label, COLOR_WHITE, 0u);
    }
}

static void draw_window(wm_window_t *win, bool focused)
{
    int32_t cx, cy, cw, ch;
    int32_t btn_y = win->y + 5;
    int32_t btn_close_x = win->x + win->w - 24;
    int32_t btn_max_x   = win->x + win->w - 48;
    int32_t btn_min_x   = win->x + win->w - 72;
    uint32_t border_col = focused ? WM_COL_WIN_BORDER_HI : WM_COL_WIN_BORDER;

    if (win->minimized) {
        return;
    }

    /* Тень окна */
    if (!win->maximized) {
        gfx_fill_rect_alpha(win->x + 5, win->y + 6, win->w, win->h, ARGB(95, 0, 0, 0));
    }

    /* Фон и рамка окна */
    gfx_fill_rect(win->x, win->y, win->w, win->h, WM_COL_WIN_BG);
    gfx_draw_rect(win->x, win->y, win->w, win->h, border_col);

    /* Заголовок с градиентом */
    if (focused) {
        gfx_fill_gradient_h(win->x + 1, win->y + 1, win->w - 2,
                            WM_TITLEBAR_HEIGHT - 1,
                            WM_COL_TITLE_ACT_L, WM_COL_TITLE_ACT_R);
    } else {
        gfx_fill_rect(win->x + 1, win->y + 1, win->w - 2,
                      WM_TITLEBAR_HEIGHT - 1, WM_COL_TITLE_INACT);
    }

    /* Цветной индикатор-акцент слева и заголовок */
    gfx_fill_rect(win->x + 8, win->y + 7, 5, 14, win->accent_color);
    gfx_set_clip(win->x + 18, win->y + 4, win->w - 100, WM_TITLEBAR_HEIGHT - 6);
    gfx_draw_string(win->x + 18, win->y + 6, win->title,
                    focused ? COLOR_WHITE : COLOR_GRAY, 0u);
    gfx_reset_clip();

    /* Кнопки управления [_], [□], [X] */
    gfx_fill_rounded_rect(btn_min_x, btn_y, 20, 18, 3, RGB(54, 68, 96));
    gfx_draw_string(btn_min_x + 6, btn_y + 1, "_", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(btn_max_x, btn_y, 20, 18, 3, RGB(54, 68, 96));
    gfx_draw_glyph(btn_max_x + 6, btn_y + 1, 0xFDu, COLOR_WHITE, 0u);

    gfx_fill_rounded_rect(btn_close_x, btn_y, 20, 18, 3, RGB(205, 64, 76));
    gfx_draw_string(btn_close_x + 6, btn_y + 1, "X", COLOR_WHITE, 0u);

    /* Клиентская область приложения с отсечением по границам окна */
    wm_get_client_rect(win, &cx, &cy, &cw, &ch);
    if (cw > 0 && ch > 0 && win->on_paint != NULL) {
        gfx_set_clip(cx, cy, cw, ch);
        win->on_paint(win, cx, cy, cw, ch);
        gfx_reset_clip();
    }
}

static void get_start_menu_rect(int32_t *mx, int32_t *my, int32_t *mw, int32_t *mh)
{
    int32_t h = (int32_t)gfx_get_height();
    *mw = 236;
    *mh = 304;
    *mx = 8;
    *my = h - WM_TASKBAR_HEIGHT - *mh - 6;
}

static void draw_start_menu(void)
{
    int32_t mx, my, mw, mh;
    int32_t i;

    if (!start_menu_open) return;

    get_start_menu_rect(&mx, &my, &mw, &mh);

    gfx_fill_rect_alpha(mx + 4, my + 4, mw, mh, ARGB(110, 0, 0, 0));
    gfx_fill_rounded_rect_alpha(mx, my, mw, mh, 8, ARGB(238, 20, 27, 44));
    gfx_draw_rounded_rect(mx, my, mw, mh, 8, RGB(88, 146, 238));

    /* Шапка меню */
    gfx_fill_gradient_h(mx + 2, my + 2, mw - 4, 34,
                        RGB(32, 76, 152), RGB(36, 128, 168));
    gfx_draw_string(mx + 14, my + 11, "HorizonOS Aurora", COLOR_WHITE, 0u);

    /* 5 приложений */
    for (i = 0; i < 5; i++) {
        int32_t iy = my + 44 + i * 36;
        if (pt_in_rect(mouse_get_x(), mouse_get_y(), mx + 8, iy, mw - 16, 32)) {
            gfx_fill_rounded_rect(mx + 8, iy, mw - 16, 32, 5, RGB(46, 72, 120));
        }
        draw_app_icon(mx + 14, iy + 3, 26, i, shortcuts[i].color);
        gfx_draw_string(mx + 48, iy + 8, shortcuts[i].label, COLOR_WHITE, 0u);
    }

    gfx_fill_rect(mx + 12, my + 228, mw - 24, 1, RGB(60, 74, 102));

    /* Перезагрузка и Выключение */
    {
        int32_t ry = my + 236;
        int32_t sy = my + 268;
        if (pt_in_rect(mouse_get_x(), mouse_get_y(), mx + 8, ry, mw - 16, 28)) {
            gfx_fill_rounded_rect(mx + 8, ry, mw - 16, 28, 5, RGB(70, 86, 120));
        }
        gfx_draw_string(mx + 18, ry + 6, "[R] Перезагрузка", RGB(255, 214, 110), 0u);

        if (pt_in_rect(mouse_get_x(), mouse_get_y(), mx + 8, sy, mw - 16, 28)) {
            gfx_fill_rounded_rect(mx + 8, sy, mw - 16, 28, 5, RGB(145, 45, 58));
        }
        gfx_draw_string(mx + 18, sy + 6, "[P] Выключение", RGB(255, 165, 165), 0u);
    }
}

static void draw_taskbar(void)
{
    int32_t w = (int32_t)gfx_get_width();
    int32_t h = (int32_t)gfx_get_height();
    int32_t ty = h - WM_TASKBAR_HEIGHT;
    int32_t task_x = 122;
    int32_t right_zone_x = w - 196;
    uint32_t i;
    char time_buf[16];
    const char *layout_str;

    /* Полупрозрачная стеклянная панель задач */
    gfx_fill_rect_alpha(0, ty, w, WM_TASKBAR_HEIGHT, ARGB(220, 14, 20, 34));
    gfx_fill_rect(0, ty, w, 1, RGB(78, 122, 195));

    /* Кнопка "Horizon" (Пуск) */
    gfx_fill_rounded_rect(6, ty + 5, 108, 28, 6,
                          start_menu_open ? RGB(58, 132, 245) : RGB(36, 86, 178));
    gfx_draw_rounded_rect(6, ty + 5, 108, 28, 6, RGB(115, 175, 255));
    gfx_draw_glyph(14, ty + 11, 0x0Fu, RGB(140, 245, 255), 0u);
    gfx_draw_string(28, ty + 11, "Horizon", COLOR_WHITE, 0u);

    /* Список открытых окон */
    if (window_count > 0u) {
        int32_t avail_w = right_zone_x - task_x - 8;
        int32_t btn_w = avail_w / (int32_t)window_count;
        wm_window_t *focused = wm_top_visible_window();

        if (btn_w > 165) btn_w = 165;
        if (btn_w < 64)  btn_w = 64;

        for (i = 0u; i < window_count; i++) {
            int32_t bx = task_x + (int32_t)i * (btn_w + 4);
            bool is_act = (windows[i] == focused);
            uint32_t bg = is_act ? RGB(48, 86, 152)
                                 : (windows[i]->minimized ? RGB(26, 32, 46)
                                                          : RGB(35, 44, 66));
            if (bx + btn_w > right_zone_x) break;

            gfx_fill_rounded_rect(bx, ty + 6, btn_w, 26, 4, bg);
            gfx_draw_rounded_rect(bx, ty + 6, btn_w, 26, 4,
                                  is_act ? RGB(102, 168, 255) : RGB(56, 70, 96));
            gfx_fill_rect(bx + 5, ty + 11, 4, 16, windows[i]->accent_color);

            gfx_set_clip(bx + 13, ty + 10, btn_w - 18, 18);
            gfx_draw_string(bx + 13, ty + 11, windows[i]->title,
                            windows[i]->minimized ? COLOR_GRAY : COLOR_WHITE, 0u);
            gfx_reset_clip();
        }
    }

    /* Индикатор раскладки клавиатуры [EN] / [RU] */
    layout_str = (keyboard_get_layout() == KBD_LAYOUT_RU) ? "RU" : "EN";
    gfx_fill_rounded_rect(w - 190, ty + 6, 36, 26, 4, RGB(34, 48, 76));
    gfx_draw_rounded_rect(w - 190, ty + 6, 36, 26, 4, RGB(82, 118, 178));
    gfx_draw_string(w - 180, ty + 11, layout_str, COLOR_CYAN, 0u);

    /* Живые часы из CMOS RTC */
    rtc_format_time(&cached_rtc, time_buf, sizeof(time_buf));
    gfx_fill_rounded_rect(w - 146, ty + 6, 138, 26, 4, RGB(24, 32, 50));
    gfx_draw_string(w - 138, ty + 11, time_buf, COLOR_WHITE, 0u);

    {
        char date_short[8];
        ksnprintf(date_short, sizeof(date_short), "%02u.%02u",
                  cached_rtc.day, cached_rtc.month);
        gfx_draw_string(w - 64, ty + 11, date_short, COLOR_GRAY, 0u);
    }
}

/* Кастомный пиксельный курсор мыши (12x18 стрелка с обводкой) */
static void draw_mouse_cursor(int32_t mx, int32_t my)
{
    static const char *cursor_shape[18] = {
        "X...........",
        "XX..........",
        "XOX.........",
        "XOOX........",
        "XOOOX.......",
        "XOOOOX......",
        "XOOOOOX.....",
        "XOOOOOOX....",
        "XOOOOOOOX...",
        "XOOOOOOOOX..",
        "XOOOOOXXXXX.",
        "XOOXOOX.....",
        "XOX.XOOX....",
        "XX..XOOX....",
        "X....XOOX...",
        ".....XOOX...",
        "......XX....",
        "............"
    };
    int32_t r, c;

    for (r = 0; r < 18; r++) {
        for (c = 0; c < 12; c++) {
            char p = cursor_shape[r][c];
            if (p == 'X') {
                gfx_put_pixel_alpha(mx + c + 2, my + r + 2, ARGB(90, 0, 0, 0));
                gfx_put_pixel(mx + c, my + r, RGB(14, 18, 28));
            } else if (p == 'O') {
                gfx_put_pixel_alpha(mx + c + 2, my + r + 2, ARGB(90, 0, 0, 0));
                gfx_put_pixel(mx + c, my + r, COLOR_WHITE);
            }
        }
    }
}

static wm_window_t *wm_window_at(int32_t px, int32_t py)
{
    int32_t i;
    for (i = (int32_t)window_count - 1; i >= 0; i--) {
        wm_window_t *win = windows[i];
        if (!win->minimized && pt_in_rect(px, py, win->x, win->y, win->w, win->h)) {
            return win;
        }
    }
    return NULL;
}

static void handle_left_mouse_down(int32_t mx, int32_t my)
{
    int32_t w = (int32_t)gfx_get_width();
    int32_t h = (int32_t)gfx_get_height();
    int32_t ty = h - WM_TASKBAR_HEIGHT;

    /* 1. Клик по открытому меню "Horizon" */
    if (start_menu_open) {
        int32_t sx, sy, sw, sh;
        int32_t i;
        get_start_menu_rect(&sx, &sy, &sw, &sh);
        if (pt_in_rect(mx, my, sx, sy, sw, sh)) {
            for (i = 0; i < 5; i++) {
                if (pt_in_rect(mx, my, sx + 8, sy + 44 + i * 36, sw - 16, 32)) {
                    start_menu_open = false;
                    shortcuts[i].launch();
                    return;
                }
            }
            if (pt_in_rect(mx, my, sx + 8, sy + 236, sw - 16, 28)) {
                start_menu_open = false;
                system_reboot();
                return;
            }
            if (pt_in_rect(mx, my, sx + 8, sy + 268, sw - 16, 28)) {
                start_menu_open = false;
                system_shutdown();
                return;
            }
            return;
        }
        /* Клик вне меню — закрываем (кроме кнопки Horizon, обработаем ниже) */
        if (!pt_in_rect(mx, my, 6, ty + 5, 108, 28)) {
            start_menu_open = false;
        }
    }

    /* 2. Клик по панели задач */
    if (my >= ty) {
        if (pt_in_rect(mx, my, 6, ty + 5, 108, 28)) {
            start_menu_open = !start_menu_open;
            return;
        }
        /* Кнопка раскладки EN / RU */
        if (pt_in_rect(mx, my, w - 190, ty + 6, 36, 26)) {
            keyboard_toggle_layout();
            return;
        }
        /* Кнопки окон на панели задач */
        if (window_count > 0u) {
            int32_t task_x = 122;
            int32_t right_zone_x = w - 196;
            int32_t avail_w = right_zone_x - task_x - 8;
            int32_t btn_w = avail_w / (int32_t)window_count;
            uint32_t i;
            if (btn_w > 165) btn_w = 165;
            if (btn_w < 64)  btn_w = 64;

            for (i = 0u; i < window_count; i++) {
                int32_t bx = task_x + (int32_t)i * (btn_w + 4);
                if (bx + btn_w > right_zone_x) break;
                if (pt_in_rect(mx, my, bx, ty + 6, btn_w, 26)) {
                    wm_window_t *target = windows[i];
                    if (target == wm_top_visible_window() && !target->minimized) {
                        wm_minimize_window(target);
                    } else {
                        wm_focus_window(target);
                    }
                    return;
                }
            }
        }
        return;
    }

    /* 3. Клик по окну (сверху вниз по Z-order) */
    {
        wm_window_t *hit = wm_window_at(mx, my);
        if (hit != NULL) {
            int32_t btn_y = hit->y + 5;
            int32_t btn_close_x = hit->x + hit->w - 24;
            int32_t btn_max_x   = hit->x + hit->w - 48;
            int32_t btn_min_x   = hit->x + hit->w - 72;

            wm_focus_window(hit);

            /* Кнопки заголовка */
            if (my >= hit->y && my < hit->y + WM_TITLEBAR_HEIGHT) {
                if (pt_in_rect(mx, my, btn_close_x, btn_y, 20, 18)) {
                    wm_close_window(hit);
                    return;
                }
                if (pt_in_rect(mx, my, btn_max_x, btn_y, 20, 18)) {
                    wm_toggle_maximize_window(hit);
                    return;
                }
                if (pt_in_rect(mx, my, btn_min_x, btn_y, 20, 18)) {
                    wm_minimize_window(hit);
                    return;
                }
                /* Начало перетаскивания (Drag-and-Drop) */
                if (!hit->maximized) {
                    drag_window   = hit;
                    drag_offset_x = mx - hit->x;
                    drag_offset_y = my - hit->y;
                }
                return;
            }

            /* Передаём клик внутрь клиентской области окна */
            {
                int32_t cx, cy, cw, ch;
                wm_get_client_rect(hit, &cx, &cy, &cw, &ch);
                if (pt_in_rect(mx, my, cx, cy, cw, ch)) {
                    active_mouse_win = hit;
                    if (hit->on_mouse_down != NULL) {
                        hit->on_mouse_down(hit, mx - cx, my - cy, WM_MOUSE_LEFT);
                    }
                }
            }
            return;
        }
    }

    /* 4. Клик по иконкам на рабочем столе (двойной клик открывает приложение) */
    {
        int32_t i;
        uint32_t now_ms = timer_get_uptime_ms();
        selected_shortcut = -1;
        for (i = 0; i < 5; i++) {
            int32_t rx, ry, rw, rh;
            get_shortcut_rect(i, &rx, &ry, &rw, &rh);
            if (pt_in_rect(mx, my, rx, ry, rw, rh)) {
                selected_shortcut = i;
                if (last_icon_idx == i && (now_ms - last_icon_click_ms) < 480u) {
                    last_icon_idx = -1;
                    shortcuts[i].launch();
                } else {
                    last_icon_idx = i;
                    last_icon_click_ms = now_ms;
                }
                return;
            }
        }
    }
}

static void handle_mouse_input(const mouse_state_t *ms)
{
    int32_t scr_w = (int32_t)gfx_get_width();
    int32_t scr_h = (int32_t)gfx_get_height();

    /* Перетаскивание окна */
    if (drag_window != NULL) {
        if (ms->left_btn) {
            int32_t nx = ms->x - drag_offset_x;
            int32_t ny = ms->y - drag_offset_y;
            if (nx < -drag_window->w + 60) nx = -drag_window->w + 60;
            if (nx > scr_w - 60) nx = scr_w - 60;
            if (ny < 0) ny = 0;
            if (ny > scr_h - WM_TASKBAR_HEIGHT - WM_TITLEBAR_HEIGHT) {
                ny = scr_h - WM_TASKBAR_HEIGHT - WM_TITLEBAR_HEIGHT;
            }
            drag_window->x = nx;
            drag_window->y = ny;
        } else {
            drag_window = NULL;
        }
    }

    /* Нажатия и отпускания кнопок мыши */
    if (ms->left_btn && !prev_left_btn) {
        handle_left_mouse_down(ms->x, ms->y);
    } else if (!ms->left_btn && prev_left_btn) {
        if (active_mouse_win != NULL) {
            int32_t cx, cy, cw, ch;
            wm_get_client_rect(active_mouse_win, &cx, &cy, &cw, &ch);
            if (active_mouse_win->on_mouse_up != NULL) {
                active_mouse_win->on_mouse_up(active_mouse_win,
                                                ms->x - cx, ms->y - cy, WM_MOUSE_LEFT);
            }
            active_mouse_win = NULL;
        }
    }

    /* Правая кнопка */
    if (ms->right_btn && !prev_right_btn) {
        wm_window_t *hit = wm_window_at(ms->x, ms->y);
        if (hit != NULL) {
            int32_t cx, cy, cw, ch;
            wm_focus_window(hit);
            wm_get_client_rect(hit, &cx, &cy, &cw, &ch);
            if (pt_in_rect(ms->x, ms->y, cx, cy, cw, ch) && hit->on_mouse_down != NULL) {
                hit->on_mouse_down(hit, ms->x - cx, ms->y - cy, WM_MOUSE_RIGHT);
            }
        }
    }

    /* Средняя кнопка */
    if (ms->middle_btn && !prev_mid_btn) {
        wm_window_t *hit = wm_window_at(ms->x, ms->y);
        if (hit != NULL) {
            int32_t cx, cy, cw, ch;
            wm_focus_window(hit);
            wm_get_client_rect(hit, &cx, &cy, &cw, &ch);
            if (pt_in_rect(ms->x, ms->y, cx, cy, cw, ch) && hit->on_mouse_down != NULL) {
                hit->on_mouse_down(hit, ms->x - cx, ms->y - cy, WM_MOUSE_MIDDLE);
            }
        }
    }

    /* Движение внутри активного/наведённого окна */
    if (ms->x != prev_mouse_x || ms->y != prev_mouse_y) {
        wm_window_t *target = (active_mouse_win != NULL) ? active_mouse_win
                                                         : wm_window_at(ms->x, ms->y);
        if (target != NULL && target->on_mouse_move != NULL) {
            int32_t cx, cy, cw, ch;
            wm_get_client_rect(target, &cx, &cy, &cw, &ch);
            if (active_mouse_win != NULL || pt_in_rect(ms->x, ms->y, cx, cy, cw, ch)) {
                target->on_mouse_move(target, ms->x - cx, ms->y - cy);
            }
        }
    }

    /* Колесо прокрутки */
    if (ms->scroll_delta != 0) {
        wm_window_t *hit = wm_window_at(ms->x, ms->y);
        if (hit != NULL && hit->on_scroll != NULL) {
            hit->on_scroll(hit, ms->scroll_delta);
        }
    }

    prev_left_btn  = ms->left_btn;
    prev_right_btn = ms->right_btn;
    prev_mid_btn   = ms->middle_btn;
    prev_mouse_x   = ms->x;
    prev_mouse_y   = ms->y;
}

static void handle_keyboard_input(void)
{
    key_event_t ev;
    while (keyboard_poll_event(&ev)) {
        wm_window_t *focused;
        if (!ev.pressed) {
            continue;
        }
        /* Ctrl+Esc открывает/закрывает меню Horizon */
        if (ev.ctrl && ev.code == KEY_ESCAPE) {
            start_menu_open = !start_menu_open;
            continue;
        }
        /* Alt+F4 закрывает активное окно */
        if (ev.alt && ev.code == KEY_F4) {
            focused = wm_top_visible_window();
            if (focused != NULL) {
                wm_close_window(focused);
            }
            continue;
        }
        focused = wm_top_visible_window();
        if (focused != NULL && focused->on_key != NULL) {
            focused->on_key(focused, &ev);
        }
    }
}

void wm_step(void)
{
    mouse_state_t ms;
    uint32_t now_ms = timer_get_uptime_ms();
    uint32_t i;
    wm_window_t *top;

    if (!gfx_is_initialized()) {
        return;
    }

    mouse_get_state(&ms);
    handle_mouse_input(&ms);
    handle_keyboard_input();

    if ((uint32_t)(now_ms - last_rtc_poll_ms) >= 500u) {
        rtc_read(&cached_rtc);
        last_rtc_poll_ms = now_ms;
    }

    /* Запрещаем вытеснение на время перерисовки кадра, чтобы фоновые потоки
     * не вмешивались в состояние окон. */
    task_preempt_disable();

    draw_desktop_background();

    top = wm_top_visible_window();
    for (i = 0u; i < window_count; i++) {
        draw_window(windows[i], windows[i] == top);
    }

    draw_start_menu();
    draw_taskbar();
    draw_mouse_cursor(ms.x, ms.y);

    gfx_flip();

    task_preempt_enable();
}
