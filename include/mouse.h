/*
 * HorizonOS v1.0 "Aurora"
 * include/mouse.h — Драйвер PS/2 мыши (IRQ12, 3/4-байтовые пакеты IntelliMouse)
 */

#ifndef HORIZON_MOUSE_H
#define HORIZON_MOUSE_H

#include "types.h"

typedef struct {
    int32_t x;
    int32_t y;
    int32_t scroll_delta;
    bool    left_btn;
    bool    right_btn;
    bool    middle_btn;
    bool    has_wheel;
} mouse_state_t;

/* Инициализация контроллера 8042 aux и PS/2 мыши с границами экрана. */
void mouse_init(int32_t screen_width, int32_t screen_height);

/* Обновить границы экрана (если поменялось разрешение). */
void mouse_set_bounds(int32_t screen_width, int32_t screen_height);

/* Получить текущее состояние мыши (координаты, кнопки и дельту колеса).
 * Поле scroll_delta сбрасывается после чтения через mouse_get_state(). */
void mouse_get_state(mouse_state_t *out_state);

int32_t mouse_get_x(void);
int32_t mouse_get_y(void);

#endif /* HORIZON_MOUSE_H */
