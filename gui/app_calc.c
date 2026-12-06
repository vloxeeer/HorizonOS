/*
 * HorizonOS v1.0 "Aurora"
 * gui/app_calc.c — Калькулятор Horizon Calc (фиксированная точка без FPU)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "kheap.h"
#include "string.h"

#define CALC_SCALE 10000ll  /* 4 десятичных знака после запятой */

typedef struct {
    char     display[32];
    char     expr_line[48];
    int64_t  acc;
    char     pending_op;
    bool     new_entry;
    bool     error;
} calc_state_t;

static const char *calc_buttons[5][4] = {
    { "C",  "CE", "BS", "/" },
    { "7",  "8",  "9",  "*" },
    { "4",  "5",  "6",  "-" },
    { "1",  "2",  "3",  "+" },
    { "+/-","0",  ".",  "=" }
};

/* 64-битное беззнаковое деление с остатком без зависимостей от libgcc */
static uint64_t u64_divmod(uint64_t n, uint64_t d, uint64_t *out_rem)
{
    uint64_t q = 0u;
    uint64_t r = 0u;
    int i;
    for (i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1ull);
        if (r >= d) {
            r -= d;
            q |= (1ull << i);
        }
    }
    if (out_rem != NULL) {
        *out_rem = r;
    }
    return q;
}

static int64_t i64_div(int64_t a, int64_t b)
{
    bool neg = ((a < 0) != (b < 0));
    uint64_t ua = (a < 0) ? (uint64_t)(-a) : (uint64_t)a;
    uint64_t ub = (b < 0) ? (uint64_t)(-b) : (uint64_t)b;
    uint64_t q = u64_divmod(ua, ub, NULL);
    return neg ? -(int64_t)q : (int64_t)q;
}

static int64_t calc_parse_display(const char *s)
{
    bool neg = false;
    int64_t whole = 0;
    int64_t frac = 0;
    int64_t frac_div = 1;
    bool in_frac = false;

    if (*s == '-') {
        neg = true;
        s++;
    }
    while (*s != '\0') {
        if (*s == '.') {
            in_frac = true;
        } else if (*s >= '0' && *s <= '9') {
            if (!in_frac) {
                whole = whole * 10 + (*s - '0');
            } else if (frac_div < CALC_SCALE) {
                frac = frac * 10 + (*s - '0');
                frac_div *= 10;
            }
        }
        s++;
    }

    while (frac_div < CALC_SCALE) {
        frac *= 10;
        frac_div *= 10;
    }

    {
        int64_t val = whole * CALC_SCALE + frac;
        return neg ? -val : val;
    }
}

static void calc_format_value(int64_t val, char *out, size_t size)
{
    bool neg = false;
    uint64_t abs_v;
    uint64_t whole;
    uint64_t rem = 0u;
    uint32_t frac;
    char frac_buf[8];
    int len;

    if (val < 0) {
        neg = true;
        abs_v = (uint64_t)(-val);
    } else {
        abs_v = (uint64_t)val;
    }

    whole = u64_divmod(abs_v, (uint64_t)CALC_SCALE, &rem);
    frac  = (uint32_t)rem;

    if (frac == 0u) {
        ksnprintf(out, size, "%s%u", neg ? "-" : "", (uint32_t)whole);
        return;
    }

    ksnprintf(frac_buf, sizeof(frac_buf), "%04u", frac);
    len = 3;
    while (len > 0 && frac_buf[len] == '0') {
        frac_buf[len--] = '\0';
    }
    ksnprintf(out, size, "%s%u.%s", neg ? "-" : "", (uint32_t)whole, frac_buf);
}

static void calc_apply_pending(calc_state_t *st)
{
    int64_t rhs = calc_parse_display(st->display);
    int64_t res = st->acc;

    if (st->error) return;

    switch (st->pending_op) {
        case '+': res = st->acc + rhs; break;
        case '-': res = st->acc - rhs; break;
        case '*': res = i64_div(st->acc * rhs, CALC_SCALE); break;
        case '/':
            if (rhs == 0) {
                st->error = true;
                strcpy(st->display, "Error (div 0)");
                st->expr_line[0] = '\0';
                st->pending_op = '\0';
                return;
            }
            res = i64_div(st->acc * CALC_SCALE, rhs);
            break;
        default:
            res = rhs;
            break;
    }

    st->acc = res;
    calc_format_value(res, st->display, sizeof(st->display));
}

