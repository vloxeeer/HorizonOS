/*
 * HorizonOS v1.0 "Aurora"
 * include/graphics.h — 2D Графический движок HorizonGFX
 *
 * Реализует двойную буферизацию (Backbuffer в ОЗУ + быстрое копирование в LFB),
 * отсечение (Clipping), альфа-блендинг, примитивы и вывод растрового шрифта 8x16
 * с поддержкой ASCII, CP866 и кириллицы в UTF-8.
 */

#ifndef HORIZON_GRAPHICS_H
#define HORIZON_GRAPHICS_H

#include "types.h"
#include "multiboot.h"

#define FONT_WIDTH  8
#define FONT_HEIGHT 16

/* Упаковка 32-битного цвета XRGB8888 (0xAARRGGBB) */
#define RGB(r, g, b)      ((uint32_t)(0xFF000000u | (((uint32_t)(r) & 0xFFu) << 16) | \
                           (((uint32_t)(g) & 0xFFu) << 8) | ((uint32_t)(b) & 0xFFu)))
#define ARGB(a, r, g, b)  ((uint32_t)((((uint32_t)(a) & 0xFFu) << 24) | \
                           (((uint32_t)(r) & 0xFFu) << 16) | \
                           (((uint32_t)(g) & 0xFFu) << 8) | ((uint32_t)(b) & 0xFFu)))

/* Базовая палитра HorizonOS "Aurora" */
#define COLOR_BLACK        RGB(0, 0, 0)
#define COLOR_WHITE        RGB(255, 255, 255)
#define COLOR_RED          RGB(220, 60, 70)
#define COLOR_GREEN        RGB(52, 199, 89)
#define COLOR_BLUE         RGB(56, 132, 255)
#define COLOR_CYAN         RGB(48, 209, 219)
#define COLOR_YELLOW       RGB(255, 214, 10)
#define COLOR_GRAY         RGB(142, 148, 164)
#define COLOR_DARK_GRAY    RGB(42, 48, 64)
#define COLOR_LIGHT_GRAY   RGB(218, 224, 236)

/* Инициализация фреймбуфера и теневого буфера. Возвращает false в Safe Mode. */
bool gfx_init(const multiboot_info_t *mbi);

bool     gfx_is_initialized(void);
uint32_t gfx_get_width(void);
uint32_t gfx_get_height(void);
uint32_t gfx_get_bpp(void);
uint32_t gfx_get_pitch(void);
uint32_t gfx_get_lfb_addr(void);

/* Управление прямоугольной областью отсечения (Clipping Rect) */
void gfx_set_clip(int32_t x, int32_t y, int32_t w, int32_t h);
void gfx_reset_clip(void);

/* Копирование теневого буфера в видеопамять (LFB) без мерцания */
void gfx_flip(void);

/* Базовые графические примитивы (работают в backbuffer с учётом clip) */
void gfx_clear(uint32_t color);
void gfx_put_pixel(int32_t x, int32_t y, uint32_t color);
void gfx_put_pixel_alpha(int32_t x, int32_t y, uint32_t argb);
void gfx_draw_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color);
void gfx_draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
void gfx_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
void gfx_fill_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb);
void gfx_draw_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
void gfx_fill_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
void gfx_fill_rounded_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb);
void gfx_fill_gradient_v(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t top_color, uint32_t bot_color);
void gfx_fill_gradient_h(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t left_color, uint32_t right_color);
void gfx_draw_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color);
void gfx_fill_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color);

/* Вывод текста 8x16 (прозрачный фон при bg == 0, либо заливка прямоугольника при bg != 0) */
void gfx_draw_glyph(int32_t x, int32_t y, uint8_t cp866_code, uint32_t fg, uint32_t bg);
void gfx_draw_string(int32_t x, int32_t y, const char *str, uint32_t fg, uint32_t bg);
int32_t gfx_measure_string(const char *str);

/* Декодер следующего символа (UTF-8 кириллица / спецсимволы -> CP866) */
uint8_t gfx_next_cp866_char(const char **p);

/* Прямой аварийный вывод BSOD в видеопамять (без выделения памяти и без backbuffer) */
void gfx_draw_bsod(const char *lines[], int line_count);

#endif /* HORIZON_GRAPHICS_H */
