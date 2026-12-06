/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * gui/graphics.c — V-Sync, Dirty Rectangles, SSE2, Xiaolin Wu AA, SDF, StackBlur
 */

#include "graphics.h"
#include "kheap.h"
#include "string.h"
#include "io.h"
#include "timer.h"
#include "vfs.h"
#include "serial.h"

#define MAX_DIRTY_RECTS 64u
#define CURSOR_W 14
#define CURSOR_H 20

static bool      gfx_ready    = false;
static bool      sse2_ready   = false;
static uint32_t  scr_w        = 0u;
static uint32_t  scr_h        = 0u;
static uint32_t  scr_bpp      = 32u;
static uint32_t  scr_pitch    = 0u;
static uint32_t *lfb_ptr      = NULL;
static uint32_t *backbuffer   = NULL;
static uint32_t *wallpaper_buf = NULL;
static uint32_t  fb_bytes     = 0u;

static int32_t   clip_x0 = 0, clip_y0 = 0, clip_x1 = 0, clip_y1 = 0;

static gfx_rect_t dirty_list[MAX_DIRTY_RECTS];
static uint32_t   dirty_count = 0u;
static bool       dirty_full  = true;

static gfx_palette_t cur_pal;

/* FPS телеметрия */
static uint32_t fps_frames    = 0u;
static uint32_t fps_last_ms   = 0u;
static uint32_t fps_current   = 60u;

/* Буфер сохранения под курсором мыши для мгновенного 120 Гц перерисовывания */
static uint32_t cursor_under[CURSOR_W * CURSOR_H];
static int32_t  cursor_saved_x = -100;
static int32_t  cursor_saved_y = -100;
static bool     cursor_is_saved = false;

static void apply_theme_colors(void)
{
    if (cur_pal.mode == THEME_DARK) {
        cur_pal.win_bg         = RGB(24, 28, 40);
        cur_pal.win_surface    = RGB(32, 37, 52);
        cur_pal.win_border     = RGB(68, 78, 104);
        cur_pal.title_bg       = RGB(28, 34, 48);
        cur_pal.text_primary   = RGB(242, 246, 255);
        cur_pal.text_secondary = RGB(156, 166, 190);
        cur_pal.control_bg     = RGB(45, 52, 74);
        cur_pal.control_hover  = RGB(62, 72, 102);
        cur_pal.taskbar_tint   = ARGB(205, 18, 22, 34);
    } else {
        cur_pal.win_bg         = RGB(244, 246, 251);
        cur_pal.win_surface    = RGB(255, 255, 255);
        cur_pal.win_border     = RGB(204, 212, 228);
        cur_pal.title_bg       = RGB(234, 239, 248);
        cur_pal.text_primary   = RGB(22, 28, 42);
        cur_pal.text_secondary = RGB(92, 102, 124);
        cur_pal.control_bg     = RGB(226, 232, 244);
        cur_pal.control_hover  = RGB(206, 216, 234);
        cur_pal.taskbar_tint   = ARGB(210, 240, 245, 255);
    }
}

