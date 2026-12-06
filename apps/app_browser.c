/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_browser.c — Horizon Browser (HTML-рендерер, HTTP/1.1, загрузки)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "net.h"
#include "vfs.h"
#include "audio.h"
#include "kheap.h"
#include "string.h"

#define BR_MAX_LINES 160
#define BR_MAX_LINKS 24

typedef struct {
    char    text[96];
    uint8_t kind;
    int32_t link_idx;
} br_line_t;

typedef struct {
    wm_window_t *win;
    char         url[192];
    bool         url_focused;
    char         history[8][192];
    int32_t      hist_len;
    int32_t      hist_pos;
    br_line_t    lines[BR_MAX_LINES];
    int32_t      line_count;
    char         links[BR_MAX_LINKS][160];
    int32_t      link_count;
    int32_t      scroll_y;
    char         status[64];
    char        *raw_body;
    uint32_t     raw_len;
} browser_state_t;

static void add_br_line(browser_state_t *st, const char *txt, uint8_t kind, int32_t link_idx)
{
    if (st->line_count >= BR_MAX_LINES) return;
    strncpy(st->lines[st->line_count].text, txt, 95u);
    st->lines[st->line_count].text[95] = '\0';
    st->lines[st->line_count].kind = kind;
    st->lines[st->line_count].link_idx = link_idx;
    st->line_count++;
}

static void parse_html_to_lines(browser_state_t *st, const char *html)
{
    char cur[96];
    size_t clen = 0u;
    uint8_t kind = 0u;
    int32_t cur_link = -1;
    bool in_skip = false;
    const char *p = html;

    st->line_count = 0;
    st->link_count = 0;
    cur[0] = '\0';

    while (*p != '\0' && st->line_count < BR_MAX_LINES - 1) {
        if (*p == '<') {
            const char *end = strchr(p, '>');
            char tag[128];
            size_t tlen;
            if (end == NULL) break;
            tlen = (size_t)(end - p - 1);
            if (tlen >= sizeof(tag)) tlen = sizeof(tag) - 1u;
            memcpy(tag, p + 1, tlen);
            tag[tlen] = '\0';

            if (strncasecmp(tag, "script", 6u) == 0 || strncasecmp(tag, "style", 5u) == 0) in_skip = true;
            else if (strncasecmp(tag, "/script", 7u) == 0 || strncasecmp(tag, "/style", 6u) == 0) in_skip = false;
            else if (strncasecmp(tag, "h1", 2u) == 0) { if (clen > 0u) { add_br_line(st, cur, kind, cur_link); clen = 0u; } kind = 1u; }
            else if (strncasecmp(tag, "h2", 2u) == 0 || strncasecmp(tag, "h3", 2u) == 0) { if (clen > 0u) { add_br_line(st, cur, kind, cur_link); clen = 0u; } kind = 2u; }
            else if (strncasecmp(tag, "/h1", 3u) == 0 || strncasecmp(tag, "/h2", 3u) == 0 ||
                     strncasecmp(tag, "/h3", 3u) == 0 || strncasecmp(tag, "p", 1u) == 0 ||
                     strncasecmp(tag, "/p", 2u) == 0 || strncasecmp(tag, "br", 2u) == 0 ||
                     strncasecmp(tag, "li", 2u) == 0 || strncasecmp(tag, "/div", 4u) == 0) {
                if (clen > 0u) { add_br_line(st, cur, kind, cur_link); clen = 0u; cur[0] = '\0'; }
                kind = 0u;
                if (strncasecmp(tag, "li", 2u) == 0) { strcpy(cur, " * "); clen = 3u; }
            } else if (tag[0] == 'a' || tag[0] == 'A') {
                const char *hf = strcasestr(tag, "href=");
                if (hf != NULL && st->link_count < BR_MAX_LINKS) {
                    const char *q1 = hf + 5;
                    char quote = (*q1 == '"' || *q1 == '\'') ? *q1++ : ' ';
                    const char *q2 = q1;
                    size_t ulen;
                    while (*q2 != '\0' && *q2 != quote && *q2 != ' ') q2++;
                    ulen = (size_t)(q2 - q1);
                    if (ulen >= sizeof(st->links[0])) ulen = sizeof(st->links[0]) - 1u;
                    memcpy(st->links[st->link_count], q1, ulen);
                    st->links[st->link_count][ulen] = '\0';
                    cur_link = st->link_count++;
                    kind = 3u;
                }
            } else if (strncasecmp(tag, "/a", 2u) == 0) {
                if (clen > 0u) { add_br_line(st, cur, kind, cur_link); clen = 0u; cur[0] = '\0'; }
                cur_link = -1; kind = 0u;
            }
            p = end + 1;
            continue;
        }
        if (!in_skip) {
            char ch = *p;
            if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
            if (ch == '&') {
                if (strncmp(p, "&amp;", 5u) == 0) { ch = '&'; p += 4; }
                else if (strncmp(p, "&lt;", 4u) == 0) { ch = '<'; p += 3; }
                else if (strncmp(p, "&gt;", 4u) == 0) { ch = '>'; p += 3; }
                else if (strncmp(p, "&nbsp;", 6u) == 0) { ch = ' '; p += 5; }
                else if (strncmp(p, "&quot;", 6u) == 0) { ch = '"'; p += 5; }
            }
            if (!(ch == ' ' && (clen == 0u || cur[clen - 1u] == ' '))) {
                if (clen >= 78u && ch == ' ') {
                    cur[clen] = '\0';
                    add_br_line(st, cur, kind, cur_link);
                    clen = 0u; cur[0] = '\0';
                } else if (clen < 90u) {
                    cur[clen++] = ch;
                    cur[clen] = '\0';
                }
            }
        }
        p++;
    }
    if (clen > 0u) add_br_line(st, cur, kind, cur_link);
}

