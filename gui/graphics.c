/*
 * HorizonOS v1.0 "Aurora"
 * gui/graphics.c — 2D Графический движок HorizonGFX с двойной буферизацией
 */

#include "graphics.h"
#include "font8x16.h"
#include "kheap.h"
#include "string.h"
#include "serial.h"

static uint8_t  *lfb_ptr      = NULL;
static uint32_t *backbuffer   = NULL;
static uint32_t  screen_w     = 0u;
static uint32_t  screen_h     = 0u;
static uint32_t  screen_pitch = 0u;
static uint8_t   screen_bpp   = 0u;
static bool      gfx_ready    = false;

static int32_t clip_x0 = 0;
static int32_t clip_y0 = 0;
static int32_t clip_x1 = 0;
static int32_t clip_y1 = 0;

bool gfx_init(const multiboot_info_t *mbi)
{
    uint32_t bb_bytes;

    if (mbi == NULL || (mbi->flags & MB_INFO_FB) == 0u) {
        klog("[GFX] No Multiboot framebuffer info\n");
        return false;
    }

    if (mbi->framebuffer_type != MB_FB_TYPE_RGB ||
        mbi->framebuffer_addr == 0ULL ||
        mbi->framebuffer_addr >= 0x100000000ULL ||
        (mbi->framebuffer_bpp != 32u && mbi->framebuffer_bpp != 24u)) {
        klog("[GFX] Text or unsupported video mode (type=%u bpp=%u)\n",
             mbi->framebuffer_type, mbi->framebuffer_bpp);
        return false;
    }

    screen_w     = mbi->framebuffer_width;
    screen_h     = mbi->framebuffer_height;
    screen_pitch = mbi->framebuffer_pitch;
    screen_bpp   = mbi->framebuffer_bpp;
    lfb_ptr      = (uint8_t *)(uintptr_t)(uint32_t)mbi->framebuffer_addr;

    bb_bytes = screen_w * screen_h * sizeof(uint32_t);
    backbuffer = (uint32_t *)kmalloc(bb_bytes);
    if (backbuffer == NULL) {
        klog("[GFX] Failed to allocate %u KB backbuffer!\n", bb_bytes / 1024u);
        return false;
    }

    memset(backbuffer, 0, bb_bytes);
    gfx_ready = true;
    gfx_reset_clip();

    klog("[GFX] HorizonGFX ready: %ux%ux%u (LFB=0x%08X, pitch=%u, backbuf=%u KB)\n",
         screen_w, screen_h, screen_bpp,
         (uint32_t)(uintptr_t)lfb_ptr, screen_pitch, bb_bytes / 1024u);
    return true;
}

bool     gfx_is_initialized(void) { return gfx_ready; }
uint32_t gfx_get_width(void)      { return screen_w; }
uint32_t gfx_get_height(void)     { return screen_h; }
uint32_t gfx_get_bpp(void)        { return screen_bpp; }
uint32_t gfx_get_pitch(void)      { return screen_pitch; }
uint32_t gfx_get_lfb_addr(void)   { return (uint32_t)(uintptr_t)lfb_ptr; }

void gfx_set_clip(int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t x1 = x + w;
    int32_t y1 = y + h;

    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int32_t)screen_w) x1 = (int32_t)screen_w;
    if (y1 > (int32_t)screen_h) y1 = (int32_t)screen_h;
    if (x1 < x) x1 = x;
    if (y1 < y) y1 = y;

    clip_x0 = x;
    clip_y0 = y;
    clip_x1 = x1;
    clip_y1 = y1;
}

void gfx_reset_clip(void)
{
    clip_x0 = 0;
    clip_y0 = 0;
    clip_x1 = (int32_t)screen_w;
    clip_y1 = (int32_t)screen_h;
}

/* Быстрое копирование двойных слов через rep movsd */
static inline void fast_copy_dwords(void *dst, const void *src, uint32_t dwords)
{
    __asm__ volatile (
        "cld\n\t"
        "rep movsl"
        : "+D"(dst), "+S"(src), "+c"(dwords)
        :
        : "memory"
    );
}

