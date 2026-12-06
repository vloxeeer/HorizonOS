/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * apps/app_terminal.c — Интерактивный терминал (история, Tab, 28+ команд)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "vfs.h"
#include "pmm.h"
#include "pci.h"
#include "timer.h"
#include "rtc.h"
#include "net.h"
#include "audio.h"
#include "task.h"
#include "io.h"
#include "kheap.h"
#include "string.h"

#define TERM_LINES 36
#define TERM_COLS  88
#define HIST_MAX   16

typedef struct {
    wm_window_t *win;
    char         lines[TERM_LINES][TERM_COLS];
    int32_t      line_count;
    char         input[128];
    size_t       in_len;
    char         cwd[VFS_PATH_MAX];
    char         history[HIST_MAX][128];
    int32_t      hist_count;
    int32_t      hist_nav;
} term_state_t;

static void term_print(term_state_t *st, const char *s)
{
    int32_t i;
    if (st->line_count >= TERM_LINES - 2) {
        for (i = 1; i < st->line_count; i++) strcpy(st->lines[i - 1], st->lines[i]);
        st->line_count--;
    }
    strncpy(st->lines[st->line_count], s, TERM_COLS - 1u);
    st->lines[st->line_count][TERM_COLS - 1u] = '\0';
    st->line_count++;
}