static inline uint32_t blend_argb(uint32_t dst, uint32_t src)
{
    uint32_t a = (src >> 24) & 0xFFu;
    if (a == 255u) return src | 0xFF000000u;
    if (a == 0u)   return dst;
    {
        uint32_t inv = 255u - a;
        uint32_t r = (((src >> 16) & 0xFFu) * a + ((dst >> 16) & 0xFFu) * inv + 128u) >> 8;
        uint32_t g = (((src >> 8)  & 0xFFu) * a + ((dst >> 8)  & 0xFFu) * inv + 128u) >> 8;
        uint32_t b = ((src & 0xFFu) * a + (dst & 0xFFu) * inv + 128u) >> 8;
        return 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

static uint32_t isqrt_u32(uint32_t n)
{
    uint32_t res = 0u;
    uint32_t bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0u) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static uint32_t lerp_color(uint32_t c1, uint32_t c2, uint32_t num, uint32_t den)
{
    uint32_t r1 = (c1 >> 16) & 0xFFu, g1 = (c1 >> 8) & 0xFFu, b1 = c1 & 0xFFu;
    uint32_t r2 = (c2 >> 16) & 0xFFu, g2 = (c2 >> 8) & 0xFFu, b2 = c2 & 0xFFu;
    uint32_t r, g, b;
    if (den == 0u) return c1;
    r = r1 + ((int32_t)(r2 - r1) * (int32_t)num) / (int32_t)den;
    g = g1 + ((int32_t)(g2 - g1) * (int32_t)num) / (int32_t)den;
    b = b1 + ((int32_t)(b2 - b1) * (int32_t)num) / (int32_t)den;
    return RGB(r, g, b);
}

void gfx_rebuild_wallpaper(void)
{
    uint32_t x, y;
    uint32_t top_c, mid_c, bot_c, glow_c1, glow_c2;

    if (!gfx_ready || wallpaper_buf == NULL) return;

    if (cur_pal.wallpaper_id == 1u) {
        top_c = RGB(24, 14, 48); mid_c = RGB(58, 24, 88); bot_c = RGB(22, 16, 42);
        glow_c1 = ARGB(64, 195, 92, 255); glow_c2 = ARGB(52, 86, 150, 255);
    } else if (cur_pal.wallpaper_id == 2u) {
        top_c = RGB(22, 42, 74); mid_c = RGB(48, 86, 128); bot_c = RGB(84, 122, 164);
        glow_c1 = ARGB(72, 110, 210, 255); glow_c2 = ARGB(56, 255, 196, 140);
    } else {
        /* Fluent Windows 10X / 11 "Aurora Bloom" */
        top_c = RGB(8, 16, 36); mid_c = RGB(14, 42, 82); bot_c = RGB(10, 24, 48);
        glow_c1 = ARGB(76, 38, 152, 255); glow_c2 = ARGB(62, 52, 224, 210);
    }

    for (y = 0u; y < scr_h; y++) {
        uint32_t base_c = (y < scr_h / 2u)
                              ? lerp_color(top_c, mid_c, y, scr_h / 2u)
                              : lerp_color(mid_c, bot_c, y - scr_h / 2u, scr_h - scr_h / 2u);
        uint32_t *row = wallpaper_buf + y * scr_w;
        for (x = 0u; x < scr_w; x++) {
            uint32_t px = base_c;
            /* Плавные радиальные световые волны Fluent Bloom */
            int32_t dx1 = (int32_t)x - (int32_t)(scr_w * 56u / 100u);
            int32_t dy1 = (int32_t)y - (int32_t)(scr_h * 46u / 100u);
            int32_t d1 = (dx1 * dx1) / 4 + dy1 * dy1;
            int32_t r1 = (int32_t)(scr_h * scr_h) / 5;

            int32_t dx2 = (int32_t)x - (int32_t)(scr_w * 38u / 100u);
            int32_t dy2 = (int32_t)y - (int32_t)(scr_h * 60u / 100u);
            int32_t d2 = (dx2 * dx2) / 3 + dy2 * dy2;
            int32_t r2 = (int32_t)(scr_h * scr_h) / 7;

            if (d1 < r1 && r1 > 0) {
                uint32_t a = (((uint32_t)(r1 - d1) * ((glow_c1 >> 24) & 0xFFu)) / (uint32_t)r1);
                px = blend_argb(px, (glow_c1 & 0x00FFFFFFu) | (a << 24));
            }
            if (d2 < r2 && r2 > 0) {
                uint32_t a = (((uint32_t)(r2 - d2) * ((glow_c2 >> 24) & 0xFFu)) / (uint32_t)r2);
                px = blend_argb(px, (glow_c2 & 0x00FFFFFFu) | (a << 24));
            }
            row[x] = px;
        }
    }
    gfx_mark_all_dirty();
}

bool gfx_init(const multiboot_info_t *mbi)
{
    if (mbi == NULL || (mbi->flags & MB_INFO_FB) == 0u ||
        mbi->framebuffer_addr == 0ULL || mbi->framebuffer_bpp != 32u ||
        mbi->framebuffer_type == MB_FB_TYPE_EGA_TEXT) {
        return false;
    }

    scr_w     = mbi->framebuffer_width;
    scr_h     = mbi->framebuffer_height;
    scr_bpp   = mbi->framebuffer_bpp;
    scr_pitch = mbi->framebuffer_pitch;
    lfb_ptr   = (uint32_t *)(uintptr_t)(uint32_t)mbi->framebuffer_addr;
    fb_bytes  = scr_w * scr_h * 4u;

    backbuffer    = (uint32_t *)kmalloc(fb_bytes + 32u);
    wallpaper_buf = (uint32_t *)kmalloc(fb_bytes + 32u);
    if (backbuffer == NULL || wallpaper_buf == NULL) {
        if (backbuffer) kfree(backbuffer);
        if (wallpaper_buf) kfree(wallpaper_buf);
        backbuffer = NULL;
        wallpaper_buf = NULL;
        return false;
    }

    sse2_ready = simd_is_sse2_supported();

    memset(&cur_pal, 0, sizeof(cur_pal));
    cur_pal.mode         = THEME_DARK;
    cur_pal.accent       = RGB(56, 138, 255);
    cur_pal.wallpaper_id = 0u;
    apply_theme_colors();

    gfx_ready = true;
    gfx_reset_clip();
    gfx_rebuild_wallpaper();
    gfx_clear(RGB(10, 16, 30));

    fps_last_ms = timer_get_uptime_ms();
    klog("[GFX] HorizonGFX 2.0 ready: %ux%ux%u (SSE2=%u, LFB=0x%08X)\n",
         scr_w, scr_h, scr_bpp, sse2_ready ? 1u : 0u, (uint32_t)(uintptr_t)lfb_ptr);
    return true;
}

bool gfx_is_initialized(void)     { return gfx_ready; }
uint32_t gfx_get_width(void)      { return scr_w; }
uint32_t gfx_get_height(void)     { return scr_h; }
uint32_t gfx_get_bpp(void)        { return scr_bpp; }
uint32_t gfx_get_pitch(void)      { return scr_pitch; }
uint32_t gfx_get_lfb_addr(void)   { return (uint32_t)(uintptr_t)lfb_ptr; }
uint32_t *gfx_get_backbuffer(void){ return backbuffer; }
uint32_t *gfx_get_wallpaper_buffer(void) { return wallpaper_buf; }

void gfx_set_theme(gfx_theme_t theme) { cur_pal.mode = theme; apply_theme_colors(); gfx_mark_all_dirty(); }
gfx_theme_t gfx_get_theme(void)       { return cur_pal.mode; }
void gfx_set_accent(uint32_t accent)  { cur_pal.accent = accent; gfx_mark_all_dirty(); }
void gfx_set_wallpaper(uint8_t id)    { cur_pal.wallpaper_id = id % 3u; gfx_rebuild_wallpaper(); }
uint8_t gfx_get_wallpaper(void)       { return cur_pal.wallpaper_id; }
void gfx_set_night_light(bool en)     { cur_pal.night_light = en; gfx_mark_all_dirty(); }
bool gfx_get_night_light(void)        { return cur_pal.night_light; }
void gfx_set_high_perf(bool en)       { cur_pal.high_perf = en; gfx_mark_all_dirty(); }
bool gfx_get_high_perf(void)          { return cur_pal.high_perf; }
const gfx_palette_t *gfx_palette(void){ return &cur_pal; }

void gfx_set_clip(int32_t x, int32_t y, int32_t w, int32_t h)
{
    clip_x0 = (x < 0) ? 0 : x;
    clip_y0 = (y < 0) ? 0 : y;
    clip_x1 = (x + w > (int32_t)scr_w) ? (int32_t)scr_w : (x + w);
    clip_y1 = (y + h > (int32_t)scr_h) ? (int32_t)scr_h : (y + h);
}

void gfx_reset_clip(void)
{
    clip_x0 = 0; clip_y0 = 0;
    clip_x1 = (int32_t)scr_w;
    clip_y1 = (int32_t)scr_h;
}

void gfx_mark_dirty(int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t x0, y0, x1, y1;
    if (!gfx_ready || dirty_full || w <= 0 || h <= 0) return;
    x0 = (x < 0) ? 0 : x;
    y0 = (y < 0) ? 0 : y;
    x1 = (x + w > (int32_t)scr_w) ? (int32_t)scr_w : (x + w);
    y1 = (y + h > (int32_t)scr_h) ? (int32_t)scr_h : (y + h);
    if (x0 >= x1 || y0 >= y1) return;

    if (dirty_count >= MAX_DIRTY_RECTS) {
        dirty_full = true;
        return;
    }
    dirty_list[dirty_count].x = x0;
    dirty_list[dirty_count].y = y0;
    dirty_list[dirty_count].w = x1 - x0;
    dirty_list[dirty_count].h = y1 - y0;
    dirty_count++;
}

void gfx_mark_all_dirty(void)
{
    dirty_full  = true;
    dirty_count = 0u;
}

void gfx_blit_wallpaper(int32_t x, int32_t y, int32_t w, int32_t h)
{
    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = (x + w > (int32_t)scr_w) ? (int32_t)scr_w : (x + w);
    int32_t y1 = (y + h > (int32_t)scr_h) ? (int32_t)scr_h : (y + h);
    int32_t row_bytes, yy;

    if (!gfx_ready || x0 >= x1 || y0 >= y1) return;
    row_bytes = (x1 - x0) * 4;
    for (yy = y0; yy < y1; yy++) {
        uint32_t off = (uint32_t)yy * scr_w + (uint32_t)x0;
        if (sse2_ready) {
            fast_memcpy_sse2(backbuffer + off, wallpaper_buf + off, (uint32_t)row_bytes);
        } else {
            memcpy(backbuffer + off, wallpaper_buf + off, (size_t)row_bytes);
        }
    }
}

void gfx_wait_vsync(void)
{
    uint32_t guard = 3000u;
    if (cur_pal.high_perf) return;
    /* Ограниченный по времени опрос бита 3 VGA Input Status 1 (0x3DA) */
    while ((inb(0x3DAu) & 0x08u) != 0u && guard-- > 0u) { }
    guard = 3000u;
    while ((inb(0x3DAu) & 0x08u) == 0u && guard-- > 0u) { }
}

static void copy_span_to_lfb(uint32_t *dst_lfb, const uint32_t *src_bb, uint32_t count)
{
    if (cur_pal.night_light) {
        uint32_t i;
        for (i = 0u; i < count; i++) {
            uint32_t c = src_bb[i];
            uint32_t r = ((c >> 16) & 0xFFu);
            uint32_t g = ((c >> 8)  & 0xFFu);
            uint32_t b = (c & 0xFFu);
            r = (r + 14u > 255u) ? 255u : (r + 14u);
            b = (b > 34u) ? (b - 34u) : 0u;
            dst_lfb[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
        return;
    }
    if (sse2_ready) {
        fast_memcpy_wc_sse2(dst_lfb, src_bb, count * 4u);
    } else {
        memcpy(dst_lfb, src_bb, count * 4u);
    }
}

void gfx_present_dirty(void)
{
    uint32_t pitch_px = scr_pitch / 4u;
    uint32_t now;

    if (!gfx_ready) return;

    if (dirty_full) {
        uint32_t y;
        gfx_wait_vsync();
        if (pitch_px == scr_w && !cur_pal.night_light && sse2_ready) {
            fast_memcpy_wc_sse2(lfb_ptr, backbuffer, fb_bytes);
        } else {
            for (y = 0u; y < scr_h; y++) {
                copy_span_to_lfb(lfb_ptr + y * pitch_px, backbuffer + y * scr_w, scr_w);
            }
        }
        dirty_full  = false;
        dirty_count = 0u;
    } else if (dirty_count > 0u) {
        uint32_t i;
        gfx_wait_vsync();
        for (i = 0u; i < dirty_count; i++) {
            int32_t rx = dirty_list[i].x, ry = dirty_list[i].y;
            int32_t rw = dirty_list[i].w, rh = dirty_list[i].h;
            int32_t yy;
            for (yy = ry; yy < ry + rh; yy++) {
                copy_span_to_lfb(lfb_ptr + (uint32_t)yy * pitch_px + (uint32_t)rx,
                                 backbuffer + (uint32_t)yy * scr_w + (uint32_t)rx,
                                 (uint32_t)rw);
            }
        }
        dirty_count = 0u;
    }

    fps_frames++;
    now = timer_get_uptime_ms();
    if ((uint32_t)(now - fps_last_ms) >= 1000u) {
        fps_current = fps_frames;
        fps_frames  = 0u;
        fps_last_ms = now;
    }
}

void gfx_flip(void)
{
    gfx_mark_all_dirty();
    gfx_present_dirty();
}

uint32_t gfx_get_fps(void) { return fps_current; }

void gfx_cursor_restore(void)
{
    int32_t r, c;
    uint32_t pitch_px = scr_pitch / 4u;
    if (!gfx_ready || !cursor_is_saved) return;

    for (r = 0; r < CURSOR_H; r++) {
        int32_t yy = cursor_saved_y + r;
        if (yy < 0 || yy >= (int32_t)scr_h) continue;
        for (c = 0; c < CURSOR_W; c++) {
            int32_t xx = cursor_saved_x + c;
            if (xx < 0 || xx >= (int32_t)scr_w) continue;
            uint32_t px = cursor_under[r * CURSOR_W + c];
            backbuffer[(uint32_t)yy * scr_w + (uint32_t)xx] = px;
            lfb_ptr[(uint32_t)yy * pitch_px + (uint32_t)xx] = px;
        }
    }
    cursor_is_saved = false;
}

void gfx_cursor_save_and_draw(int32_t mx, int32_t my)
{
    static const char *cur_bmp[CURSOR_H] = {
        "X.............",
        "XX............",
        "XOX...........",
        "XOOX..........",
        "XOOOX.........",
        "XOOOOX........",
        "XOOOOOX.......",
        "XOOOOOOX......",
        "XOOOOOOOX.....",
        "XOOOOOOOOX....",
        "XOOOOOOOOOX...",
        "XOOOOOXXXXXX..",
        "XOOXOOX.......",
        "XOX.XOOX......",
        "XX..XOOX......",
        "X....XOOX.....",
        ".....XOOX.....",
        "......XX......",
        "..............",
        ".............."
    };
    uint32_t pitch_px = scr_pitch / 4u;
    int32_t r, c;
    if (!gfx_ready) return;

    cursor_saved_x = mx;
    cursor_saved_y = my;
    for (r = 0; r < CURSOR_H; r++) {
        int32_t yy = my + r;
        for (c = 0; c < CURSOR_W; c++) {
            int32_t xx = mx + c;
            if (xx >= 0 && xx < (int32_t)scr_w && yy >= 0 && yy < (int32_t)scr_h) {
                uint32_t bg = backbuffer[(uint32_t)yy * scr_w + (uint32_t)xx];
                uint32_t out = bg;
                char p = cur_bmp[r][c];
                cursor_under[r * CURSOR_W + c] = bg;
                if (p == 'X') out = RGB(14, 18, 28);
                else if (p == 'O') out = COLOR_WHITE;
                else if (r >= 2 && c >= 2 && (cur_bmp[r - 2][c - 2] == 'X' || cur_bmp[r - 2][c - 2] == 'O')) {
                    out = blend_argb(bg, ARGB(95, 0, 0, 0));
                }
                if (out != bg) {
                    lfb_ptr[(uint32_t)yy * pitch_px + (uint32_t)xx] = out;
                }
            }
        }
    }
    cursor_is_saved = true;
}

void gfx_clear(uint32_t color)
{
    if (!gfx_ready) return;
    if (sse2_ready) fast_memset32_sse2(backbuffer, color | 0xFF000000u, scr_w * scr_h);
    else {
        uint32_t i;
        for (i = 0u; i < scr_w * scr_h; i++) backbuffer[i] = color | 0xFF000000u;
    }
}

void gfx_put_pixel(int32_t x, int32_t y, uint32_t color)
{
    if (x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1) return;
    backbuffer[(uint32_t)y * scr_w + (uint32_t)x] = color | 0xFF000000u;
}

void gfx_put_pixel_alpha(int32_t x, int32_t y, uint32_t argb)
{
    uint32_t *dst;
    if (x < clip_x0 || x >= clip_x1 || y < clip_y0 || y >= clip_y1) return;
    dst = &backbuffer[(uint32_t)y * scr_w + (uint32_t)x];
    *dst = blend_argb(*dst, argb);
}

void gfx_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color)
{
    int32_t x0 = (x < clip_x0) ? clip_x0 : x;
    int32_t y0 = (y < clip_y0) ? clip_y0 : y;
    int32_t x1 = (x + w > clip_x1) ? clip_x1 : (x + w);
    int32_t y1 = (y + h > clip_y1) ? clip_y1 : (y + h);
    int32_t yy, len;
    uint32_t col = color | 0xFF000000u;
    if (x0 >= x1 || y0 >= y1) return;
    len = x1 - x0;
    for (yy = y0; yy < y1; yy++) {
        uint32_t *row = backbuffer + (uint32_t)yy * scr_w + (uint32_t)x0;
        if (sse2_ready) fast_memset32_sse2(row, col, (uint32_t)len);
        else {
            int32_t xx;
            for (xx = 0; xx < len; xx++) row[xx] = col;
        }
    }
}

void gfx_fill_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t argb)
{
    int32_t x0 = (x < clip_x0) ? clip_x0 : x;
    int32_t y0 = (y < clip_y0) ? clip_y0 : y;
    int32_t x1 = (x + w > clip_x1) ? clip_x1 : (x + w);
    int32_t y1 = (y + h > clip_y1) ? clip_y1 : (y + h);
    int32_t yy, xx, len;
    uint32_t a = (argb >> 24) & 0xFFu;
    if (x0 >= x1 || y0 >= y1 || a == 0u) return;
    if (a == 255u) { gfx_fill_rect(x, y, w, h, argb); return; }

    len = x1 - x0;
    if (sse2_ready && len >= 4) {
        static uint32_t src_line[1920];
        uint32_t span = (len > 1920) ? 1920u : (uint32_t)len;
        fast_memset32_sse2(src_line, argb, span);
        for (yy = y0; yy < y1; yy++) {
            fast_alpha_blend_sse2(backbuffer + (uint32_t)yy * scr_w + (uint32_t)x0,
                                  src_line, span);
        }
        return;
    }
    for (yy = y0; yy < y1; yy++) {
        uint32_t *row = backbuffer + (uint32_t)yy * scr_w + (uint32_t)x0;
        for (xx = 0; xx < len; xx++) row[xx] = blend_argb(row[xx], argb);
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

void gfx_draw_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color)
{
    gfx_draw_aa_line(x0, y0, x1, y1, color);
}

/* Алгоритм Сяолиня Ву (Xiaolin Wu's Anti-Aliased Line Algorithm) в 8-битной фиксированной точке */
void gfx_draw_aa_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color)
{
    int32_t dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int32_t dy = (y1 > y0) ? (y1 - y0) : (y0 - y1);
    uint32_t base_a = (color >> 24) & 0xFFu;
    uint32_t rgb = color & 0x00FFFFFFu;

    if (base_a == 0u) base_a = 255u;

    if (dx == 0 && dy == 0) {
        gfx_put_pixel_alpha(x0, y0, (base_a << 24) | rgb);
        return;
    }

    if (dx >= dy) {
        int32_t step_y_fp;
        int32_t y_fp, x;
        if (x0 > x1) {
            int32_t tx = x0; x0 = x1; x1 = tx;
            int32_t ty = y0; y0 = y1; y1 = ty;
        }
        step_y_fp = ((y1 - y0) * 256) / dx;
        y_fp = y0 * 256;
        for (x = x0; x <= x1; x++) {
            int32_t yi = y_fp >> 8;
            uint32_t f = (uint32_t)(y_fp & 0xFF);
            uint32_t a1 = (base_a * (255u - f)) >> 8;
            uint32_t a2 = (base_a * f) >> 8;
            gfx_put_pixel_alpha(x, yi, (a1 << 24) | rgb);
            gfx_put_pixel_alpha(x, yi + 1, (a2 << 24) | rgb);
            y_fp += step_y_fp;
        }
    } else {
        int32_t step_x_fp;
        int32_t x_fp, y;
        if (y0 > y1) {
            int32_t tx = x0; x0 = x1; x1 = tx;
            int32_t ty = y0; y0 = y1; y1 = ty;
        }
        step_x_fp = ((x1 - x0) * 256) / dy;
        x_fp = x0 * 256;
        for (y = y0; y <= y1; y++) {
            int32_t xi = x_fp >> 8;
            uint32_t f = (uint32_t)(x_fp & 0xFF);
            uint32_t a1 = (base_a * (255u - f)) >> 8;
            uint32_t a2 = (base_a * f) >> 8;
            gfx_put_pixel_alpha(xi, y, (a1 << 24) | rgb);
            gfx_put_pixel_alpha(xi + 1, y, (a2 << 24) | rgb);
            x_fp += step_x_fp;
        }
    }
}

/* SDF сглаженный скруглённый прямоугольник с 4x суперсэмплингом углов */
void gfx_fill_rounded_rect_aa(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb)
{
    int32_t yy, xx;
    uint32_t base_a = (argb >> 24) & 0xFFu;
    uint32_t rgb = argb & 0x00FFFFFFu;

    if (w <= 0 || h <= 0) return;
    if (base_a == 0u) base_a = 255u;
    if (r <= 0) { gfx_fill_rect_alpha(x, y, w, h, (base_a << 24) | rgb); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    /* Средняя плоская полоса рисуется мгновенно */
    if (h > 2 * r) {
        gfx_fill_rect_alpha(x, y + r, w, h - 2 * r, (base_a << 24) | rgb);
    }
    /* Верхняя и нижняя плоские полосы между углами */
    if (w > 2 * r) {
        gfx_fill_rect_alpha(x + r, y, w - 2 * r, r, (base_a << 24) | rgb);
        gfx_fill_rect_alpha(x + r, y + h - r, w - 2 * r, r, (base_a << 24) | rgb);
    }

    /* 4 угловых квадрата r x r с 4x суперсэмплингом (2x2 подсетка в масштабе *4) */
    {
        int32_t R4 = r * 4;
        int32_t R4_sq = R4 * R4;
        for (yy = 0; yy < r; yy++) {
            for (xx = 0; xx < r; xx++) {
                int32_t hits = 0;
                int32_t sy, sx;
                for (sy = 1; sy <= 3; sy += 2) {
                    int32_t py = (r - 1 - yy) * 4 + sy;
                    for (sx = 1; sx <= 3; sx += 2) {
                        int32_t px = (r - 1 - xx) * 4 + sx;
                        if (px * px + py * py <= R4_sq) hits++;
                    }
                }
                if (hits > 0) {
                    uint32_t a = (base_a * (uint32_t)hits) >> 2;
                    uint32_t col = (a << 24) | rgb;
                    gfx_put_pixel_alpha(x + xx, y + yy, col);
                    gfx_put_pixel_alpha(x + w - 1 - xx, y + yy, col);
                    gfx_put_pixel_alpha(x + xx, y + h - 1 - yy, col);
                    gfx_put_pixel_alpha(x + w - 1 - xx, y + h - 1 - yy, col);
                }
            }
        }
    }
}

void gfx_draw_rounded_rect_aa(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb)
{
    int32_t yy, xx;
    uint32_t base_a = (argb >> 24) & 0xFFu;
    uint32_t rgb = argb & 0x00FFFFFFu;

    if (w <= 1 || h <= 1) return;
    if (base_a == 0u) base_a = 255u;
    if (r <= 0) { gfx_draw_rect(x, y, w, h, argb); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;

    gfx_fill_rect_alpha(x + r, y, w - 2 * r, 1, (base_a << 24) | rgb);
    gfx_fill_rect_alpha(x + r, y + h - 1, w - 2 * r, 1, (base_a << 24) | rgb);
    gfx_fill_rect_alpha(x, y + r, 1, h - 2 * r, (base_a << 24) | rgb);
    gfx_fill_rect_alpha(x + w - 1, y + r, 1, h - 2 * r, (base_a << 24) | rgb);

    for (yy = 0; yy < r; yy++) {
        for (xx = 0; xx < r; xx++) {
            int32_t px = (r - 1 - xx) * 4 + 2;
            int32_t py = (r - 1 - yy) * 4 + 2;
            int32_t dist = (int32_t)isqrt_u32((uint32_t)(px * px + py * py));
            int32_t target = (r - 1) * 4 + 2;
            int32_t diff = (dist > target) ? (dist - target) : (target - dist);
            if (diff < 4) {
                uint32_t a = (base_a * (uint32_t)(4 - diff)) >> 2;
                uint32_t col = (a << 24) | rgb;
                gfx_put_pixel_alpha(x + xx, y + yy, col);
                gfx_put_pixel_alpha(x + w - 1 - xx, y + yy, col);
                gfx_put_pixel_alpha(x + xx, y + h - 1 - yy, col);
                gfx_put_pixel_alpha(x + w - 1 - xx, y + h - 1 - yy, col);
            }
        }
    }
}

void gfx_fill_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color)
{
    gfx_fill_rounded_rect_aa(x, y, w, h, r, color | 0xFF000000u);
}

void gfx_draw_rounded_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color)
{
    gfx_draw_rounded_rect_aa(x, y, w, h, r, color);
}

void gfx_fill_rounded_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t argb)
{
    gfx_fill_rounded_rect_aa(x, y, w, h, r, argb);
}

/* Многослойная гауссова тень вокруг окна */
void gfx_draw_shadow(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, int32_t spread)
{
    int32_t i;
    if (cur_pal.high_perf) return;
    if (spread > 10) spread = 10;
    for (i = spread; i >= 1; i -= 2) {
        uint32_t alpha = (uint32_t)(38 / (i + 1) + 4);
        gfx_draw_rounded_rect_aa(x - i, y - i + 3, w + i * 2, h + i * 2,
                                 radius + i / 2, ARGB(alpha, 0, 0, 0));
    }
}

/* Быстрый алгоритм скользящего размытия StackBlur */
void gfx_apply_stack_blur(int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius)
{
    int32_t x0 = (x < 0) ? 0 : x;
    int32_t y0 = (y < 0) ? 0 : y;
    int32_t x1 = (x + w > (int32_t)scr_w) ? (int32_t)scr_w : (x + w);
    int32_t y1 = (y + h > (int32_t)scr_h) ? (int32_t)scr_h : (y + h);
    int32_t bw = x1 - x0, bh = y1 - y0;
    int32_t div, yy, xx;
    static uint32_t line_tmp[1920];

    if (!gfx_ready || cur_pal.high_perf || radius < 1 || bw <= 2 || bh <= 2) return;
    if (radius > 8) radius = 8;
    div = radius * 2 + 1;

    /* Горизонтальный проход */
    for (yy = y0; yy < y1; yy++) {
        uint32_t *row = backbuffer + (uint32_t)yy * scr_w;
        uint32_t sum_r = 0u, sum_g = 0u, sum_b = 0u;
        int32_t k;
        for (k = -radius; k <= radius; k++) {
            int32_t sx = x0 + ((k < 0) ? 0 : (k >= bw ? bw - 1 : k));
            uint32_t c = row[sx];
            sum_r += (c >> 16) & 0xFFu;
            sum_g += (c >> 8)  & 0xFFu;
            sum_b += c & 0xFFu;
        }
        for (xx = 0; xx < bw && xx < 1920; xx++) {
            int32_t rem_x = x0 + xx - radius;
            int32_t add_x = x0 + xx + radius + 1;
            uint32_t c_rem, c_add;
            line_tmp[xx] = RGB(sum_r / (uint32_t)div, sum_g / (uint32_t)div, sum_b / (uint32_t)div);
            if (rem_x < x0) rem_x = x0;
            if (add_x >= x1) add_x = x1 - 1;
            c_rem = row[rem_x];
            c_add = row[add_x];
            sum_r = sum_r - ((c_rem >> 16) & 0xFFu) + ((c_add >> 16) & 0xFFu);
            sum_g = sum_g - ((c_rem >> 8)  & 0xFFu) + ((c_add >> 8)  & 0xFFu);
            sum_b = sum_b - (c_rem & 0xFFu) + (c_add & 0xFFu);
        }
        for (xx = 0; xx < bw && xx < 1920; xx++) row[x0 + xx] = line_tmp[xx];
    }

    /* Вертикальный проход */
    for (xx = x0; xx < x1; xx++) {
        uint32_t sum_r = 0u, sum_g = 0u, sum_b = 0u;
        int32_t k;
        for (k = -radius; k <= radius; k++) {
            int32_t sy = y0 + ((k < 0) ? 0 : (k >= bh ? bh - 1 : k));
            uint32_t c = backbuffer[(uint32_t)sy * scr_w + (uint32_t)xx];
            sum_r += (c >> 16) & 0xFFu;
            sum_g += (c >> 8)  & 0xFFu;
            sum_b += c & 0xFFu;
        }
        for (yy = 0; yy < bh && yy < 1920; yy++) {
            int32_t rem_y = y0 + yy - radius;
            int32_t add_y = y0 + yy + radius + 1;
            uint32_t c_rem, c_add;
            line_tmp[yy] = RGB(sum_r / (uint32_t)div, sum_g / (uint32_t)div, sum_b / (uint32_t)div);
            if (rem_y < y0) rem_y = y0;
            if (add_y >= y1) add_y = y1 - 1;
            c_rem = backbuffer[(uint32_t)rem_y * scr_w + (uint32_t)xx];
            c_add = backbuffer[(uint32_t)add_y * scr_w + (uint32_t)xx];
            sum_r = sum_r - ((c_rem >> 16) & 0xFFu) + ((c_add >> 16) & 0xFFu);
            sum_g = sum_g - ((c_rem >> 8)  & 0xFFu) + ((c_add >> 8)  & 0xFFu);
            sum_b = sum_b - (c_rem & 0xFFu) + (c_add & 0xFFu);
        }
        for (yy = 0; yy < bh && yy < 1920; yy++) {
            backbuffer[(uint32_t)(y0 + yy) * scr_w + (uint32_t)xx] = line_tmp[yy];
        }
    }
}

void gfx_fill_acrylic(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t tint_argb)
{
    gfx_apply_stack_blur(x + 2, y + 2, w - 4, h - 4, 5);
    gfx_fill_rounded_rect_aa(x, y, w, h, r, tint_argb);
    gfx_draw_rounded_rect_aa(x, y, w, h, r, ARGB(75, 255, 255, 255));
}

void gfx_fill_gradient_v(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t top_col, uint32_t bot_col)
{
    int32_t yy;
    if (w <= 0 || h <= 0) return;
    for (yy = 0; yy < h; yy++) {
        gfx_fill_rect(x, y + yy, w, 1, lerp_color(top_col, bot_col, (uint32_t)yy, (uint32_t)h));
    }
}

void gfx_fill_gradient_h(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t left_col, uint32_t right_col)
{
    int32_t xx;
    if (w <= 0 || h <= 0) return;
    for (xx = 0; xx < w; xx++) {
        gfx_fill_rect(x + xx, y, 1, h, lerp_color(left_col, right_col, (uint32_t)xx, (uint32_t)w));
    }
}

void gfx_draw_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color)
{
    int32_t x = r, y = 0, err = 1 - x;
    while (x >= y) {
        gfx_put_pixel(cx + x, cy + y, color); gfx_put_pixel(cx + y, cy + x, color);
        gfx_put_pixel(cx - y, cy + x, color); gfx_put_pixel(cx - x, cy + y, color);
        gfx_put_pixel(cx - x, cy - y, color); gfx_put_pixel(cx - y, cy - x, color);
        gfx_put_pixel(cx + y, cy - x, color); gfx_put_pixel(cx + x, cy - y, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x + 1); }
    }
}