void gfx_flip(void)
{
    uint32_t y;
    if (!gfx_ready) {
        return;
    }

    if (screen_bpp == 32u) {
        if (screen_pitch == screen_w * 4u) {
            fast_copy_dwords(lfb_ptr, backbuffer, screen_w * screen_h);
        } else {
            uint8_t *dst_row = lfb_ptr;
            const uint32_t *src_row = backbuffer;
            for (y = 0u; y < screen_h; y++) {
                fast_copy_dwords(dst_row, src_row, screen_w);
                dst_row += screen_pitch;
                src_row += screen_w;
            }
        }
    } else if (screen_bpp == 24u) {
        for (y = 0u; y < screen_h; y++) {
            uint8_t *dst = lfb_ptr + y * screen_pitch;
            const uint32_t *src = backbuffer + y * screen_w;
            uint32_t x;
            for (x = 0u; x < screen_w; x++) {
                uint32_t c = src[x];
                dst[x * 3u + 0u] = (uint8_t)(c & 0xFFu);
                dst[x * 3u + 1u] = (uint8_t)((c >> 8) & 0xFFu);
                dst[x * 3u + 2u] = (uint8_t)((c >> 16) & 0xFFu);
            }
        }
    }
}

void gfx_clear(uint32_t color)
{
    uint32_t total;
    uint32_t *p;
    if (!gfx_ready) {
        return;
    }
    total = screen_w * screen_h;
    p = backbuffer;
    __asm__ volatile (
        "cld\n\t"
        "rep stosl"
        : "+D"(p), "+c"(total)
        : "a"(color)
        : "memory"
    );
}

void gfx_put_pixel(int32_t x, int32_t y, uint32_t color)
{
    if (!gfx_ready) return;
    if (x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1) {
        return;
    }
    backbuffer[(uint32_t)y * screen_w + (uint32_t)x] = color;
}

static inline uint32_t blend_argb(uint32_t bg, uint32_t fg)
{
    uint32_t a = (fg >> 24) & 0xFFu;
    uint32_t inv_a;
    uint32_t r, g, b;

    if (a == 0u) return bg;
    if (a == 255u) return fg | 0xFF000000u;

    inv_a = 255u - a;
    r = ((((fg >> 16) & 0xFFu) * a) + (((bg >> 16) & 0xFFu) * inv_a)) / 255u;
    g = ((((fg >> 8)  & 0xFFu) * a) + (((bg >> 8)  & 0xFFu) * inv_a)) / 255u;
    b = (((fg & 0xFFu) * a)         + ((bg & 0xFFu) * inv_a))         / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

void gfx_put_pixel_alpha(int32_t x, int32_t y, uint32_t argb)
{
    uint32_t idx;
    if (!gfx_ready) return;
    if (x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1) {
        return;
    }
    idx = (uint32_t)y * screen_w + (uint32_t)x;
    backbuffer[idx] = blend_argb(backbuffer[idx], argb);
}

void gfx_draw_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color)
{
    int32_t dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int32_t dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    int32_t sx = (x0 < x1) ? 1 : -1;
    int32_t sy = (y0 < y1) ? 1 : -1;
    int32_t err = dx - dy;

    for (;;) {
        gfx_put_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        {
            int32_t e2 = 2 * err;
            if (e2 > -dy) {
                err -= dy;
                x0 += sx;
            }
            if (e2 < dx) {
                err += dx;
                y0 += sy;
            }
        }
    }
}

void gfx_draw_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color)
{
    if (w <= 0 || h <= 0) return;
    gfx_fill_rect(x, y, w, 1, color);
    gfx_fill_rect(x, y + h - 1, w, 1, color);
    gfx_fill_rect(x, y, 1, h, color);
    gfx_fill_rect(x + w - 1, y, 1, h, color);
}

void gfx_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color)
{
    int32_t x0, y0, x1, y1, row, col_w;
    if (!gfx_ready || w <= 0 || h <= 0) return;

    x0 = (x < clip_x0) ? clip_x0 : x;
    y0 = (y < clip_y0) ? clip_y0 : y;
    x1 = (x + w > clip_x1) ? clip_x1 : (x + w);
    y1 = (y + h > clip_y1) ? clip_y1 : (y + h);
    if (x0 >= x1 || y0 >= y1) return;

    col_w = x1 - x0;
    for (row = y0; row < y1; row++) {
        uint32_t *dst = backbuffer + (uint32_t)row * screen_w + (uint32_t)x0;
        uint32_t cnt = (uint32_t)col_w;
        __asm__ volatile (
            "cld\n\t"
            "rep stosl"
            : "+D"(dst), "+c"(cnt)
            : "a"(color)
            : "memory"
        );
    }
}

