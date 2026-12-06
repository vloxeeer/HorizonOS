/*
 * HorizonOS v1.0 "Aurora"
 * include/keyboard.h — Драйвер PS/2 клавиатуры (IRQ1, Scancode Set 1)
 *
 * Поддерживает модификаторы Shift, Ctrl, Alt, CapsLock, функциональные клавиши
 * F1..F12, стрелки и блок навигации (0xE0 prefix), переключение раскладки EN/RU
 * (Alt+Shift или Ctrl+Shift или кнопка на панели задач) и кольцевой буфер событий.
 */

#ifndef HORIZON_KEYBOARD_H
#define HORIZON_KEYBOARD_H

#include "types.h"

/* Специальные виртуальные коды клавиш (выходят за рамки 8-битных символов) */
typedef enum {
    KEY_NONE = 0,
    KEY_CHAR = 1,       /* Печатный символ (код в поле ch, ASCII или CP866) */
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
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6,
    KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12
} key_code_t;

typedef enum {
    KBD_LAYOUT_EN = 0,
    KBD_LAYOUT_RU = 1
} kbd_layout_t;

typedef struct {
    key_code_t code;
    uint8_t    ch;        /* Символ (ASCII 0x20..0x7E или CP866 для кириллицы) */
    uint8_t    scancode;  /* Исходный скан-код Set 1 */
    bool       pressed;   /* true = нажатие, false = отпускание */
    bool       shift;
    bool       ctrl;
    bool       alt;
    bool       caps;
} key_event_t;

/* Инициализация PS/2 клавиатуры и регистрация IRQ1. */
void keyboard_init(void);

/* Извлечь следующее событие нажатия/отпускания из кольцевого буфера. */
bool keyboard_poll_event(key_event_t *out_event);

/* Считать следующий символ (неблокирующий: возвращает 0, если буфер пуст). */
uint8_t keyboard_getchar_nonblock(void);

/* Блокирующее чтение символа из буфера. */
uint8_t keyboard_getchar(void);

/* Управление текущей раскладкой EN / RU (для индикатора панели задач). */
kbd_layout_t keyboard_get_layout(void);
void         keyboard_set_layout(kbd_layout_t layout);
void         keyboard_toggle_layout(void);
bool         keyboard_get_capslock(void);

#endif /* HORIZON_KEYBOARD_H */
