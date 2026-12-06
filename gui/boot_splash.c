/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * gui/boot_splash.c — Анимированный экран загрузки с 5 вращающимися точками
 */

#include "apps.h"
#include "graphics.h"
#include "timer.h"
#include "keyboard.h"
#include "string.h"

/* 64-шаговая таблица sin/cos в фиксированной точке (-256..+256) */
static const int16_t sin64[64] = {
       0,   25,   50,   74,   98,  121,  142,  162,
     181,  198,  213,  226,  237,  245,  251,  255,
     256,  255,  251,  245,  237,  226,  213,  198,
     181,  162,  142,  121,   98,   74,   50,   25,
       0,  -25,  -50,  -74,  -98, -121, -142, -162,
    -181, -198, -213, -226, -237, -245, -251, -255,
    -256, -255, -251, -245, -237, -226, -213, -198,
    -181, -162, -142, -121,  -98,  -74,  -50,  -25
};

static void draw_horizon_logo(int32_t cx, int32_t cy)
{
    /* Светящийся логотип HorizonOS 2.0.0 в стиле Fluent (4 округлые плитки) */
    gfx_fill_circle_aa(cx, cy, 56, ARGB(34, 56, 150, 255));
    gfx_fill_rounded_rect_aa(cx - 32, cy - 32, 30, 30, 6, RGB(58, 146, 255));
    gfx_fill_rounded_rect_aa(cx + 2,  cy - 32, 30, 30, 6, RGB(48, 206, 232));
    gfx_fill_rounded_rect_aa(cx - 32, cy + 2,  30, 30, 6, RGB(76, 118, 245));
    gfx_fill_rounded_rect_aa(cx + 2,  cy + 2,  30, 30, 6, RGB(96, 232, 198));
}

void boot_splash_draw_progress(const char *stage_text, uint32_t percent)
{
    int32_t w, h, cx, cy, dot;
    uint32_t now;
    const char *title = "HorizonOS 2.0.0";
    const char *sub   = "Aurora Fluent Edition";
    const char *hint  = "Hold [SHIFT] or [F8] for Recovery Environment";

    if (!gfx_is_initialized()) return;
    w = (int32_t)gfx_get_width();
    h = (int32_t)gfx_get_height();
    cx = w / 2;
    cy = h / 2 - 44;
    now = timer_get_uptime_ms();

    gfx_fill_gradient_v(0, 0, w, h, RGB(6, 10, 20), RGB(12, 20, 38));

    draw_horizon_logo(cx, cy - 26);

    gfx_draw_string(cx - gfx_measure_string(title) / 2, cy + 24, title, COLOR_WHITE, 0u);
    gfx_draw_string(cx - gfx_measure_string(sub) / 2,   cy + 46, sub,   RGB(120, 196, 255), 0u);

    /* Вращающееся кольцо из 5 точек с плавным фазовым смещением */
    {
        int32_t ring_y = cy + 108;
        int32_t radius = 22;
        for (dot = 0; dot < 5; dot++) {
            uint32_t base_phase = (now / 26u + (uint32_t)(5 - dot) * 7u) & 63u;
            /* Нелинейное ускорение/замедление как в Windows 10/11 */
            int32_t ease = sin64[base_phase] / 24;
            uint32_t idx = (base_phase + (uint32_t)ease + 64u) & 63u;
            int32_t dx = (sin64[(idx + 16u) & 63u] * radius) / 256;
            int32_t dy = (sin64[idx] * radius) / 256;
            uint32_t alpha = (uint32_t)(255 - dot * 32);
            gfx_fill_circle_aa(cx + dx, ring_y + dy, 3, ARGB(alpha, 130, 215, 255));
        }
    }

    /* Прогресс-бар и статус инициализации */
    {
        int32_t bw = 280, bh = 6;
        int32_t bx = cx - bw / 2, by = cy + 150;
        int32_t fw;
        if (percent > 100u) percent = 100u;
        fw = (bw * (int32_t)percent) / 100;
        gfx_fill_rounded_rect_aa(bx, by, bw, bh, 3, RGB(28, 38, 60));
        if (fw > 2) {
            gfx_fill_rounded_rect_aa(bx, by, fw, bh, 3, RGB(64, 174, 255));
        }
        if (stage_text != NULL) {
            gfx_draw_string(cx - gfx_measure_string(stage_text) / 2, by + 16,
                            stage_text, RGB(175, 188, 214), 0u);
        }
    }

    gfx_draw_string(cx - gfx_measure_string(hint) / 2, h - 42,
                    hint, RGB(112, 126, 152), 0u);

    gfx_flip();
}

void boot_splash_finish(void)
{
    uint32_t start = timer_get_uptime_ms();
    while ((uint32_t)(timer_get_uptime_ms() - start) < 420u) {
        boot_splash_draw_progress("Starting Horizon Desktop...", 100u);
        sleep(16u);
    }
}