static void browser_navigate(browser_state_t *st, const char *url, bool push_hist)
{
    st->scroll_y = 0;
    if (url != st->url) {
        strncpy(st->url, url, sizeof(st->url) - 1u);
        st->url[sizeof(st->url) - 1u] = '\0';
    }
    if (push_hist && st->hist_len < 8) {
        strcpy(st->history[st->hist_len], st->url);
        st->hist_pos = st->hist_len;
        st->hist_len++;
    }
    if (st->raw_body != NULL) { kfree(st->raw_body); st->raw_body = NULL; st->raw_len = 0u; }

    if (strcmp(st->url, "horizon://home") == 0) {
        net_status_t ns;
        char ip_s[24], html[1024];
        net_get_status(&ns);
        net_format_ip(ns.ip, ip_s, sizeof(ip_s));
        ksnprintf(html, sizeof(html),
                  "<h1>Horizon Browser 2.0</h1>"
                  "<p>Welcome to HorizonOS 2.0.0 Aurora Fluent Edition!</p>"
                  "<p>Network Adapter: %s | Local IP: %s</p>"
                  "<h2>Quick Bookmarks</h2>"
                  "<li><a href=\"horizon://docs\">HorizonOS 2.0 Documentation</a></li>"
                  "<li><a href=\"http://example.com/\">http://example.com/ (HTTP Live Test)</a></li>"
                  "<li><a href=\"http://neverssl.com/\">http://neverssl.com/ (Plain HTTP)</a></li>",
                  ns.nic_present ? "Realtek RTL8139 Online" : "Offline", ip_s);
        parse_html_to_lines(st, html);
        strcpy(st->status, "Local page loaded");
        return;
    }

    if (strcmp(st->url, "horizon://docs") == 0) {
        static const char *docs_html =
            "<h1>HorizonOS 2.0.0 Architecture Guide</h1>"
            "<h2>Shortcuts</h2>"
            "<li>[Win] - Open Fluent Start Menu</li>"
            "<li>[Alt+Tab] - Switch Active Windows</li>"
            "<li>[Alt+F4] - Close Focused Window</li>"
            "<li>[Ctrl+Shift+Esc] - Open Task Manager</li>"
            "<li>[PrtSc] - Save Screenshot to /home/Pictures/</li>"
            "<h2>Storage & Packages</h2>"
            "<p>Use Horizon Store to install .hpkg modules into /apps/ and Explorer to sync to ATA disk.</p>"
            "<p><a href=\"horizon://home\">Return to Home Page</a></p>";
        parse_html_to_lines(st, docs_html);
        strcpy(st->status, "Documentation loaded");
        return;
    }

    {
        http_response_t resp;
        strcpy(st->status, "Connecting...");
        if (net_http_get(st->url, &resp, NULL, NULL) && resp.body != NULL) {
            st->raw_body = (char *)kmalloc(resp.body_len + 1u);
            if (st->raw_body != NULL) {
                memcpy(st->raw_body, resp.body, resp.body_len);
                st->raw_body[resp.body_len] = '\0';
                st->raw_len = resp.body_len;
            }
            parse_html_to_lines(st, (const char *)resp.body);
            ksnprintf(st->status, sizeof(st->status), "HTTP %d (%u bytes)",
                      resp.status_code, resp.body_len);
            net_http_free(&resp);
        } else {
            char err_html[320];
            ksnprintf(err_html, sizeof(err_html),
                      "<h1>Connection Error</h1><p>%s</p>"
                      "<p>Tip: Ensure VirtualBox network is NAT with RTL8139 enabled.</p>"
                      "<p><a href=\"horizon://home\">Back to horizon://home</a></p>",
                      resp.error[0] ? resp.error : "Unable to load HTTP resource.");
            parse_html_to_lines(st, err_html);
            strncpy(st->status, resp.error, sizeof(st->status) - 1u);
            net_http_free(&resp);
        }
    }
}

