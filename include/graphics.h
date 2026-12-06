/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/graphics.h — Fluent 2D Compositor (V-Sync, Dirty Rects, SSE2, AA, StackBlur)
 */

#ifndef HORIZON_GRAPHICS_H
#define HORIZON_GRAPHICS_H

#include "types.h"
#include "multiboot.h"
#include "font.h"

#define RGB(r, g, b)      ((uint32_t)(0xFF000000u | (((uint32_t)(r) & 0xFFu) << 16) | \
                           (((uint32_t)(g) & 0xFFu) << 8) | ((uint32_t)(b) & 0xFFu)))
#define ARGB(a, r, g, b)  ((uint32_t)((((uint32_t)(a) & 0xFFu) << 24) | \
                           (((uint32_t)(r) & 0xFFu) << 16) | \
                           (((uint32_t)(g) & 0xFFu) << 8) | ((uint32_t)(b) & 0xFFu)))

#define COLOR_BLACK      RGB(0, 0, 0)
#define COLOR_WHITE      RGB(255, 255, 255)
#define COLOR_RED        RGB(232, 68, 82)
#define COLOR_GREEN      RGB(56, 204, 108)
#define COLOR_BLUE       RGB(56, 138, 255)
#define COLOR_CYAN       RGB(54, 212, 224)
#define COLOR_YELLOW     RGB(255, 212, 48)
#define COLOR_GRAY       RGB(148, 156, 174)
#define COLOR_DARK_GRAY  RGB(40, 46, 62)
#define COLOR_LIGHT_GRAY RGB(220, 226, 238)

typedef struct {
    int32_t x, y, w, h;
} gfx_rect_t;

typedef enum {
    THEME_DARK = 0,
    THEME_LIGHT = 1
} gfx_theme_t;

typedef struct {
    gfx_theme_t mode;
    uint32_t    accent;
    uint32_t    win_bg;
    uint32_t    win_surface;
    uint32_t    win_border;
    uint32_t    title_bg;
    uint32_t    text_primary;
    uint32_t    text_secondary;
    uint32_t    control_bg;
    uint32_t    control_hover;
    uint32_t    taskbar_tint;
    uint8_t     wallpaper_id;
    bool        night_light;
    bool        high_perf;
} gfx_palette_t;

bool gfx_init(const multiboot_info_t *mbi);
bool gfx_is_initialized(void);
uint32_t gfx_get_width(void);
uint32_t gfx_get_height(void);
uint32_t gfx_get_bpp(void);
uint32_t gfx_get_pitch(void);
uint32_t gfx_get_lfb_addr(void);
uint32_t *gfx_get_backbuffer(void);
uint32_t *gfx_get_wallpaper_buffer(void);

/* Тема, акценты, обои, ночной свет */
void gfx_set_theme(gfx_theme_t theme);
gfx_theme_t gfx_get_theme(void);
void gfx_set_accent(uint32_t accent);
void gfx_set_wallpaper(uint8_t id);
uint8_t gfx_get_wallpaper(void);
void gfx_set_night_light(bool enabled);
bool gfx_get_night_light(void);
void gfx_set_high_perf(bool enabled);
bool gfx_get_high_perf(void);
const gfx_palette_t *gfx_palette(void);
void gfx_rebuild_wallpaper(void);

/* Отсечение и грязные прямоугольники */
void gfx_set_clip(int32_t x, int32_t y, int32_t w, int32_t h);
void gfx_reset_clip(void);
void gfx_mark_dirty(int32_t x, int32_t y, int32_t w, int32_t h);
void gfx_mark_all_dirty(void);
void gfx_blit_wallpaper(int32_t x, int32_t y, int32_t w, int32_t h);

/* Сброс кадра в LFB (V-Sync + SSE2 WC) и сохранение фона под курсором */
void gfx_present_dirty(void);
void gfx_flip(void);
void gfx_wait_vsync(void);
void gfx_cursor_save_and_draw(int32_t mx, int32_t my);
void gfx_cursor_restore(void);
uint32_t gfx_get_fps(void);

/* Примитивы с поддержкой SSE2, сглаживания Ву и SDF-суперсэмплинга */
void gfx_clear(uint32_t color);
void gfx_put_pixel(int32_t x, int32_t y, uint32_t color);
void gfx_put_pixel_alpha(int32_t x, int32_t y, uint32_t argb);
void gfx_draw_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color);
void gfx_draw_aa_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color);
void gfx_draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
void gfx_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
void gfx_fill_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb);

/* SDF сглаженные скруглённые прямоугольники, тени и Acrylic StackBlur */
void gfx_fill_rounded_rect_aa(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb);
void gfx_draw_rounded_rect_aa(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb);
void gfx_fill_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
void gfx_draw_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
void gfx_fill_rounded_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb);

void gfx_draw_shadow(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, int32_t spread);
void gfx_apply_stack_blur(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius);
void gfx_fill_acrylic(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t tint_argb);

void gfx_fill_gradient_v(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t top_col, uint32_t bot_col);
void gfx_fill_gradient_h(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t left_col, uint32_t right_col);
void gfx_draw_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color);
void gfx_fill_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color);
void gfx_fill_circle_aa(int32_t cx, int32_t cy, int32_t r, uint32_t argb);

/* Сглаженный вывод шрифта 10x18 (4-bit alpha, поддержка CP866 и UTF-8) */
void    gfx_draw_glyph(int32_t x, int32_t y, uint8_t cp866_code, uint32_t fg, uint32_t bg);
void    gfx_draw_string(int32_t x, int32_t y, const char *str, uint32_t fg, uint32_t bg);
int32_t gfx_measure_string(const char *str);
uint8_t gfx_next_cp866_char(const char **p);

/* Экспорт скриншота в BMP (PrtSc / Paint) и прямой BSOD */
bool gfx_save_bmp_rect(const char *vfs_path, int32_t x, int32_t y, int32_t w, int32_t h);
void gfx_draw_bsod(const char *lines[], int line_count);

/* Быстрые ассемблерные SSE2-функции из boot/simd.asm */
extern bool simd_is_sse2_supported(void);
extern void fast_memcpy_sse2(void *dst, const void *src, uint32_t bytes);
extern void fast_memcpy_wc_sse2(void *lfb_dst, const void *src, uint32_t bytes);
extern void fast_memset32_sse2(uint32_t *dst, uint32_t val, uint32_t count);
extern void fast_alpha_blend_sse2(uint32_t *dst, const uint32_t *src, uint32_t count);

#endif /* HORIZON_GRAPHICS_H */
