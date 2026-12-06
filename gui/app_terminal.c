/*
 * HorizonOS v1.0 "Aurora"
 * gui/app_terminal.c — Эмулятор терминала Horizon Terminal (25+ команд)
 */

#include "apps.h"
#include "wm.h"
#include "graphics.h"
#include "kheap.h"
#include "string.h"
#include "keyboard.h"
#include "timer.h"
#include "rtc.h"
#include "pmm.h"
#include "pci.h"
#include "ata.h"
#include "task.h"
#include "vfs.h"
#include "speaker.h"
#include "serial.h"

#define TERM_MAX_LINES  180u
#define TERM_LINE_LEN   104u
#define TERM_INPUT_MAX  128u
#define TERM_HIST_MAX   24u

#define TERM_BG         RGB(13, 18, 28)
#define TERM_FG         RGB(224, 232, 245)
#define TERM_PROMPT_COL RGB(82, 238, 168)
#define TERM_INFO_COL   RGB(110, 200, 255)
#define TERM_WARN_COL   RGB(255, 208, 92)
#define TERM_ERR_COL    RGB(255, 112, 118)

typedef struct {
    char     lines[TERM_MAX_LINES][TERM_LINE_LEN];
    uint32_t colors[TERM_MAX_LINES];
    uint32_t line_count;
    int32_t  scroll_offset; /* Смещение от конца (0 = внизу) */

    char     input[TERM_INPUT_MAX];
    uint32_t input_len;
    uint32_t cursor_pos;

    char     history[TERM_HIST_MAX][TERM_INPUT_MAX];
    uint32_t hist_count;
    int32_t  hist_browse;

    char     cwd[VFS_PATH_MAX];
} terminal_state_t;

static inline void cpuid_query(uint32_t leaf, uint32_t *eax, uint32_t *ebx,
                               uint32_t *ecx, uint32_t *edx)
{
    __asm__ volatile ("cpuid"
                      : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                      : "a"(leaf), "c"(0u));
}

static void get_cpu_brand(char *out_vendor, char *out_brand)
{
    uint32_t eax, ebx, ecx, edx;
    uint32_t max_ext;

    cpuid_query(0u, &eax, &ebx, &ecx, &edx);
    memcpy(out_vendor + 0, &ebx, 4u);
    memcpy(out_vendor + 4, &edx, 4u);
    memcpy(out_vendor + 8, &ecx, 4u);
    out_vendor[12] = '\0';

    cpuid_query(0x80000000u, &max_ext, &ebx, &ecx, &edx);
    if (max_ext >= 0x80000004u) {
        uint32_t *dst = (uint32_t *)out_brand;
        uint32_t i;
        for (i = 0u; i < 3u; i++) {
            cpuid_query(0x80000002u + i, &dst[i * 4u + 0u], &dst[i * 4u + 1u],
                        &dst[i * 4u + 2u], &dst[i * 4u + 3u]);
        }
        out_brand[48] = '\0';
        /* Убираем ведущие пробелы из brand string Intel */
        while (out_brand[0] == ' ') {
            memmove(out_brand, out_brand + 1, strlen(out_brand));
        }
    } else {
        strcpy(out_brand, out_vendor);
    }
}

static void term_push_raw_line(terminal_state_t *st, const char *line, uint32_t color)
{
    uint32_t i;
    if (st->line_count >= TERM_MAX_LINES) {
        for (i = 1u; i < TERM_MAX_LINES; i++) {
            memcpy(st->lines[i - 1u], st->lines[i], TERM_LINE_LEN);
            st->colors[i - 1u] = st->colors[i];
        }
        st->line_count = TERM_MAX_LINES - 1u;
    }
    strncpy(st->lines[st->line_count], line, TERM_LINE_LEN - 1u);
    st->lines[st->line_count][TERM_LINE_LEN - 1u] = '\0';
    st->colors[st->line_count] = color;
    st->line_count++;
    st->scroll_offset = 0;
}

static void term_print(terminal_state_t *st, const char *text, uint32_t color)
{
    char buf[TERM_LINE_LEN];
    size_t pos = 0u;
    const char *p = text;

    if (text == NULL) return;

    while (*p != '\0') {
        if (*p == '\r') {
            p++;
            continue;
        }
        if (*p == '\n') {
            buf[pos] = '\0';
            term_push_raw_line(st, buf, color);
            pos = 0u;
            p++;
            continue;
        }
        buf[pos++] = *p++;
        if (pos >= TERM_LINE_LEN - 1u) {
            buf[pos] = '\0';
            term_push_raw_line(st, buf, color);
            pos = 0u;
        }
    }
    if (pos > 0u || text[0] == '\0') {
        buf[pos] = '\0';
        term_push_raw_line(st, buf, color);
    }
}

