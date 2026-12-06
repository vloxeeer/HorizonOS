/*
 * HorizonOS v1.0 "Aurora"
 * gui/app_sysmon.c — Системный монитор (CPU график, PMM/Heap память, процессы)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "kheap.h"
#include "pmm.h"
#include "task.h"
#include "timer.h"
#include "string.h"

#define SYSMON_SAMPLES 60u
#define SYSMON_MAX_TASKS 24u

typedef struct {
    uint8_t     cpu_history[SYSMON_SAMPLES];
    uint32_t    last_sample_ms;
    task_info_t tasks[SYSMON_MAX_TASKS];
    uint32_t    task_count;
    int32_t     selected_row;
    char        status[64];
} sysmon_state_t;

static void sysmon_poll(sysmon_state_t *st)
{
    uint32_t now = timer_get_uptime_ms();
    if ((uint32_t)(now - st->last_sample_ms) >= 300u) {
        uint32_t i;
        for (i = 1u; i < SYSMON_SAMPLES; i++) {
            st->cpu_history[i - 1u] = st->cpu_history[i];
        }
        st->cpu_history[SYSMON_SAMPLES - 1u] = (uint8_t)task_get_cpu_usage();
        st->task_count = task_list_snapshot(st->tasks, SYSMON_MAX_TASKS);
        if (st->selected_row >= (int32_t)st->task_count) {
            st->selected_row = (st->task_count > 0u) ? ((int32_t)st->task_count - 1) : -1;
        }
        st->last_sample_ms = now;
    }
}

static const char *mon_state_name(task_state_t s)
{
    switch (s) {
        case TASK_READY:      return "READY";
        case TASK_RUNNING:    return "RUN";
        case TASK_SLEEPING:   return "SLEEP";
        case TASK_TERMINATED: return "EXIT";
        default:              return "?";
    }
}

static void draw_progress_bar(int32_t x, int32_t y, int32_t w, int32_t h,
                              uint32_t used, uint32_t total, uint32_t fill_col)
{
    int32_t fill_w = 0;
    gfx_fill_rounded_rect(x, y, w, h, 4, RGB(16, 20, 32));
    gfx_draw_rounded_rect(x, y, w, h, 4, RGB(58, 74, 108));
    if (total > 0u) {
        uint32_t u = used;
        uint32_t t = total;
        if (t > 65536u) {
            u >>= 12;
            t >>= 12;
        }
        if (t > 0u) {
            fill_w = (int32_t)(((uint32_t)(w - 4) * u) / t);
        }
        if (fill_w > w - 4) fill_w = w - 4;
        if (fill_w > 0) {
            gfx_fill_rounded_rect(x + 2, y + 2, fill_w, h - 4, 3, fill_col);
        }
    }
}

static void sysmon_on_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    sysmon_state_t *st = (sysmon_state_t *)win->user_data;
    int32_t gx = cx + 12, gy = cy + 32, gw = cw - 24, gh = 92;
    uint32_t pmm_total, pmm_used;
    kheap_stats_t hs;
    uint32_t i;
    char buf[96];

    sysmon_poll(st);
    gfx_fill_rect(cx, cy, cw, ch, RGB(20, 24, 36));

    /* Заголовок и график CPU */
    ksnprintf(buf, sizeof(buf), "CPU Usage: %u%%   |   Uptime: %u s   |   Tasks: %u",
              task_get_cpu_usage(), timer_get_uptime_sec(), st->task_count);
    gfx_draw_string(cx + 12, cy + 10, buf, COLOR_CYAN, 0u);

    gfx_fill_rounded_rect(gx, gy, gw, gh, 6, RGB(12, 16, 26));
    gfx_draw_rounded_rect(gx, gy, gw, gh, 6, RGB(54, 70, 102));

    /* Сетка графика */
    for (i = 1u; i < 4u; i++) {
        int32_t ly = gy + (gh * (int32_t)i) / 4;
        gfx_fill_rect(gx + 2, ly, gw - 4, 1, RGB(28, 36, 54));
    }
    for (i = 1u; i < SYSMON_SAMPLES; i++) {
        int32_t x0 = gx + 4 + ((int32_t)(i - 1u) * (gw - 8)) / (int32_t)(SYSMON_SAMPLES - 1u);
        int32_t x1 = gx + 4 + ((int32_t)i * (gw - 8)) / (int32_t)(SYSMON_SAMPLES - 1u);
        int32_t y0 = gy + gh - 4 - ((int32_t)st->cpu_history[i - 1u] * (gh - 10)) / 100;
        int32_t y1 = gy + gh - 4 - ((int32_t)st->cpu_history[i] * (gh - 10)) / 100;
        gfx_draw_line(x0, y0, x1, y1, RGB(88, 242, 162));
    }

    /* Полосы физической ОЗУ (PMM) и кучи ядра (kheap) */
    pmm_total = pmm_get_total_memory();
    pmm_used  = pmm_get_used_memory();
    kheap_get_stats(&hs);

    ksnprintf(buf, sizeof(buf), "Physical RAM: %u MB / %u MB",
              pmm_used / (1024u * 1024u), pmm_total / (1024u * 1024u));
    gfx_draw_string(cx + 12, cy + 134, buf, COLOR_WHITE, 0u);
    draw_progress_bar(cx + 12, cy + 152, cw / 2 - 20, 16,
                      pmm_used, pmm_total, RGB(64, 152, 250));

    ksnprintf(buf, sizeof(buf), "Kernel Heap: %u KB / %u KB",
              hs.used_size / 1024u, hs.total_size / 1024u);
    gfx_draw_string(cx + cw / 2 + 6, cy + 134, buf, COLOR_WHITE, 0u);
    draw_progress_bar(cx + cw / 2 + 6, cy + 152, cw / 2 - 18, 16,
                      hs.used_size, hs.total_size, RGB(180, 118, 248));

    /* Таблица процессов */
    {
        int32_t tbl_y = cy + 180;
        int32_t tbl_h = ch - 180 - 38;
        gfx_fill_rect(cx + 12, tbl_y, cw - 24, 22, RGB(34, 44, 68));
        gfx_draw_string(cx + 20, tbl_y + 3, "PID   NAME                 STATE   TICKS",
                        COLOR_YELLOW, 0u);

        gfx_fill_rect(cx + 12, tbl_y + 22, cw - 24, tbl_h - 22, RGB(14, 18, 28));
        gfx_set_clip(cx + 12, tbl_y + 22, cw - 24, tbl_h - 22);
        for (i = 0u; i < st->task_count; i++) {
            int32_t ry = tbl_y + 24 + (int32_t)i * 20;
            if (ry > tbl_y + tbl_h) break;
            if ((int32_t)i == st->selected_row) {
                gfx_fill_rect(cx + 14, ry, cw - 28, 19, RGB(46, 78, 138));
            }
            ksnprintf(buf, sizeof(buf), "%3u   %-20s %-6s  %u",
                      st->tasks[i].id, st->tasks[i].name,
                      mon_state_name(st->tasks[i].state), st->tasks[i].cpu_ticks);
            gfx_draw_string(cx + 20, ry + 2, buf,
                            st->tasks[i].can_kill ? COLOR_WHITE : COLOR_CYAN, 0u);
        }
        gfx_set_clip(cx, cy, cw, ch);
    }

    /* Нижняя панель с кнопкой завершения процесса */
    gfx_draw_string(cx + 12, cy + ch - 26, st->status, COLOR_GRAY, 0u);
    gfx_fill_rounded_rect(cx + cw - 116, cy + ch - 30, 104, 24, 5, RGB(192, 58, 70));
    gfx_draw_string(cx + cw - 102, cy + ch - 26, "End Task", COLOR_WHITE, 0u);
}

