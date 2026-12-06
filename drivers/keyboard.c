/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * drivers/keyboard.c — PS/2 Keyboard (EN/RU CP866 + Win/PrtSc + Shift/F8 Recovery)
 */

#include "keyboard.h"
#include "idt.h"
#include "io.h"
#include "serial.h"
#include "string.h"

#define KBD_DATA_PORT   0x60u
#define KBD_STATUS_PORT 0x64u
#define KBD_BUFFER_SIZE 128u

static key_event_t kbd_ring[KBD_BUFFER_SIZE];
static volatile uint32_t kbd_head = 0u;
static volatile uint32_t kbd_tail = 0u;

static volatile bool state_shift = false;
static volatile bool state_ctrl  = false;
static volatile bool state_alt   = false;
static volatile bool state_win   = false;
static volatile bool state_caps  = false;
static volatile bool state_f8    = false;
static volatile bool recovery_latched = false;
static bool state_e0 = false;
static bool layout_switch_armed = false;
static kbd_layout_t current_layout = KBD_LAYOUT_EN;

static const uint8_t scancode_en_normal[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t','q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0,   'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'','`',
    0,   '\\','z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0,   ' ', 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0,
    '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3', '0', '.',
    0, 0, 0, 0, 0
};

static const uint8_t scancode_en_shift[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t','Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0,   'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0,   '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,
    '*', 0,   ' ', 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0,
    '7', '8', '9', '-', '4', '5', '6', '+', '1', '2', '3', '0', '.',
    0, 0, 0, 0, 0
};

static const uint8_t scancode_ru_normal[128] = {
    0,    27,   '1',  '2',  '3',  '4',  '5',  '6',  '7',  '8',  '9',  '0',  '-',  '=',  '\b',
    '\t', 0xA9, 0xE6, 0xE3, 0xAA, 0xA5, 0xAD, 0xA3, 0xE8, 0xE9, 0xA7, 0xE5, 0xEA, '\n',
    0,    0xE4, 0xEB, 0xA2, 0xA0, 0xAF, 0xE0, 0xAE, 0xAB, 0xA4, 0xA6, 0xED, 0xF1,
    0,    '\\', 0xEF, 0xE7, 0xE1, 0xAC, 0xA8, 0xE2, 0xEC, 0xA1, 0xEE, '.',  0,
    '*',  0,    ' ',  0
};

static const uint8_t scancode_ru_shift[128] = {
    0,    27,   '!',  '"',  0xFC, ';',  '%',  ':',  '?',  '*',  '(',  ')',  '_',  '+',  '\b',
    '\t', 0x89, 0x96, 0x93, 0x8A, 0x85, 0x8D, 0x83, 0x98, 0x99, 0x87, 0x95, 0x9A, '\n',
    0,    0x94, 0x9B, 0x82, 0x80, 0x8F, 0x90, 0x8E, 0x8B, 0x84, 0x86, 0x9D, 0xF0,
    0,    '/',  0x9F, 0x97, 0x91, 0x8C, 0x88, 0x92, 0x9C, 0x81, 0x9E, ',',  0,
    '*',  0,    ' ',  0
};

static uint8_t cp866_swap_case(uint8_t c, bool upper)
{
    if (upper) {
        if (c >= 'a' && c <= 'z') return (uint8_t)(c - 'a' + 'A');
        if (c >= 0xA0u && c <= 0xAFu) return (uint8_t)(c - 0x20u);
        if (c >= 0xE0u && c <= 0xEFu) return (uint8_t)(c - 0x50u);
        if (c == 0xF1u) return 0xF0u;
    } else {
        if (c >= 'A' && c <= 'Z') return (uint8_t)(c - 'A' + 'a');
        if (c >= 0x80u && c <= 0x8Fu) return (uint8_t)(c + 0x20u);
        if (c >= 0x90u && c <= 0x9Fu) return (uint8_t)(c + 0x50u);
        if (c == 0xF0u) return 0xF1u;
    }
    return c;
}

static bool is_letter_scancode(uint8_t sc, kbd_layout_t layout)
{
    uint8_t ch = (layout == KBD_LAYOUT_RU) ? scancode_ru_normal[sc] : scancode_en_normal[sc];
    if (ch >= 'a' && ch <= 'z') return true;
    if (layout == KBD_LAYOUT_RU) {
        if ((ch >= 0xA0u && ch <= 0xAFu) || (ch >= 0xE0u && ch <= 0xEFu) || ch == 0xF1u) {
            return true;
        }
    }
    return false;
}

static void kbd_ring_push(const key_event_t *ev)
{
    uint32_t next = (kbd_head + 1u) % KBD_BUFFER_SIZE;
    if (next == kbd_tail) {
        kbd_tail = (kbd_tail + 1u) % KBD_BUFFER_SIZE;
    }
    kbd_ring[kbd_head] = *ev;
    kbd_head = next;
}

static void keyboard_irq_callback(registers_t *regs)
{
    uint8_t raw;
    bool released;
    uint8_t sc;
    key_event_t ev;

    (void)regs;

    {
        uint8_t st = inb(KBD_STATUS_PORT);
        if ((st & 0x01u) == 0u || (st & 0x20u) != 0u) return;
    }

    raw = inb(KBD_DATA_PORT);
    if (raw == 0xE0u) { state_e0 = true; return; }
    if (raw == 0xE1u) return;

    released = (raw & 0x80u) != 0u;
    sc = (uint8_t)(raw & 0x7Fu);

    if (!state_e0) {
        if (sc == 0x2Au || sc == 0x36u) {
            state_shift = !released;
            if (state_shift) recovery_latched = true;
            if (state_shift && (state_alt || state_ctrl)) layout_switch_armed = true;
            if (released && layout_switch_armed) {
                keyboard_toggle_layout();
                layout_switch_armed = false;
            }
            return;
        }
        if (sc == 0x1Du) {
            state_ctrl = !released;
            if (state_ctrl && state_shift) layout_switch_armed = true;
            if (released && layout_switch_armed) {
                keyboard_toggle_layout();
                layout_switch_armed = false;
            }
            return;
        }
        if (sc == 0x38u) {
            state_alt = !released;
            if (state_alt && state_shift) layout_switch_armed = true;
            if (released && layout_switch_armed) {
                keyboard_toggle_layout();
                layout_switch_armed = false;
            }
            return;
        }
        if (sc == 0x3Au) {
            if (!released) state_caps = !state_caps;
            return;
        }
        if (sc == 0x42u) {
            state_f8 = !released;
            if (state_f8) recovery_latched = true;
        }
    } else {
        if (sc == 0x1Du) { state_ctrl = !released; state_e0 = false; return; }
        if (sc == 0x38u) { state_alt  = !released; state_e0 = false; return; }
        if (sc == 0x5Bu || sc == 0x5Cu) {
            state_win = !released;
            state_e0 = false;
            memset(&ev, 0, sizeof(ev));
            ev.code     = KEY_LWIN;
            ev.scancode = sc;
            ev.pressed  = !released;
            ev.shift    = state_shift;
            ev.ctrl     = state_ctrl;
            ev.alt      = state_alt;
            ev.win      = state_win;
            ev.caps     = state_caps;
            kbd_ring_push(&ev);
            return;
        }
    }

    layout_switch_armed = false;

    memset(&ev, 0, sizeof(ev));
    ev.scancode = sc;
    ev.pressed  = !released;
    ev.shift    = state_shift;
    ev.ctrl     = state_ctrl;
    ev.alt      = state_alt;
    ev.win      = state_win;
    ev.caps     = state_caps;

    if (state_e0) {
        state_e0 = false;
        switch (sc) {
            case 0x48u: ev.code = KEY_UP;        break;
            case 0x50u: ev.code = KEY_DOWN;      break;
            case 0x4Bu: ev.code = KEY_LEFT;      break;
            case 0x4Du: ev.code = KEY_RIGHT;     break;
            case 0x47u: ev.code = KEY_HOME;      break;
            case 0x4Fu: ev.code = KEY_END;       break;
            case 0x49u: ev.code = KEY_PAGE_UP;   break;
            case 0x51u: ev.code = KEY_PAGE_DOWN; break;
            case 0x52u: ev.code = KEY_INSERT;    break;
            case 0x53u: ev.code = KEY_DELETE;    break;
            case 0x37u: ev.code = KEY_PRTSC;     break;
            case 0x1Cu: ev.code = KEY_ENTER;     ev.ch = '\n'; break;
            case 0x35u: ev.code = KEY_CHAR;      ev.ch = '/';  break;
            default:    return;
        }
        kbd_ring_push(&ev);
        return;
    }

    switch (sc) {
        case 0x01u: ev.code = KEY_ESCAPE;    ev.ch = 27;   break;
        case 0x0Eu: ev.code = KEY_BACKSPACE; ev.ch = '\b'; break;
        case 0x0Fu: ev.code = KEY_TAB;       ev.ch = '\t'; break;
        case 0x1Cu: ev.code = KEY_ENTER;     ev.ch = '\n'; break;
        case 0x3Bu: ev.code = KEY_F1;  break;
        case 0x3Cu: ev.code = KEY_F2;  break;
        case 0x3Du: ev.code = KEY_F3;  break;
        case 0x3Eu: ev.code = KEY_F4;  break;
        case 0x3Fu: ev.code = KEY_F5;  break;
        case 0x40u: ev.code = KEY_F6;  break;
        case 0x41u: ev.code = KEY_F7;  break;
        case 0x42u: ev.code = KEY_F8;  break;
        case 0x43u: ev.code = KEY_F9;  break;
        case 0x44u: ev.code = KEY_F10; break;
        case 0x57u: ev.code = KEY_F11; break;
        case 0x58u: ev.code = KEY_F12; break;
        default: {
            uint8_t ch = 0u;
            if (current_layout == KBD_LAYOUT_RU) {
                ch = state_shift ? scancode_ru_shift[sc] : scancode_ru_normal[sc];
            } else {
                ch = state_shift ? scancode_en_shift[sc] : scancode_en_normal[sc];
            }
            if (ch == 0u) return;
            if (state_caps && is_letter_scancode(sc, current_layout)) {
                ch = cp866_swap_case(ch, !state_shift);
            }
            ev.code = KEY_CHAR;
            ev.ch   = ch;
            break;
        }
    }

    kbd_ring_push(&ev);
}

void keyboard_init(void)
{
    uint32_t flush_guard = 64u;

    /* Проверяем ранний буфер контроллера 8042: возможно пользователь уже держит Shift / F8 */
    while ((inb(KBD_STATUS_PORT) & 0x01u) != 0u && flush_guard-- > 0u) {
        uint8_t raw = inb(KBD_DATA_PORT);
        if (raw == 0x2Au || raw == 0x36u) {
            state_shift = true;
            recovery_latched = true;
        } else if (raw == 0xAAu || raw == 0xB6u) {
            state_shift = false;
        } else if (raw == 0x42u) {
            state_f8 = true;
            recovery_latched = true;
        }
    }

    kbd_head = 0u;
    kbd_tail = 0u;

    register_interrupt_handler(IRQ1, keyboard_irq_callback);
    pic_clear_mask(1u);

    klog("[KBD] PS/2 keyboard ready (EN/RU + Win/PrtSc + ShiftRecovery)\n");
}

bool keyboard_poll_event(key_event_t *out_event)
{
    if (out_event == NULL || kbd_head == kbd_tail) return false;
    *out_event = kbd_ring[kbd_tail];
    kbd_tail = (kbd_tail + 1u) % KBD_BUFFER_SIZE;
    return true;
}

uint8_t keyboard_getchar_nonblock(void)
{
    key_event_t ev;
    while (keyboard_poll_event(&ev)) {
        if (ev.pressed && ev.ch != 0u) return ev.ch;
    }
    return 0u;
}

uint8_t keyboard_getchar(void)
{
    for (;;) {
        uint8_t ch = keyboard_getchar_nonblock();
        if (ch != 0u) return ch;
        hlt();
    }
}

kbd_layout_t keyboard_get_layout(void) { return current_layout; }
void keyboard_set_layout(kbd_layout_t layout) { current_layout = layout; }
void keyboard_toggle_layout(void)
{
    current_layout = (current_layout == KBD_LAYOUT_EN) ? KBD_LAYOUT_RU : KBD_LAYOUT_EN;
}
bool keyboard_get_capslock(void) { return state_caps; }
bool keyboard_is_shift_down(void) { return state_shift; }
bool keyboard_is_f8_down(void) { return state_f8; }
bool keyboard_poll_early_recovery_key(void) { return state_shift || state_f8 || recovery_latched; }