static void term_printf(terminal_state_t *st, uint32_t color, const char *fmt, ...)
{
    char tmp[512];
    va_list args;
    va_start(args, fmt);
    kvsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    term_print(st, tmp, color);
}

static int parse_args(char *line, char *argv[], int max_args)
{
    int argc = 0;
    char *p = line;

    while (*p != '\0' && argc < max_args) {
        while (*p == ' ' || *p == '\t') {
            *p++ = '\0';
        }
        if (*p == '\0') break;

        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p != '\0' && *p != '"') p++;
            if (*p == '"') *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t') p++;
        }
    }
    return argc;
}

static const char *task_state_str(task_state_t s)
{
    switch (s) {
        case TASK_READY:      return "READY  ";
        case TASK_RUNNING:    return "RUNNING";
        case TASK_SLEEPING:   return "SLEEP  ";
        case TASK_TERMINATED: return "ZOMBIE ";
        default:              return "UNKNOWN";
    }
}

static void cmd_neofetch(terminal_state_t *st)
{
    char vendor[16], brand[64];
    uint32_t total_mb = pmm_get_total_memory() / (1024u * 1024u);
    uint32_t used_mb  = pmm_get_used_memory() / (1024u * 1024u);
    uint32_t sec = timer_get_uptime_sec();
    uint32_t m = sec / 60u, s = sec % 60u, h = m / 60u;
    m %= 60u;

    get_cpu_brand(vendor, brand);

    term_print(st, "     _   _            _                 ___  ____  ", TERM_INFO_COL);
    term_printf(st, TERM_INFO_COL, "    | | | | ___  _ __(_)_______  _ __  / _ \\/ ___|   OS: HorizonOS v1.0 \"Aurora\"");
    term_printf(st, TERM_INFO_COL, "    | |_| |/ _ \\| '__| |_  / _ \\| '_ \\| | | \\___ \\   Arch: x86 (i686 Protected Mode)");
    term_printf(st, TERM_INFO_COL, "    |  _  | (_) | |  | |/ / (_) | | | | |_| |___) |  CPU: %s", brand);
    term_printf(st, TERM_INFO_COL, "    |_| |_|\\___/|_|  |_/___\\___/|_| |_|\\___/|____/   RAM: %u MB / %u MB", used_mb, total_mb);
    term_printf(st, TERM_PROMPT_COL, "                                                     Video: %ux%ux%u LFB",
                gfx_get_width(), gfx_get_height(), gfx_get_bpp());
    term_printf(st, TERM_PROMPT_COL, "                                                     Uptime: %02u:%02u:%02u | PCI: %u dev",
                h, m, s, pci_get_device_count());
}