void gfx_fill_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb)
{
    int32_t x0, y0, x1, y1, row, col;
    uint32_t a = (argb >> 24) & 0xFFu;
    if (!gfx_ready || w <= 0 || h <= 0 || a == 0u) return;
    if (a == 255u) {
        gfx_fill_rect(x, y, w, h, argb);
        return;
    }

    x0 = (x < clip_x0) ? clip_x0 : x;
    y0 = (y < clip_y0) ? clip_y0 : y;
    x1 = (x + w > clip_x1) ? clip_x1 : (x + w);
    y1 = (y + h > clip_y1) ? clip_y1 : (y + h);
    if (x0 >= x1 || y0 >= y1) return;

    for (row = y0; row < y1; row++) {
        uint32_t *dst = backbuffer + (uint32_t)row * screen_w;
        for (col = x0; col < x1; col++) {
            dst[col] = blend_argb(dst[col], argb);
        }
    }
}

static bool point_in_rounded_rect(int32_t px, int32_t py, int32_t w, int32_t h, int32_t r)
{
    int32_t cx, cy;
    if (px < 0 || py < 0 || px >= w || py >= h) return false;
    if (r <= 0) return true;

    if (px < r && py < r) {
        cx = r - 1; cy = r - 1;
    } else if (px >= w - r && py < r) {
        cx = w - r; cy = r - 1;
    } else if (px < r && py >= h - r) {
        cx = r - 1; cy = h - r;
    } else if (px >= w - r && py >= h - r) {
        cx = w - r; cy = h - r;
    } else {
        return true;
    }
    return ((px - cx) * (px - cx) + (py - cy) * (py - cy)) <= (r * r);
}

void gfx_fill_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color)
{
    int32_t py, px;
    if (!gfx_ready || w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    if (r <= 1) {
        gfx_fill_rect(x, y, w, h, color);
        return;
    }

    /* Середина — быстрой заливкой */
    if (h > 2 * r) {
        gfx_fill_rect(x, y + r, w, h - 2 * r, color);
    }

    /* Верхняя и нижняя закруглённые полосы */
    for (py = 0; py < r; py++) {
        for (px = 0; px < w; px++) {
            if (point_in_rounded_rect(px, py, w, h, r)) {
                gfx_put_pixel(x + px, y + py, color);
            }
        }
    }
    for (py = h - r; py < h; py++) {
        for (px = 0; px < w; px++) {
            if (point_in_rounded_rect(px, py, w, h, r)) {
                gfx_put_pixel(x + px, y + py, color);
            }
        }
    }
}

void gfx_fill_rounded_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb)
{
    int32_t py, px;
    if (!gfx_ready || w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    for (py = 0; py < h; py++) {
        if (y + py < clip_y0 || y + py >= clip_y1) continue;
        for (px = 0; px < w; px++) {
            if (point_in_rounded_rect(px, py, w, h, r)) {
                gfx_put_pixel_alpha(x + px, y + py, argb);
            }
        }
    }
}

void gfx_draw_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color)
{
    int32_t px, py;
    if (!gfx_ready || w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r <= 1) {
        gfx_draw_rect(x, y, w, h, color);
        return;
    }

    gfx_fill_rect(x + r, y, w - 2 * r, 1, color);
    gfx_fill_rect(x + r, y + h - 1, w - 2 * r, 1, color);
    gfx_fill_rect(x, y + r, 1, h - 2 * r, color);
    gfx_fill_rect(x + w - 1, y + r, 1, h - 2 * r, color);

    for (py = 0; py < h; py++) {
        if (py >= r && py < h - r) continue;
        for (px = 0; px < w; px++) {
            if (px >= r && px < w - r) continue;
            if (point_in_rounded_rect(px, py, w, h, r) &&
                (!point_in_rounded_rect(px - 1, py, w, h, r) ||
                 !point_in_rounded_rect(px + 1, py, w, h, r) ||
                 !point_in_rounded_rect(px, py - 1, w, h, r) ||
                 !point_in_rounded_rect(px, py + 1, w, h, r))) {
                gfx_put_pixel(x + px, y + py, color);
            }
        }
    }
}

static uint32_t lerp_color(uint32_t c0, uint32_t c1, int32_t idx, int32_t max_idx)
{
    int32_t r0 = (int32_t)((c0 >> 16) & 0xFFu);
    int32_t g0 = (int32_t)((c0 >> 8)  & 0xFFu);
    int32_t b0 = (int32_t)(c0 & 0xFFu);
    int32_t r1 = (int32_t)((c1 >> 16) & 0xFFu);
    int32_t g1 = (int32_t)((c1 >> 8)  & 0xFFu);
    int32_t b1 = (int32_t)(c1 & 0xFFu);

    if (max_idx <= 0) return c0;
    return RGB(r0 + ((r1 - r0) * idx) / max_idx,
               g0 + ((g1 - g0) * idx) / max_idx,
               b0 + ((b1 - b0) * idx) / max_idx);
}

