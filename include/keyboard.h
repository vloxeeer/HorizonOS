/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * include/keyboard.h — PS/2 Keyboard Driver (EN/RU + Win/PrtSc + Early Shift Recovery)
 */

#ifndef HORIZON_KEYBOARD_H
#define HORIZON_KEYBOARD_H

#include "types.h"

typedef enum {
    KEY_NONE = 0,
    KEY_CHAR = 1,
    KEY_ENTER,
    KEY_BACKSPACE,
    KEY_TAB,
    KEY_ESCAPE,
    KEY_DELETE,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PAGE_UP,
    KEY_PAGE_DOWN,
    KEY_INSERT,
    KEY_LWIN,
    KEY_PRTSC,
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6,
    KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12
} key_code_t;

typedef enum {
    KBD_LAYOUT_EN = 0,
    KBD_LAYOUT_RU = 1
} kbd_layout_t;

typedef struct {
    key_code_t code;
    uint8_t    ch;
    uint8_t    scancode;
    bool       pressed;
    bool       shift;
    bool       ctrl;
    bool       alt;
    bool       win;
    bool       caps;
} key_event_t;

void keyboard_init(void);
bool keyboard_poll_event(key_event_t *out_event);
uint8_t keyboard_getchar_nonblock(void);
uint8_t keyboard_getchar(void);

kbd_layout_t keyboard_get_layout(void);
void         keyboard_set_layout(kbd_layout_t layout);
void         keyboard_toggle_layout(void);
bool         keyboard_get_capslock(void);

/* Проверка состояния Shift/F8 в реальном времени и ранний опрос до/во время загрузки */
bool keyboard_is_shift_down(void);
bool keyboard_is_f8_down(void);
bool keyboard_poll_early_recovery_key(void);

#endif /* HORIZON_KEYBOARD_H */