static void term_exec_command(terminal_state_t *st, const char *raw_cmd)
{
    char copy[TERM_INPUT_MAX];
    char *argv[16];
    int argc;
    char prompt_line[160];

    ksnprintf(prompt_line, sizeof(prompt_line), "aurora@horizon:%s$ %s", st->cwd, raw_cmd);
    term_print(st, prompt_line, TERM_PROMPT_COL);

    strncpy(copy, raw_cmd, sizeof(copy) - 1u);
    copy[sizeof(copy) - 1u] = '\0';

    argc = parse_args(copy, argv, 16);
    if (argc == 0) {
        return;
    }

    /* Сохраняем в историю */
    if (st->hist_count == 0u || strcmp(st->history[st->hist_count - 1u], raw_cmd) != 0) {
        if (st->hist_count >= TERM_HIST_MAX) {
            uint32_t i;
            for (i = 1u; i < TERM_HIST_MAX; i++) {
                memcpy(st->history[i - 1u], st->history[i], TERM_INPUT_MAX);
            }
            st->hist_count = TERM_HIST_MAX - 1u;
        }
        strncpy(st->history[st->hist_count], raw_cmd, TERM_INPUT_MAX - 1u);
        st->history[st->hist_count][TERM_INPUT_MAX - 1u] = '\0';
        st->hist_count++;
    }
    st->hist_browse = -1;

    if (strcmp(argv[0], "help") == 0) {
        term_print(st, "Available commands (Horizon Terminal):", TERM_INFO_COL);
        term_print(st, "  help, clear, neofetch, sysinfo, uname, whoami", TERM_FG);
        term_print(st, "  ls [dir], cd <dir>, pwd, cat <file>, touch <file>", TERM_FG);
        term_print(st, "  mkdir <dir>, rm <path>, write <file> <text>, cp <a> <b>", TERM_FG);
        term_print(st, "  echo <text>, date, uptime, mem, disk, lspci", TERM_FG);
        term_print(st, "  ps, kill <pid>, beep [freq] [ms], dmesg", TERM_FG);
        term_print(st, "  panic (test BSOD), reboot, shutdown", TERM_WARN_COL);
    } else if (strcmp(argv[0], "clear") == 0) {
        st->line_count = 0u;
        st->scroll_offset = 0;
    } else if (strcmp(argv[0], "neofetch") == 0 || strcmp(argv[0], "sysinfo") == 0) {
        cmd_neofetch(st);
    } else if (strcmp(argv[0], "uname") == 0) {
        term_print(st, "HorizonOS 1.0 Aurora i686 x86-multiboot", TERM_FG);
    } else if (strcmp(argv[0], "whoami") == 0) {
        term_print(st, "aurora (kernel ring-0 administrator)", TERM_FG);
    } else if (strcmp(argv[0], "pwd") == 0) {
        term_print(st, st->cwd, TERM_FG);
    } else if (strcmp(argv[0], "cd") == 0) {
        const char *target = (argc >= 2) ? argv[1] : "/home";
        char resolved[VFS_PATH_MAX];
        vfs_node_t *node;
        if (!vfs_resolve_path(st->cwd, target, resolved, sizeof(resolved))) {
            term_print(st, "cd: invalid path", TERM_ERR_COL);
            return;
        }
        node = vfs_find(resolved);
        if (node == NULL) {
            term_printf(st, TERM_ERR_COL, "cd: %s: no such directory", target);
        } else if (node->type != VFS_DIR) {
            term_printf(st, TERM_ERR_COL, "cd: %s: not a directory", target);
        } else {
            strcpy(st->cwd, resolved);
        }
    } else if (strcmp(argv[0], "ls") == 0) {
        const char *target = (argc >= 2) ? argv[1] : st->cwd;
        char resolved[VFS_PATH_MAX];
        vfs_node_t *dir;
        uint32_t i = 0u;
        vfs_node_t *child;
        if (!vfs_resolve_path(st->cwd, target, resolved, sizeof(resolved))) {
            term_print(st, "ls: invalid path", TERM_ERR_COL);
            return;
        }
        dir = vfs_find(resolved);
        if (dir == NULL) {
            term_printf(st, TERM_ERR_COL, "ls: %s: not found", target);
            return;
        }
        if (dir->type == VFS_FILE) {
            term_printf(st, TERM_FG, "  FILE  %8u  %s", dir->size, dir->name);
            return;
        }
        while ((child = vfs_readdir(dir, i++)) != NULL) {
            if (child->type == VFS_DIR) {
                term_printf(st, TERM_INFO_COL, "  <DIR>        %s/", child->name);
            } else {
                term_printf(st, TERM_FG, "  FILE  %6u  %s", child->size, child->name);
            }
        }
        if (i == 1u) {
            term_print(st, "  (empty directory)", COLOR_GRAY);
        }
    } else if (strcmp(argv[0], "cat") == 0) {
        char resolved[VFS_PATH_MAX];
        vfs_file_t *f;
        char *buf;
        ssize_t n;
        if (argc < 2) {
            term_print(st, "usage: cat <file>", TERM_WARN_COL);
            return;
        }
        if (!vfs_resolve_path(st->cwd, argv[1], resolved, sizeof(resolved))) {
            term_print(st, "cat: invalid path", TERM_ERR_COL);
            return;
        }
        f = vfs_open(resolved, VFS_O_READ);
        if (f == NULL) {
            term_printf(st, TERM_ERR_COL, "cat: cannot open '%s'", argv[1]);
            return;
        }
        buf = (char *)kmalloc(f->node->size + 1u);
        if (buf != NULL) {
            n = vfs_read(f, 0u, f->node->size, buf);
            if (n > 0) {
                buf[n] = '\0';
                term_print(st, buf, TERM_FG);
            }
            kfree(buf);
        }
        vfs_close(f);
    } else if (strcmp(argv[0], "touch") == 0) {
        char resolved[VFS_PATH_MAX];
        if (argc < 2) {
            term_print(st, "usage: touch <file>", TERM_WARN_COL);
            return;
        }
        if (vfs_resolve_path(st->cwd, argv[1], resolved, sizeof(resolved)) &&
            vfs_create(resolved) != NULL) {
            term_printf(st, TERM_INFO_COL, "Created file: %s", resolved);
        } else {
            term_print(st, "touch: failed to create file", TERM_ERR_COL);
        }
    } else if (strcmp(argv[0], "mkdir") == 0) {
        char resolved[VFS_PATH_MAX];
        if (argc < 2) {
            term_print(st, "usage: mkdir <dir>", TERM_WARN_COL);
            return;
        }
        if (vfs_resolve_path(st->cwd, argv[1], resolved, sizeof(resolved)) &&
            vfs_mkdir(resolved) != NULL) {
            term_printf(st, TERM_INFO_COL, "Created directory: %s", resolved);
        } else {
            term_print(st, "mkdir: failed to create directory", TERM_ERR_COL);
        }
    } else if (strcmp(argv[0], "rm") == 0) {
        char resolved[VFS_PATH_MAX];
        if (argc < 2) {
            term_print(st, "usage: rm <path>", TERM_WARN_COL);
            return;
        }
        if (vfs_resolve_path(st->cwd, argv[1], resolved, sizeof(resolved)) &&
            vfs_delete(resolved)) {
            term_printf(st, TERM_WARN_COL, "Removed: %s", resolved);
        } else {
            term_print(st, "rm: failed (missing or non-empty dir)", TERM_ERR_COL);
        }
    } else if (strcmp(argv[0], "write") == 0) {
        char resolved[VFS_PATH_MAX];
        char data[TERM_INPUT_MAX];
        int i;
        if (argc < 3) {
            term_print(st, "usage: write <file> <text...>", TERM_WARN_COL);
            return;
        }
        data[0] = '\0';
        for (i = 2; i < argc; i++) {
            if (i > 2) strlcat(data, " ", sizeof(data));
            strlcat(data, argv[i], sizeof(data));
        }
        strlcat(data, "\n", sizeof(data));
        if (vfs_resolve_path(st->cwd, argv[1], resolved, sizeof(resolved)) &&
            vfs_write_text_file(resolved, data)) {
            term_printf(st, TERM_INFO_COL, "Wrote %u bytes to %s", (uint32_t)strlen(data), resolved);
        } else {
            term_print(st, "write: failed", TERM_ERR_COL);
        }
    } else if (strcmp(argv[0], "cp") == 0) {
        char src_p[VFS_PATH_MAX], dst_p[VFS_PATH_MAX];
        vfs_file_t *sf, *df;
        if (argc < 3) {
            term_print(st, "usage: cp <src> <dst>", TERM_WARN_COL);
            return;
        }
        if (!vfs_resolve_path(st->cwd, argv[1], src_p, sizeof(src_p)) ||
            !vfs_resolve_path(st->cwd, argv[2], dst_p, sizeof(dst_p))) {
            term_print(st, "cp: invalid path", TERM_ERR_COL);
            return;
        }
        sf = vfs_open(src_p, VFS_O_READ);
        if (sf == NULL) {
            term_print(st, "cp: cannot open source file", TERM_ERR_COL);
            return;
        }
        df = vfs_open(dst_p, VFS_O_WRITE | VFS_O_CREATE | VFS_O_TRUNC);
        if (df != NULL) {
            if (sf->node->size > 0u) {
                uint8_t *tmp = (uint8_t *)kmalloc(sf->node->size);
                if (tmp != NULL) {
                    ssize_t n = vfs_read(sf, 0u, sf->node->size, tmp);
                    if (n > 0) vfs_write(df, 0u, (uint32_t)n, tmp);
                    kfree(tmp);
                }
            }
            vfs_close(df);
            term_printf(st, TERM_INFO_COL, "Copied %s -> %s", src_p, dst_p);
        } else {
            term_print(st, "cp: cannot create destination", TERM_ERR_COL);
        }
        vfs_close(sf);
    } else if (strcmp(argv[0], "echo") == 0) {
        char out[TERM_INPUT_MAX];
        int i;
        out[0] = '\0';
        for (i = 1; i < argc; i++) {
            if (i > 1) strlcat(out, " ", sizeof(out));
            strlcat(out, argv[i], sizeof(out));
        }
        term_print(st, out, TERM_FG);
    } else if (strcmp(argv[0], "date") == 0) {
        rtc_time_t t;
        char tbuf[16], dbuf[16];
        rtc_read(&t);
        rtc_format_time(&t, tbuf, sizeof(tbuf));
        rtc_format_date(&t, dbuf, sizeof(dbuf));
        term_printf(st, TERM_INFO_COL, "CMOS RTC: %s %s", dbuf, tbuf);
    } else if (strcmp(argv[0], "uptime") == 0) {
        uint32_t ms = timer_get_uptime_ms();
        uint32_t sec = ms / 1000u;
        term_printf(st, TERM_INFO_COL, "Uptime: %u s (%u ms) | PIT %u Hz", sec, ms, TIMER_HZ);
    } else if (strcmp(argv[0], "mem") == 0) {
        kheap_stats_t hs;
        kheap_get_stats(&hs);
        term_printf(st, TERM_INFO_COL, "Physical RAM (PMM): Total=%u KB | Used=%u KB | Free=%u KB",
                    pmm_get_total_memory() / 1024u,
                    pmm_get_used_memory() / 1024u,
                    pmm_get_free_memory() / 1024u);
        term_printf(st, TERM_FG, "Kernel Heap (0x%08x): Total=%u KB | Used=%u KB | Free=%u KB (%u blocks)",
                    KHEAP_START, hs.total_size / 1024u, hs.used_size / 1024u,
                    hs.free_size / 1024u, hs.block_count);
    } else if (strcmp(argv[0], "disk") == 0) {
        const ata_drive_info_t *ata = ata_get_info();
        if (ata->present) {
            term_printf(st, TERM_INFO_COL, "ATA0 Primary Master: %s (%u sectors, %u MB)",
                        ata->model, ata->total_sectors,
                        (ata->total_sectors / 2u) / 1024u);
        } else {
            term_print(st, "ATA0 Primary Master: not detected (LiveCD ISO mode)", TERM_WARN_COL);
        }
        term_print(st, "Active Root FS: HorizonRAMFS (VFS mounted at /)", TERM_FG);
    } else if (strcmp(argv[0], "lspci") == 0) {
        uint32_t cnt = pci_get_device_count();
        uint32_t i;
        term_printf(st, TERM_INFO_COL, "PCI Devices (%u found):", cnt);
        for (i = 0u; i < cnt; i++) {
            const pci_device_t *d = pci_get_device(i);
            term_printf(st, TERM_FG, "  %02x:%02x.%u [%04x:%04x] %s - %s",
                        d->bus, d->slot, d->func, d->vendor_id, d->device_id,
                        pci_vendor_name(d->vendor_id),
                        pci_class_name(d->class_code, d->subclass));
        }
    } else if (strcmp(argv[0], "ps") == 0) {
        task_info_t list[32];
        uint32_t cnt = task_list_snapshot(list, 32u);
        uint32_t i;
        term_printf(st, TERM_INFO_COL, "PID | STATE   |  TICKS | CPU Load: %u%% | NAME",
                    task_get_cpu_usage());
        for (i = 0u; i < cnt; i++) {
            term_printf(st, TERM_FG, "%3u | %s | %6u | %s",
                        list[i].id, task_state_str(list[i].state),
                        list[i].cpu_ticks, list[i].name);
        }
    } else if (strcmp(argv[0], "kill") == 0) {
        uint32_t pid;
        if (argc < 2) {
            term_print(st, "usage: kill <pid>", TERM_WARN_COL);
            return;
        }
        pid = (uint32_t)atoi(argv[1]);
        if (task_kill(pid)) {
            term_printf(st, TERM_WARN_COL, "Task PID %u terminated.", pid);
        } else {
            term_printf(st, TERM_ERR_COL, "Cannot kill PID %u (protected or missing).", pid);
        }
    } else if (strcmp(argv[0], "beep") == 0) {
        uint32_t freq = (argc >= 2) ? (uint32_t)atoi(argv[1]) : 880u;
        uint32_t dur  = (argc >= 3) ? (uint32_t)atoi(argv[2]) : 180u;
        if (freq < 37u) freq = 440u;
        if (dur > 2000u) dur = 2000u;
        beep_async(freq, dur);
        term_printf(st, TERM_INFO_COL, "Beep: %u Hz for %u ms", freq, dur);
    } else if (strcmp(argv[0], "dmesg") == 0) {
        size_t len = 0u;
        const char *log = serial_get_log_buffer(&len);
        if (log != NULL && len > 0u) {
            size_t start = (len > 1400u) ? (len - 1400u) : 0u;
            term_print(st, log + start, COLOR_GRAY);
        } else {
            term_print(st, "(kernel log empty)", COLOR_GRAY);
        }
    } else if (strcmp(argv[0], "panic") == 0) {
        term_print(st, "Triggering test CPU exception (#UD)...", TERM_ERR_COL);
        __asm__ volatile ("ud2");
    } else if (strcmp(argv[0], "reboot") == 0) {
        system_reboot();
    } else if (strcmp(argv[0], "shutdown") == 0) {
        system_shutdown();
    } else {
        term_printf(st, TERM_ERR_COL, "Unknown command: '%s'. Type 'help'.", argv[0]);
    }
}