void gfx_fill_gradient_v(int32_t x, int32_t y, int32_t w, int32_t h,
                         uint32_t top_color, uint32_t bot_color)
{
    int32_t row;
    if (!gfx_ready || w <= 0 || h <= 0) return;
    for (row = 0; row < h; row++) {
        if (y + row < clip_y0 || y + row >= clip_y1) continue;
        gfx_fill_rect(x, y + row, w, 1, lerp_color(top_color, bot_color, row, h - 1));
    }
}

void gfx_fill_gradient_h(int32_t x, int32_t y, int32_t w, int32_t h,
                         uint32_t left_color, uint32_t right_color)
{
    int32_t col;
    if (!gfx_ready || w <= 0 || h <= 0) return;
    for (col = 0; col < w; col++) {
        if (x + col < clip_x0 || x + col >= clip_x1) continue;
        gfx_fill_rect(x + col, y, 1, h, lerp_color(left_color, right_color, col, w - 1));
    }
}

void gfx_draw_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color)
{
    int32_t x = r;
    int32_t y = 0;
    int32_t err = 1 - x;

    while (x >= y) {
        gfx_put_pixel(cx + x, cy + y, color);
        gfx_put_pixel(cx + y, cy + x, color);
        gfx_put_pixel(cx - y, cy + x, color);
        gfx_put_pixel(cx - x, cy + y, color);
        gfx_put_pixel(cx - x, cy - y, color);
        gfx_put_pixel(cx - y, cy - x, color);
        gfx_put_pixel(cx + y, cy - x, color);
        gfx_put_pixel(cx + x, cy - y, color);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void gfx_fill_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color)
{
    int32_t dy, dx;
    for (dy = -r; dy <= r; dy++) {
        for (dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) {
                gfx_put_pixel(cx + dx, cy + dy, color);
            }
        }
    }
}

/* Преобразование очередного символа из строки (UTF-8 кириллица / ASCII / CP866) */
uint8_t gfx_next_cp866_char(const char **p)
{
    const uint8_t *s = (const uint8_t *)(*p);
    uint8_t b0 = s[0];

    if (b0 < 0x80u) {
        (*p)++;
        return b0;
    }

    /* 2-байтовые UTF-8 символы кириллицы: U+0400..U+045F */
    if (b0 == 0xD0u && s[1] != 0u) {
        uint8_t b1 = s[1];
        if (b1 == 0x81u) { (*p) += 2; return 0xF0u; } /* Ё */
        if (b1 >= 0x90u && b1 <= 0xBFu) {
            (*p) += 2;
            return (uint8_t)(0x80u + (b1 - 0x90u)); /* А..Я, а..п */
        }
    }
    if (b0 == 0xD1u && s[1] != 0u) {
        uint8_t b1 = s[1];
        if (b1 == 0x91u) { (*p) += 2; return 0xF1u; } /* ё */
        if (b1 >= 0x80u && b1 <= 0x8Fu) {
            (*p) += 2;
            return (uint8_t)(0xE0u + (b1 - 0x80u)); /* р..я */
        }
    }

    /* 3-байтовые UTF-8 знаки (тире, кнопка □, стрелки, знаки) */
    if (b0 == 0xE2u && s[1] != 0u && s[2] != 0u) {
        if (s[1] == 0x80u && (s[2] == 0x94u || s[2] == 0x93u)) {
            (*p) += 3;
            return '-';
        }
        if (s[1] == 0x96u && s[2] == 0xA1u) {
            (*p) += 3;
            return 0xFDu; /* □ */
        }
        if (s[1] == 0x84u && s[2] == 0x96u) {
            (*p) += 3;
            return 0xFCu; /* № */
        }
    }

    /* Иначе воспринимаем байт напрямую как CP866 (поддержка ввода с клавиатуры) */
    (*p)++;
    return b0;
}