static void browser_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    browser_state_t *st = (browser_state_t *)win->user_data;
    const gfx_palette_t *pal = gfx_palette();
    int32_t i, y;

    gfx_fill_rect(cx, cy, cw, ch, pal->win_surface);
    gfx_fill_rect(cx, cy, cw, 44, pal->title_bg);
    gfx_fill_rounded_rect_aa(cx + 8,  cy + 8, 28, 28, 6, pal->control_bg);
    gfx_draw_string(cx + 16, cy + 13, "<", pal->text_primary, 0u);

    gfx_fill_rounded_rect_aa(cx + 42, cy + 8, 28, 28, 6, pal->control_bg);
    gfx_draw_string(cx + 50, cy + 13, "H", pal->text_primary, 0u);

    gfx_fill_rounded_rect_aa(cx + 78, cy + 8, cw - 230, 28, 6, pal->win_bg);
    gfx_draw_rounded_rect_aa(cx + 78, cy + 8, cw - 230, 28, 6,
                             st->url_focused ? pal->accent : pal->win_border);
    gfx_draw_string(cx + 86, cy + 13, st->url, pal->text_primary, 0u);

    gfx_fill_rounded_rect_aa(cx + cw - 144, cy + 8, 56, 28, 6, pal->accent);
    gfx_draw_string(cx + cw - 134, cy + 13, "Go", COLOR_WHITE, 0u);

    gfx_fill_rounded_rect_aa(cx + cw - 80, cy + 8, 72, 28, 6, pal->control_bg);
    gfx_draw_string(cx + cw - 72, cy + 13, "Save", pal->text_primary, 0u);

    y = cy + 56 - st->scroll_y;
    for (i = 0; i < st->line_count; i++) {
        if (y + 22 > cy + 44 && y < cy + ch - 24) {
            uint32_t col = pal->text_primary;
            if (st->lines[i].kind == 1u) col = pal->accent;
            else if (st->lines[i].kind == 2u) col = RGB(76, 198, 212);
            else if (st->lines[i].kind == 3u) col = RGB(92, 168, 255);
            gfx_draw_string(cx + 18, y, st->lines[i].text, col, 0u);
        }
        y += (st->lines[i].kind == 1u) ? 28 : 21;
    }

    gfx_fill_rect(cx, cy + ch - 24, cw, 24, pal->title_bg);
    gfx_draw_string(cx + 10, cy + ch - 20, st->status, pal->text_secondary, 0u);
}