static void terminal_on_paint(wm_window_t *win, int32_t cx, int32_t cy, int32_t cw, int32_t ch)
{
    terminal_state_t *st = (terminal_state_t *)win->user_data;
    int32_t max_rows = (ch - 12) / FONT_HEIGHT;
    int32_t total_items;
    int32_t first_idx;
    int32_t row = 0;
    int32_t i;
    char prompt[192];
    bool blink;

    gfx_fill_rect(cx, cy, cw, ch, TERM_BG);

    if (max_rows < 2) max_rows = 2;

    total_items = (int32_t)st->line_count + 1; /* +1 для текущей строки ввода */
    first_idx = total_items - max_rows - st->scroll_offset;
    if (first_idx < 0) first_idx = 0;

    for (i = first_idx; i < (int32_t)st->line_count && row < max_rows - 1; i++, row++) {
        gfx_draw_string(cx + 8, cy + 6 + row * FONT_HEIGHT,
                        st->lines[i], st->colors[i], 0u);
    }

    /* Текущая строка ввода (показывается, если не прокрутили далеко вверх) */
    if (st->scroll_offset == 0 && row < max_rows) {
        int32_t py = cy + 6 + row * FONT_HEIGHT;
        int32_t prompt_prefix_len;
        int32_t cur_x;

        ksnprintf(prompt, sizeof(prompt), "aurora@horizon:%s$ ", st->cwd);
        prompt_prefix_len = (int32_t)strlen(prompt);

        gfx_draw_string(cx + 8, py, prompt, TERM_PROMPT_COL, 0u);
        gfx_draw_string(cx + 8 + prompt_prefix_len * FONT_WIDTH, py,
                        st->input, COLOR_WHITE, 0u);

        blink = ((timer_get_uptime_ms() / 450u) % 2u) == 0u;
        if (wm_is_focused(win) && blink) {
            cur_x = cx + 8 + (prompt_prefix_len + (int32_t)st->cursor_pos) * FONT_WIDTH;
            gfx_fill_rect(cur_x, py + 1, 2, FONT_HEIGHT - 2, TERM_PROMPT_COL);
        }
    }
}