static void sysmon_on_mouse_down(wm_window_t *win, int32_t lx, int32_t ly, uint8_t btn)
{
    sysmon_state_t *st = (sysmon_state_t *)win->user_data;
    int32_t cx, cy, cw, ch;

    if (btn != WM_MOUSE_LEFT) return;
    wm_get_client_rect(win, &cx, &cy, &cw, &ch);

    /* Кнопка End Task */
    if (lx >= cw - 116 && lx < cw - 12 && ly >= ch - 30 && ly < ch - 6) {
        if (st->selected_row >= 0 && st->selected_row < (int32_t)st->task_count) {
            uint32_t pid = st->tasks[st->selected_row].id;
            if (task_kill(pid)) {
                ksnprintf(st->status, sizeof(st->status), "Killed PID %u", pid);
                st->last_sample_ms = 0u;
            } else {
                strcpy(st->status, "Cannot kill protected kernel task");
            }
        }
        return;
    }

    /* Выбор строки таблицы процессов */
    if (ly >= 202 && ly < ch - 38 && lx >= 12 && lx < cw - 12) {
        int32_t idx = (ly - 204) / 20;
        if (idx >= 0 && idx < (int32_t)st->task_count) {
            st->selected_row = idx;
        }
    }
}

static void sysmon_on_close(wm_window_t *win)
{
    kfree(win->user_data);
}

void app_sysmon_launch(void)
{
    wm_window_t *win = wm_create_window("System Monitor", 290, 90, 520, 410,
                                        RGB(236, 88, 108));
    sysmon_state_t *st;

    if (win == NULL) return;
    st = (sysmon_state_t *)kcalloc(1u, sizeof(sysmon_state_t));
    if (st == NULL) {
        wm_close_window(win);
        return;
    }

    st->selected_row = -1;
    strcpy(st->status, "Live sampling: 300 ms");
    st->task_count = task_list_snapshot(st->tasks, SYSMON_MAX_TASKS);

    win->user_data     = st;
    win->on_paint      = sysmon_on_paint;
    win->on_mouse_down = sysmon_on_mouse_down;
    win->on_close      = sysmon_on_close;
    wm_focus_window(win);
}