void gfx_fill_circle(int32_t cx, int32_t cy, int32_t r, uint32_t color)
{
    gfx_fill_circle_aa(cx, cy, r, color | 0xFF000000u);
}

void gfx_fill_circle_aa(int32_t cx, int32_t cy, int32_t r, uint32_t argb)
{
    int32_t yy, xx;
    uint32_t base_a = (argb >> 24) & 0xFFu;
    uint32_t rgb = argb & 0x00FFFFFFu;
    int32_t R4_sq = (r * 4) * (r * 4);
    if (r <= 0) return;
    if (base_a == 0u) base_a = 255u;

    for (yy = -r; yy <= r; yy++) {
        for (xx = -r; xx <= r; xx++) {
            int32_t hits = 0, sy, sx;
            for (sy = -1; sy <= 1; sy += 2) {
                int32_t py = yy * 4 + sy;
                for (sx = -1; sx <= 1; sx += 2) {
                    int32_t px = xx * 4 + sx;
                    if (px * px + py * py <= R4_sq) hits++;
                }
            }
            if (hits > 0) {
                uint32_t a = (base_a * (uint32_t)hits) >> 2;
                gfx_put_pixel_alpha(cx + xx, cy + yy, (a << 24) | rgb);
            }
        }
    }
}

uint8_t gfx_next_cp866_char(const char **p)
{
    const uint8_t *s = (const uint8_t *)(*p);
    uint8_t b0 = s[0];
    if (b0 == 0u) return 0u;
    if (b0 == 0xD0u && s[1] != 0u) {
        uint8_t b1 = s[1];
        if (b1 == 0x81u) { *p += 2; return 0xF0u; }
        if (b1 >= 0x90u && b1 <= 0xBFu) { *p += 2; return (uint8_t)(b1 - 0x10u); }
    } else if (b0 == 0xD1u && s[1] != 0u) {
        uint8_t b1 = s[1];
        if (b1 == 0x91u) { *p += 2; return 0xF1u; }
        if (b1 >= 0x80u && b1 <= 0x8Fu) { *p += 2; return (uint8_t)(b1 + 0x60u); }
    } else if (b0 == 0xE2u && s[1] == 0x80u && s[2] == 0x94u) {
        *p += 3; return '-';
    }
    *p += 1;
    return b0;
}