static void terminal_on_key(wm_window_t *win, const key_event_t *ev)
{
    terminal_state_t *st = (terminal_state_t *)win->user_data;

    if (ev->ctrl && (ev->ch == 'l' || ev->ch == 'L')) {
        st->line_count = 0u;
        st->scroll_offset = 0;
        return;
    }
    if (ev->ctrl && (ev->ch == 'c' || ev->ch == 'C')) {
        char buf[160];
        ksnprintf(buf, sizeof(buf), "aurora@horizon:%s$ %s^C", st->cwd, st->input);
        term_print(st, buf, TERM_WARN_COL);
        st->input_len = 0u;
        st->cursor_pos = 0u;
        st->input[0] = '\0';
        return;
    }

    switch (ev->code) {
        case KEY_ENTER:
            st->input[st->input_len] = '\0';
            term_exec_command(st, st->input);
            st->input_len = 0u;
            st->cursor_pos = 0u;
            st->input[0] = '\0';
            break;

        case KEY_BACKSPACE:
            if (st->cursor_pos > 0u) {
                memmove(&st->input[st->cursor_pos - 1u],
                        &st->input[st->cursor_pos],
                        st->input_len - st->cursor_pos + 1u);
                st->cursor_pos--;
                st->input_len--;
            }
            break;

        case KEY_DELETE:
            if (st->cursor_pos < st->input_len) {
                memmove(&st->input[st->cursor_pos],
                        &st->input[st->cursor_pos + 1u],
                        st->input_len - st->cursor_pos);
                st->input_len--;
            }
            break;

        case KEY_LEFT:
            if (st->cursor_pos > 0u) st->cursor_pos--;
            break;

        case KEY_RIGHT:
            if (st->cursor_pos < st->input_len) st->cursor_pos++;
            break;

        case KEY_HOME:
            st->cursor_pos = 0u;
            break;

        case KEY_END:
            st->cursor_pos = st->input_len;
            break;

        case KEY_UP:
            if (st->hist_count > 0u) {
                if (st->hist_browse < 0) {
                    st->hist_browse = (int32_t)st->hist_count - 1;
                } else if (st->hist_browse > 0) {
                    st->hist_browse--;
                }
                strncpy(st->input, st->history[st->hist_browse], TERM_INPUT_MAX - 1u);
                st->input[TERM_INPUT_MAX - 1u] = '\0';
                st->input_len = (uint32_t)strlen(st->input);
                st->cursor_pos = st->input_len;
            }
            break;

        case KEY_DOWN:
            if (st->hist_browse >= 0) {
                if (st->hist_browse + 1 < (int32_t)st->hist_count) {
                    st->hist_browse++;
                    strncpy(st->input, st->history[st->hist_browse], TERM_INPUT_MAX - 1u);
                    st->input[TERM_INPUT_MAX - 1u] = '\0';
                } else {
                    st->hist_browse = -1;
                    st->input[0] = '\0';
                }
                st->input_len = (uint32_t)strlen(st->input);
                st->cursor_pos = st->input_len;
            }
            break;

        case KEY_PAGE_UP:
            if (st->scroll_offset + 5 < (int32_t)st->line_count) {
                st->scroll_offset += 5;
            }
            break;

        case KEY_PAGE_DOWN:
            st->scroll_offset -= 5;
            if (st->scroll_offset < 0) st->scroll_offset = 0;
            break;

        case KEY_CHAR:
            if (ev->ch >= 0x20u && st->input_len + 1u < TERM_INPUT_MAX) {
                st->scroll_offset = 0;
                memmove(&st->input[st->cursor_pos + 1u],
                        &st->input[st->cursor_pos],
                        st->input_len - st->cursor_pos + 1u);
                st->input[st->cursor_pos] = (char)ev->ch;
                st->cursor_pos++;
                st->input_len++;
            }
            break;

        default:
            break;
    }
}