void gfx_draw_glyph(int32_t x, int32_t y, uint8_t cp866_code, uint32_t fg, uint32_t bg)
{
    const uint8_t *glyph = font8x16[cp866_code];
    int32_t row, col;
    bool draw_bg = ((bg >> 24) != 0u);

    if (!gfx_ready) return;
    if (x + FONT_WIDTH <= clip_x0 || x >= clip_x1 ||
        y + FONT_HEIGHT <= clip_y0 || y >= clip_y1) {
        return;
    }

    for (row = 0; row < FONT_HEIGHT; row++) {
        int32_t py = y + row;
        uint8_t bits;
        if (py < clip_y0 || py >= clip_y1) continue;
        bits = glyph[row];

        for (col = 0; col < FONT_WIDTH; col++) {
            int32_t px = x + col;
            if (px < clip_x0 || px >= clip_x1) continue;
            if ((bits & (0x80u >> col)) != 0u) {
                backbuffer[(uint32_t)py * screen_w + (uint32_t)px] = fg;
            } else if (draw_bg) {
                backbuffer[(uint32_t)py * screen_w + (uint32_t)px] = bg;
            }
        }
    }
}

void gfx_draw_string(int32_t x, int32_t y, const char *str, uint32_t fg, uint32_t bg)
{
    int32_t cur_x = x;
    if (str == NULL) return;

    while (*str != '\0') {
        uint8_t c = gfx_next_cp866_char(&str);
        if (c == '\n') {
            y += FONT_HEIGHT;
            cur_x = x;
            continue;
        }
        gfx_draw_glyph(cur_x, y, c, fg, bg);
        cur_x += FONT_WIDTH;
    }
}

int32_t gfx_measure_string(const char *str)
{
    int32_t count = 0;
    if (str == NULL) return 0;
    while (*str != '\0') {
        (void)gfx_next_cp866_char(&str);
        count++;
    }
    return count * FONT_WIDTH;
}

/* Прямой вывод пикселя в физический LFB для аварийного BSOD */
static void direct_lfb_pixel(uint32_t x, uint32_t y, uint32_t color)
{
    if (x >= screen_w || y >= screen_h) return;
    if (screen_bpp == 32u) {
        uint32_t *row = (uint32_t *)(lfb_ptr + y * screen_pitch);
        row[x] = color;
    } else if (screen_bpp == 24u) {
        uint8_t *p = lfb_ptr + y * screen_pitch + x * 3u;
        p[0] = (uint8_t)(color & 0xFFu);
        p[1] = (uint8_t)((color >> 8) & 0xFFu);
        p[2] = (uint8_t)((color >> 16) & 0xFFu);
    }
}

static void direct_lfb_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint32_t py, px;
    for (py = y; py < y + h && py < screen_h; py++) {
        for (px = x; px < x + w && px < screen_w; px++) {
            direct_lfb_pixel(px, py, color);
        }
    }
}

static void direct_lfb_text(uint32_t x, uint32_t y, const char *s, uint32_t fg)
{
    uint32_t cx = x;
    while (*s != '\0') {
        uint8_t c = gfx_next_cp866_char(&s);
        const uint8_t *g = font8x16[c];
        uint32_t r, b;
        for (r = 0u; r < 16u; r++) {
            for (b = 0u; b < 8u; b++) {
                if ((g[r] & (0x80u >> b)) != 0u) {
                    direct_lfb_pixel(cx + b, y + r, fg);
                }
            }
        }
        cx += 8u;
    }
}

void gfx_draw_bsod(const char *lines[], int line_count)
{
    uint32_t bg_color     = RGB(12, 34, 88);   /* Глубокий синий Horizon BSOD */
    uint32_t banner_color = RGB(168, 28, 48);  /* Бордовая шапка аварии */
    uint32_t box_border   = RGB(90, 145, 225);
    uint32_t margin_x     = 48u;
    uint32_t start_y      = 56u;
    int i;

    if (!gfx_ready || lfb_ptr == NULL) {
        return;
    }

    /* Заливка фона и рамки напрямую в видеопамять */
    direct_lfb_rect(0u, 0u, screen_w, screen_h, bg_color);
    direct_lfb_rect(margin_x - 16u, start_y - 16u,
                    screen_w - (margin_x - 16u) * 2u, 42u, banner_color);
    direct_lfb_rect(margin_x - 16u, start_y + 26u,
                    screen_w - (margin_x - 16u) * 2u, 2u, box_border);

    direct_lfb_text(margin_x, start_y - 3u,
                    ":(   HORIZON OS ENCOUNTERED A FATAL SYSTEM EXCEPTION",
                    COLOR_WHITE);

    for (i = 0; i < line_count; i++) {
        if (lines[i] != NULL && lines[i][0] != '\0') {
            uint32_t col = (i <= 2) ? RGB(255, 224, 130) : RGB(225, 236, 255);
            direct_lfb_text(margin_x, start_y + 44u + (uint32_t)i * 22u, lines[i], col);
        }
    }
}