static void browser_mouse_down(wm_window_t *win, int32_t mx, int32_t my, uint8_t btn)
{
    browser_state_t *st = (browser_state_t *)win->user_data;
    int32_t cw = win->w - 2;
    if (btn != WM_MOUSE_LEFT) return;

    st->url_focused = false;
    if (my >= 8 && my < 36) {
        if (mx >= 8 && mx < 36) {
            if (st->hist_pos > 0) {
                st->hist_pos--;
                browser_navigate(st, st->history[st->hist_pos], false);
            }
        } else if (mx >= 42 && mx < 70) {
            browser_navigate(st, "horizon://home", true);
        } else if (mx >= 78 && mx < cw - 152) {
            st->url_focused = true;
        } else if (mx >= cw - 144 && mx < cw - 88) {
            browser_navigate(st, st->url, true);
        } else if (mx >= cw - 80 && mx < cw - 8) {
            const char *data = st->raw_body ? st->raw_body : st->url;
            uint32_t dlen = st->raw_body ? st->raw_len : (uint32_t)strlen(st->url);
            if (vfs_write_binary_file("/home/Downloads/page.html", data, dlen)) {
                strcpy(st->status, "Saved to /home/Downloads/page.html");
                wm_notify("Download complete", "/home/Downloads/page.html");
            }
        }
        return;
    }

    {
        int32_t y = 56 - st->scroll_y;
        int32_t i;
        for (i = 0; i < st->line_count; i++) {
            int32_t lh = (st->lines[i].kind == 1u) ? 28 : 21;
            if (my >= y && my < y + lh && st->lines[i].link_idx >= 0 &&
                st->lines[i].link_idx < st->link_count) {
                audio_play_sfx(AUDIO_SND_CLICK);
                browser_navigate(st, st->links[st->lines[i].link_idx], true);
                return;
            }
            y += lh;
        }
    }
}

static void browser_scroll(wm_window_t *win, int32_t delta)
{
    browser_state_t *st = (browser_state_t *)win->user_data;
    st->scroll_y -= delta * 28;
    if (st->scroll_y < 0) st->scroll_y = 0;
}

static void browser_key(wm_window_t *win, const key_event_t *ev)
{
    browser_state_t *st = (browser_state_t *)win->user_data;
    if (!ev->pressed) return;
    if (st->url_focused) {
        size_t l = strlen(st->url);
        if (ev->code == KEY_ENTER) {
            st->url_focused = false;
            browser_navigate(st, st->url, true);
        } else if (ev->code == KEY_BACKSPACE && l > 0u) {
            st->url[l - 1u] = '\0';
        } else if (ev->code == KEY_CHAR && ev->ch >= 0x20u && l + 1u < sizeof(st->url)) {
            st->url[l] = (char)ev->ch;
            st->url[l + 1u] = '\0';
        }
        return;
    }
    if (ev->code == KEY_DOWN) { st->scroll_y += 28; }
    if (ev->code == KEY_UP && st->scroll_y >= 28) { st->scroll_y -= 28; }
    if (ev->code == KEY_PAGE_DOWN) { st->scroll_y += 120; }
    if (ev->code == KEY_PAGE_UP) { st->scroll_y = (st->scroll_y > 120) ? (st->scroll_y - 120) : 0; }
}

static void browser_close(wm_window_t *win)
{
    browser_state_t *st = (browser_state_t *)win->user_data;
    if (st != NULL) {
        if (st->raw_body != NULL) kfree(st->raw_body);
        kfree(st);
    }
}

void app_browser_launch(const char *initial_url)
{
    browser_state_t *st = (browser_state_t *)kmalloc(sizeof(browser_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    st->win = wm_create_window("Horizon Browser", 110, 50, 760, 500, RGB(48, 152, 255));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data     = st;
    st->win->on_paint      = browser_paint;
    st->win->on_mouse_down = browser_mouse_down;
    st->win->on_scroll     = browser_scroll;
    st->win->on_key        = browser_key;
    st->win->on_close      = browser_close;
    browser_navigate(st, initial_url ? initial_url : "horizon://home", true);
}