static void term_exec(term_state_t *st, const char *raw)
{
    char cmd_buf[128], prompt_echo[120];
    char *cmd, *arg;

    ksnprintf(prompt_echo, sizeof(prompt_echo), "%s> %s", st->cwd, raw);
    term_print(st, prompt_echo);

    strncpy(cmd_buf, raw, sizeof(cmd_buf) - 1u);
    cmd_buf[sizeof(cmd_buf) - 1u] = '\0';
    cmd = strtrim(cmd_buf);
    if (cmd[0] == '\0') return;

    if (st->hist_count < HIST_MAX) strcpy(st->history[st->hist_count++], cmd);
    st->hist_nav = st->hist_count;

    arg = strchr(cmd, ' ');
    if (arg != NULL) { *arg++ = '\0'; arg = strtrim(arg); }

    if (strcmp(cmd, "clear") == 0) { st->line_count = 0; }
    else if (strcmp(cmd, "help") == 0) {
        term_print(st, "FS: ls, cd, pwd, cat, mkdir, touch, write, rm, cp, sync, sfc, notepad");
        term_print(st, "Sys: uname, uptime, date, free, ps, lspci, cpuinfo, beep, clear, reboot, shutdown, exit");
        term_print(st, "Net: ifconfig, dhcp, ping <ip>, nslookup <host>, wget <http://...>");
    } else if (strcmp(cmd, "pwd") == 0) {
        term_print(st, st->cwd);
    } else if (strcmp(cmd, "uname") == 0) {
        term_print(st, "HorizonOS 2.0.0 Aurora Fluent Edition (i686 x86-32)");
    } else if (strcmp(cmd, "uptime") == 0) {
        char b[64];
        ksnprintf(b, sizeof(b), "Uptime: %u ms (%u sec)", timer_get_uptime_ms(), timer_get_uptime_ms() / 1000u);
        term_print(st, b);
    } else if (strcmp(cmd, "date") == 0) {
        rtc_time_t rt; char b[48];
        rtc_read(&rt);
        ksnprintf(b, sizeof(b), "%04u-%02u-%02u %02u:%02u:%02u",
                  rt.year, rt.month, rt.day, rt.hour, rt.minute, rt.second);
        term_print(st, b);
    } else if (strcmp(cmd, "free") == 0) {
        kheap_stats_t ks;
        char b[88];
        kheap_get_stats(&ks);
        ksnprintf(b, sizeof(b), "RAM: %u MB total | %u MB used | %u MB free | Heap: %u KB",
                  pmm_get_total_memory() / (1024u * 1024u), pmm_get_used_memory() / (1024u * 1024u),
                  pmm_get_free_memory() / (1024u * 1024u), ks.used_size / 1024u);
        term_print(st, b);
    } else if (strcmp(cmd, "ps") == 0) {
        task_info_t list[16];
        uint32_t cnt = task_list_snapshot(list, 16u), i;
        for (i = 0u; i < cnt; i++) {
            char b[64];
            ksnprintf(b, sizeof(b), "PID %u  %-20s  ticks=%u", list[i].id, list[i].name, list[i].cpu_ticks);
            term_print(st, b);
        }
    } else if (strcmp(cmd, "lspci") == 0) {
        uint32_t i;
        for (i = 0u; i < pci_get_device_count(); i++) {
            const pci_device_t *d = pci_get_device(i);
            if (d != NULL) {
                char b[88];
                ksnprintf(b, sizeof(b), "%02X:%02X.%u  %04X:%04X  %s (%s)",
                          d->bus, d->slot, d->func, d->vendor_id, d->device_id,
                          pci_vendor_name(d->vendor_id), pci_class_name(d->class_code, d->subclass));
                term_print(st, b);
            }
        }
    } else if (strcmp(cmd, "cpuinfo") == 0) {
        uint32_t eax, ebx, ecx, edx;
        char vendor[16], b[80];
        cpuid(0u, &eax, &ebx, &ecx, &edx);
        memcpy(vendor, &ebx, 4u); memcpy(vendor + 4, &edx, 4u); memcpy(vendor + 8, &ecx, 4u);
        vendor[12] = '\0';
        ksnprintf(b, sizeof(b), "CPU Vendor: %s | SSE2: %s",
                  vendor, simd_is_sse2_supported() ? "Enabled" : "No");
        term_print(st, b);
    } else if (strcmp(cmd, "ls") == 0) {
        char p[VFS_PATH_MAX], line[TERM_COLS];
        vfs_node_t *d, *c;
        uint32_t idx = 0u;
        vfs_resolve_path(st->cwd, arg ? arg : ".", p, sizeof(p));
        d = vfs_find(p);
        if (d == NULL) { term_print(st, "Directory not found."); return; }
        line[0] = '\0';
        while ((c = vfs_readdir(d, idx++)) != NULL) {
            strlcat(line, c->name, sizeof(line));
            strlcat(line, c->type == VFS_DIR ? "/  " : "  ", sizeof(line));
        }
        term_print(st, line[0] ? line : "(empty)");
    } else if (strcmp(cmd, "cd") == 0) {
        char p[VFS_PATH_MAX];
        vfs_node_t *d;
        vfs_resolve_path(st->cwd, arg ? arg : "/home", p, sizeof(p));
        d = vfs_find(p);
        if (d != NULL && d->type == VFS_DIR) strcpy(st->cwd, p);
        else term_print(st, "Invalid directory.");
    } else if (strcmp(cmd, "cat") == 0 && arg != NULL) {
        char p[VFS_PATH_MAX], buf[512];
        vfs_resolve_path(st->cwd, arg, p, sizeof(p));
        if (vfs_read_text_file(p, buf, sizeof(buf)) >= 0) term_print(st, buf);
        else term_print(st, "Cannot read file.");
    } else if (strcmp(cmd, "mkdir") == 0 && arg != NULL) {
        char p[VFS_PATH_MAX];
        vfs_resolve_path(st->cwd, arg, p, sizeof(p));
        term_print(st, vfs_mkdir(p) != NULL ? "Directory created." : "Failed.");
    } else if (strcmp(cmd, "touch") == 0 && arg != NULL) {
        char p[VFS_PATH_MAX];
        vfs_resolve_path(st->cwd, arg, p, sizeof(p));
        term_print(st, vfs_write_text_file(p, "") ? "File created." : "Failed.");
    } else if (strcmp(cmd, "write") == 0 && arg != NULL) {
        char *sp = strchr(arg, ' ');
        if (sp != NULL) {
            char p[VFS_PATH_MAX];
            *sp++ = '\0';
            vfs_resolve_path(st->cwd, arg, p, sizeof(p));
            term_print(st, vfs_write_text_file(p, sp) ? "Written." : "Write failed.");
        }
    } else if (strcmp(cmd, "rm") == 0 && arg != NULL) {
        char p[VFS_PATH_MAX];
        vfs_resolve_path(st->cwd, arg, p, sizeof(p));
        term_print(st, vfs_delete(p) ? "Deleted." : "Delete failed.");
    } else if (strcmp(cmd, "cp") == 0 && arg != NULL) {
        char *sp = strchr(arg, ' ');
        if (sp != NULL) {
            char p1[VFS_PATH_MAX], p2[VFS_PATH_MAX];
            *sp++ = '\0';
            vfs_resolve_path(st->cwd, arg, p1, sizeof(p1));
            vfs_resolve_path(st->cwd, strtrim(sp), p2, sizeof(p2));
            term_print(st, vfs_copy(p1, p2) ? "Copied." : "Copy failed.");
        }
    } else if (strcmp(cmd, "notepad") == 0) {
        char p[VFS_PATH_MAX];
        if (arg != NULL) { vfs_resolve_path(st->cwd, arg, p, sizeof(p)); app_notepad_launch(p); }
        else app_notepad_launch(NULL);
    } else if (strcmp(cmd, "sync") == 0) {
        term_print(st, vfs_sync_to_disk() ? "HorizonFS flushed to ATA disk." : "No ATA disk.");
    } else if (strcmp(cmd, "sfc") == 0) {
        char b[64];
        ksnprintf(b, sizeof(b), "SFC check finished. Repaired: %u", vfs_check_integrity());
        term_print(st, b);
    } else if (strcmp(cmd, "ifconfig") == 0) {
        net_status_t ns; char ip[20], gw[20], b[84];
        net_get_status(&ns);
        net_format_ip(ns.ip, ip, sizeof(ip));
        net_format_ip(ns.gateway, gw, sizeof(gw));
        ksnprintf(b, sizeof(b), "NIC=%s IP=%s GW=%s RX=%u TX=%u",
                  ns.nic_present ? "RTL8139" : "None", ip, gw, ns.rx_packets, ns.tx_packets);
        term_print(st, b);
    } else if (strcmp(cmd, "dhcp") == 0) {
        term_print(st, net_dhcp_renew() ? "DHCP lease renewed." : "DHCP fallback active.");
    } else if (strcmp(cmd, "ping") == 0 && arg != NULL) {
        uint32_t ip = 0u; char b[64];
        if (!net_dns_resolve(arg, &ip)) { term_print(st, "DNS failed."); return; }
        {
            int32_t rtt = net_ping(ip, 1500u);
            if (rtt >= 0) ksnprintf(b, sizeof(b), "Reply from %s: time=%d ms", arg, rtt);
            else ksnprintf(b, sizeof(b), "Request timed out for %s", arg);
            term_print(st, b);
        }
    } else if (strcmp(cmd, "nslookup") == 0 && arg != NULL) {
        uint32_t ip = 0u; char ips[20], b[64];
        if (net_dns_resolve(arg, &ip)) {
            net_format_ip(ip, ips, sizeof(ips));
            ksnprintf(b, sizeof(b), "%s -> %s", arg, ips);
            term_print(st, b);
        } else term_print(st, "DNS resolution failed.");
    } else if (strcmp(cmd, "wget") == 0 && arg != NULL) {
        http_response_t r; char b[80];
        if (net_http_get(arg, &r, NULL, NULL) && r.body != NULL) {
            vfs_write_binary_file("/home/Downloads/wget.out", r.body, r.body_len);
            ksnprintf(b, sizeof(b), "HTTP %d: saved %u bytes to /home/Downloads/wget.out", r.status_code, r.body_len);
            term_print(st, b);
            net_http_free(&r);
        } else { term_print(st, r.error[0] ? r.error : "wget failed."); net_http_free(&r); }
    } else if (strcmp(cmd, "beep") == 0) {
        audio_play_sfx(AUDIO_SND_NOTIFY);
        term_print(st, "Played notification chord.");
    } else if (strcmp(cmd, "echo") == 0) {
        term_print(st, arg ? arg : "");
    } else if (strcmp(cmd, "history") == 0) {
        int32_t i;
        for (i = 0; i < st->hist_count; i++) term_print(st, st->history[i]);
    } else if (strcmp(cmd, "reboot") == 0) { system_reboot(); }
    else if (strcmp(cmd, "shutdown") == 0) { system_shutdown(); }
    else if (strcmp(cmd, "exit") == 0) { wm_close_window(st->win); }
    else { term_print(st, "Unknown command. Type 'help'."); }
}