/* Отрисовка сглаженного 4-bit alpha глифа 10x18 */
void gfx_draw_glyph(int32_t x, int32_t y, uint8_t cp866_code, uint32_t fg, uint32_t bg)
{
    const uint8_t *packed = font_aa_10x18[cp866_code];
    uint32_t fg_a = (fg >> 24) & 0xFFu;
    uint32_t fg_rgb = fg & 0x00FFFFFFu;
    int32_t r, c;

    if (fg_a == 0u) fg_a = 255u;
    if ((bg >> 24) != 0u) gfx_fill_rect(x, y, FONT_WIDTH, FONT_HEIGHT, bg);

    for (r = 0; r < FONT_HEIGHT; r++) {
        int32_t py = y + r;
        if (py < clip_y0 || py >= clip_y1) continue;
        for (c = 0; c < FONT_WIDTH; c += 2) {
            uint8_t byte_val = packed[(r * FONT_WIDTH + c) >> 1];
            uint32_t a0 = ((uint32_t)(byte_val >> 4) * 17u * fg_a) >> 8;
            uint32_t a1 = ((uint32_t)(byte_val & 0x0Fu) * 17u * fg_a) >> 8;
            if (a0 > 0u) gfx_put_pixel_alpha(x + c, py, (a0 << 24) | fg_rgb);
            if (a1 > 0u) gfx_put_pixel_alpha(x + c + 1, py, (a1 << 24) | fg_rgb);
        }
    }
}