static void calc_press_key(calc_state_t *st, const char *btn)
{
    if (strcmp(btn, "C") == 0) {
        strcpy(st->display, "0");
        st->expr_line[0] = '\0';
        st->acc = 0;
        st->pending_op = '\0';
        st->new_entry = true;
        st->error = false;
        return;
    }
    if (strcmp(btn, "CE") == 0) {
        strcpy(st->display, "0");
        st->new_entry = true;
        st->error = false;
        return;
    }
    if (st->error) return;

    if (strcmp(btn, "BS") == 0) {
        size_t len = strlen(st->display);
        if (!st->new_entry) {
            if (len <= 1u || (len == 2u && st->display[0] == '-')) {
                strcpy(st->display, "0");
                st->new_entry = true;
            } else {
                st->display[len - 1u] = '\0';
            }
        }
        return;
    }

    if (strcmp(btn, "+/-") == 0) {
        if (strcmp(st->display, "0") != 0) {
            if (st->display[0] == '-') {
                memmove(st->display, st->display + 1, strlen(st->display));
            } else if (strlen(st->display) + 1u < sizeof(st->display)) {
                memmove(st->display + 1, st->display, strlen(st->display) + 1u);
                st->display[0] = '-';
            }
        }
        return;
    }

    if (btn[0] >= '0' && btn[0] <= '9' && btn[1] == '\0') {
        if (st->new_entry || strcmp(st->display, "0") == 0) {
            st->display[0] = btn[0];
            st->display[1] = '\0';
            st->new_entry = false;
        } else if (strlen(st->display) < 16u) {
            strlcat(st->display, btn, sizeof(st->display));
        }
        return;
    }

    if (strcmp(btn, ".") == 0) {
        if (st->new_entry) {
            strcpy(st->display, "0.");
            st->new_entry = false;
        } else if (strchr(st->display, '.') == NULL && strlen(st->display) < 16u) {
            strlcat(st->display, ".", sizeof(st->display));
        }
        return;
    }

    if (strcmp(btn, "+") == 0 || strcmp(btn, "-") == 0 ||
        strcmp(btn, "*") == 0 || strcmp(btn, "/") == 0) {
        char acc_buf[24];
        if (!st->new_entry && st->pending_op != '\0') {
            calc_apply_pending(st);
            if (st->error) return;
        } else {
            st->acc = calc_parse_display(st->display);
        }
        st->pending_op = btn[0];
        st->new_entry = true;
        calc_format_value(st->acc, acc_buf, sizeof(acc_buf));
        ksnprintf(st->expr_line, sizeof(st->expr_line), "%s %c", acc_buf, st->pending_op);
        return;
    }

    if (strcmp(btn, "=") == 0) {
        if (st->pending_op != '\0') {
            char rhs_copy[24];
            strncpy(rhs_copy, st->display, sizeof(rhs_copy) - 1u);
            rhs_copy[sizeof(rhs_copy) - 1u] = '\0';
            calc_apply_pending(st);
            if (!st->error) {
                ksnprintf(st->expr_line, sizeof(st->expr_line), "%s %s =", st->expr_line, rhs_copy);
            }
            st->pending_op = '\0';
            st->new_entry = true;
        }
    }
}