static void term_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    term_state_t *st = (term_state_t *)win->user_data;
    int32_t i, max_vis, start;
    char prompt[160];

    gfx_fill_rect(cx, cy, cw, ch, RGB(14, 17, 26));
    max_vis = (ch - 32) / 19;
    if (max_vis < 1) max_vis = 1;
    start = (st->line_count > max_vis) ? (st->line_count - max_vis) : 0;

    for (i = start; i < st->line_count; i++) {
        gfx_draw_string(cx + 12, cy + 10 + (i - start) * 19, st->lines[i], RGB(218, 228, 246), 0u);
    }
    ksnprintf(prompt, sizeof(prompt), "%s> %s_", st->cwd, st->input);
    gfx_draw_string(cx + 12, cy + 10 + (st->line_count - start) * 19, prompt, RGB(92, 238, 174), 0u);
}

static void term_key(wm_window_t *win, const key_event_t *ev)
{
    term_state_t *st = (term_state_t *)win->user_data;
    if (!ev->pressed) return;

    if (ev->code == KEY_ENTER) {
        char copy[128];
        strcpy(copy, st->input);
        st->in_len = 0u;
        st->input[0] = '\0';
        term_exec(st, copy);
    } else if (ev->code == KEY_BACKSPACE) {
        if (st->in_len > 0u) st->input[--st->in_len] = '\0';
    } else if (ev->code == KEY_UP) {
        if (st->hist_nav > 0) {
            st->hist_nav--;
            strcpy(st->input, st->history[st->hist_nav]);
            st->in_len = strlen(st->input);
        }
    } else if (ev->code == KEY_DOWN) {
        if (st->hist_nav + 1 < st->hist_count) {
            st->hist_nav++;
            strcpy(st->input, st->history[st->hist_nav]);
            st->in_len = strlen(st->input);
        } else {
            st->hist_nav = st->hist_count;
            st->input[0] = '\0';
            st->in_len = 0u;
        }
    } else if (ev->code == KEY_TAB) {
        static const char *cmds[] = {
            "clear", "cpuinfo", "ifconfig", "lspci", "mkdir", "notepad", "nslookup", "ping",
            "reboot", "shutdown", "uptime", "wget", NULL
        };
        int i;
        for (i = 0; cmds[i] != NULL; i++) {
            if (strncmp(cmds[i], st->input, st->in_len) == 0 && st->in_len > 0u) {
                strcpy(st->input, cmds[i]);
                st->in_len = strlen(st->input);
                break;
            }
        }
    } else if (ev->code == KEY_CHAR && ev->ch >= 0x20u && st->in_len + 1u < sizeof(st->input)) {
        st->input[st->in_len++] = (char)ev->ch;
        st->input[st->in_len] = '\0';
    }
}

static void term_close(wm_window_t *win)
{
    if (win->user_data != NULL) kfree(win->user_data);
}

void app_terminal_launch(void)
{
    term_state_t *st = (term_state_t *)kmalloc(sizeof(term_state_t));
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
    strcpy(st->cwd, "/home");
    term_print(st, "HorizonOS 2.0.0 Terminal (type 'help' for commands, Tab to autocomplete)");
    st->win = wm_create_window("Терминал", 170, 88, 720, 440, RGB(56, 68, 92));
    if (st->win == NULL) { kfree(st); return; }
    st->win->user_data = st;
    st->win->on_paint  = term_paint;
    st->win->on_key    = term_key;
    st->win->on_close  = term_close;
}