static void terminal_on_scroll(wm_window_t *win, int32_t delta)
{
    terminal_state_t *st = (terminal_state_t *)win->user_data;
    st->scroll_offset += delta * 2;
    if (st->scroll_offset < 0) st->scroll_offset = 0;
    if (st->scroll_offset > (int32_t)st->line_count - 1) {
        st->scroll_offset = (st->line_count > 1u) ? ((int32_t)st->line_count - 1) : 0;
    }
}

static void terminal_on_close(wm_window_t *win)
{
    kfree(win->user_data);
}

void app_terminal_launch(void)
{
    wm_window_t *win = wm_create_window("Horizon Terminal", 140, 48, 700, 460,
                                        RGB(40, 175, 130));
    terminal_state_t *st;

    if (win == NULL) return;
    st = (terminal_state_t *)kcalloc(1u, sizeof(terminal_state_t));
    if (st == NULL) {
        wm_close_window(win);
        return;
    }

    strcpy(st->cwd, "/home");
    st->hist_browse = -1;

    term_print(st, "HorizonOS v1.0 \"Aurora\" — Kernel Shell", TERM_INFO_COL);
    term_print(st, "Введите 'help' для списка команд или 'neofetch' для обзора.", COLOR_GRAY);
    term_print(st, "", TERM_FG);

    win->user_data = st;
    win->on_paint  = terminal_on_paint;
    win->on_key    = terminal_on_key;
    win->on_scroll = terminal_on_scroll;
    win->on_close  = terminal_on_close;
    wm_focus_window(win);
}