static void calc_on_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    calc_state_t *st = (calc_state_t *)win->user_data;
    int32_t r, c;
    int32_t pad = 10;
    int32_t disp_h = 74;
    int32_t grid_y = cy + pad + disp_h + 10;
    int32_t btn_w = (cw - pad * 2 - 18) / 4;
    int32_t btn_h = (ch - pad - disp_h - 20 - 24) / 5;

    gfx_fill_rect(cx, cy, cw, ch, RGB(20, 24, 36));

    /* Экран дисплея */
    gfx_fill_rounded_rect(cx + pad, cy + pad, cw - pad * 2, disp_h, 8, RGB(12, 16, 26));
    gfx_draw_rounded_rect(cx + pad, cy + pad, cw - pad * 2, disp_h, 8, RGB(66, 86, 126));

    gfx_draw_string(cx + pad + 12, cy + pad + 10, st->expr_line, COLOR_GRAY, 0u);
    {
        int32_t tw = gfx_measure_string(st->display);
        int32_t tx = cx + cw - pad - 14 - tw;
        if (tx < cx + pad + 10) tx = cx + pad + 10;
        gfx_draw_string(tx, cy + pad + 40, st->display,
                        st->error ? RGB(255, 110, 110) : RGB(130, 245, 210), 0u);
    }

    /* Сетка кнопок 5x4 */
    for (r = 0; r < 5; r++) {
        for (c = 0; c < 4; c++) {
            int32_t bx = cx + pad + c * (btn_w + 6);
            int32_t by = grid_y + r * (btn_h + 6);
            const char *lbl = calc_buttons[r][c];
            uint32_t bg = RGB(42, 50, 72);
            int32_t lw;

            if (r == 0 && c < 3) bg = RGB(74, 52, 68);
            else if (c == 3 && r < 4) bg = RGB(52, 88, 158);
            else if (r == 4 && c == 3) bg = RGB(48, 152, 112);

            gfx_fill_rounded_rect(bx, by, btn_w, btn_h, 6, bg);
            gfx_draw_rounded_rect(bx, by, btn_w, btn_h, 6, ARGB(60, 255, 255, 255));

            lw = gfx_measure_string(lbl);
            gfx_draw_string(bx + (btn_w - lw) / 2, by + (btn_h - FONT_HEIGHT) / 2,
                            lbl, COLOR_WHITE, 0u);
        }
    }
}

static void calc_on_mouse_down(wm_window_t *win, int32_t lx, int32_t ly, uint8_t btn)
{
    calc_state_t *st = (calc_state_t *)win->user_data;
    int32_t cx, cy, cw, ch;
    int32_t pad = 10;
    int32_t disp_h = 74;
    int32_t grid_y = pad + disp_h + 10;
    int32_t btn_w, btn_h;
    int32_t r, c;

    if (btn != WM_MOUSE_LEFT) return;
    wm_get_client_rect(win, &cx, &cy, &cw, &ch);
    btn_w = (cw - pad * 2 - 18) / 4;
    btn_h = (ch - pad - disp_h - 20 - 24) / 5;

    for (r = 0; r < 5; r++) {
        for (c = 0; c < 4; c++) {
            int32_t bx = pad + c * (btn_w + 6);
            int32_t by = grid_y + r * (btn_h + 6);
            if (lx >= bx && lx < bx + btn_w && ly >= by && ly < by + btn_h) {
                calc_press_key(st, calc_buttons[r][c]);
                return;
            }
        }
    }
}

static void calc_on_key(wm_window_t *win, const key_event_t *ev)
{
    calc_state_t *st = (calc_state_t *)win->user_data;
    char s[2] = { 0, 0 };

    if (ev->code == KEY_ENTER) {
        calc_press_key(st, "=");
    } else if (ev->code == KEY_BACKSPACE) {
        calc_press_key(st, "BS");
    } else if (ev->code == KEY_ESCAPE) {
        calc_press_key(st, "C");
    } else if (ev->code == KEY_CHAR) {
        if ((ev->ch >= '0' && ev->ch <= '9') || ev->ch == '.' ||
            ev->ch == '+' || ev->ch == '-' || ev->ch == '*' || ev->ch == '/') {
            s[0] = (char)ev->ch;
            calc_press_key(st, s);
        } else if (ev->ch == '=') {
            calc_press_key(st, "=");
        }
    }
}

static void calc_on_close(wm_window_t *win)
{
    kfree(win->user_data);
}

void app_calc_launch(void)
{
    wm_window_t *win = wm_create_window("Horizon Calc", 360, 120, 290, 390,
                                        RGB(178, 108, 245));
    calc_state_t *st;

    if (win == NULL) return;
    st = (calc_state_t *)kcalloc(1u, sizeof(calc_state_t));
    if (st == NULL) {
        wm_close_window(win);
        return;
    }

    strcpy(st->display, "0");
    st->new_entry = true;
    win->can_maximize = false;

    win->user_data     = st;
    win->on_paint      = calc_on_paint;
    win->on_mouse_down = calc_on_mouse_down;
    win->on_key        = calc_on_key;
    win->on_close      = calc_on_close;
    wm_focus_window(win);
}