void gfx_draw_string(int32_t x, int32_t y, const char *str, uint32_t fg, uint32_t bg)
{
    int32_t cx = x;
    if (str == NULL) return;
    while (*str != '\0') {
        uint8_t ch = gfx_next_cp866_char(&str);
        if (ch == '\n') {
            cx = x;
            y += FONT_HEIGHT;
            continue;
        }
        gfx_draw_glyph(cx, y, ch, fg, bg);
        cx += FONT_WIDTH;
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

bool gfx_save_bmp_rect(const char *vfs_path, int32_t x, int32_t y, int32_t w, int32_t h)
{
    uint32_t row_stride, pixel_bytes, file_size;
    uint8_t *bmp;
    int32_t yy, xx;
    bool ok;

    if (!gfx_ready || w <= 0 || h <= 0) return false;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x + w > (int32_t)scr_w) w = (int32_t)scr_w - x;
    if (y + h > (int32_t)scr_h) h = (int32_t)scr_h - y;

    row_stride  = (uint32_t)(((w * 3) + 3) & ~3);
    pixel_bytes = row_stride * (uint32_t)h;
    file_size   = 54u + pixel_bytes;

    bmp = (uint8_t *)kmalloc(file_size);
    if (bmp == NULL) return false;
    memset(bmp, 0, file_size);

    /* BITMAPFILEHEADER (14 байт) */
    bmp[0] = 'B'; bmp[1] = 'M';
    bmp[2] = (uint8_t)(file_size & 0xFFu);
    bmp[3] = (uint8_t)((file_size >> 8) & 0xFFu);
    bmp[4] = (uint8_t)((file_size >> 16) & 0xFFu);
    bmp[5] = (uint8_t)((file_size >> 24) & 0xFFu);
    bmp[10] = 54u;

    /* BITMAPINFOHEADER (40 байт) */
    bmp[14] = 40u;
    bmp[18] = (uint8_t)(w & 0xFF); bmp[19] = (uint8_t)((w >> 8) & 0xFF);
    bmp[22] = (uint8_t)(h & 0xFF); bmp[23] = (uint8_t)((h >> 8) & 0xFF);
    bmp[26] = 1u;
    bmp[28] = 24u;

    for (yy = 0; yy < h; yy++) {
        int32_t src_y = y + (h - 1 - yy); /* BMP хранится снизу вверх */
        uint8_t *dst_row = bmp + 54u + (uint32_t)yy * row_stride;
        for (xx = 0; xx < w; xx++) {
            uint32_t c = backbuffer[(uint32_t)src_y * scr_w + (uint32_t)(x + xx)];
            dst_row[xx * 3 + 0] = (uint8_t)(c & 0xFFu);
            dst_row[xx * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            dst_row[xx * 3 + 2] = (uint8_t)((c >> 16) & 0xFFu);
        }
    }

    ok = vfs_write_binary_file(vfs_path, bmp, file_size);
    kfree(bmp);
    return ok;
}

void gfx_draw_bsod(const char *lines[], int line_count)
{
    uint32_t y, x, pitch_px;
    int i;
    uint32_t bg = RGB(12, 92, 184);
    if (!gfx_ready || lfb_ptr == NULL) return;
    pitch_px = scr_pitch / 4u;

    for (y = 0u; y < scr_h; y++) {
        uint32_t *row = lfb_ptr + y * pitch_px;
        for (x = 0u; x < scr_w; x++) row[x] = bg;
    }

    for (i = 0; i < line_count; i++) {
        const char *s = lines[i];
        int32_t px = 72;
        int32_t py = 72 + i * (FONT_HEIGHT + 4);
        if (py + FONT_HEIGHT >= (int32_t)scr_h) break;
        while (*s != '\0') {
            uint8_t ch = gfx_next_cp866_char(&s);
            const uint8_t *packed = font_aa_10x18[ch];
            int32_t rr, cc;
            for (rr = 0; rr < FONT_HEIGHT; rr++) {
                uint32_t *row = lfb_ptr + (uint32_t)(py + rr) * pitch_px;
                for (cc = 0; cc < FONT_WIDTH; cc += 2) {
                    uint8_t bv = packed[(rr * FONT_WIDTH + cc) >> 1];
                    if ((bv >> 4) >= 6u && px + cc < (int32_t)scr_w) row[px + cc] = COLOR_WHITE;
                    if ((bv & 0xFu) >= 6u && px + cc + 1 < (int32_t)scr_w) row[px + cc + 1] = COLOR_WHITE;
                }
            }
            px += FONT_WIDTH;
        }
    }
}
