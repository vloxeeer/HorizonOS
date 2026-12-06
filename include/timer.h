/*
 * HorizonOS v1.0 "Aurora"
 * include/timer.h — Programmable Interval Timer (PIT 8253/8254, IRQ0)
 *
 * Базовая частота кварца PIT: 1 193 182 Гц.
 * Мы программируем канал 0 на 1000 Гц (1 тик = 1 миллисекунда),
 * обеспечивая точный аптайм, sleep(ms) и квантование планировщика задач.
 */

#ifndef HORIZON_TIMER_H
#define HORIZON_TIMER_H

#include "types.h"

#define PIT_BASE_FREQ   1193182u
#define TIMER_HZ        1000u

/* Инициализация PIT на заданную частоту (обычно TIMER_HZ = 1000 Гц). */
void timer_init(uint32_t frequency);

/* Текущее количество тиков с момента старта (при 1000 Гц = миллисекунды). */
uint32_t timer_get_ticks(void);
uint32_t timer_get_uptime_ms(void);
uint32_t timer_get_uptime_sec(void);
uint32_t timer_get_frequency(void);

/* Блокирующая задержка на ms миллисекунд (использует HLT для экономии CPU). */
void sleep(uint32_t ms);

#endif /* HORIZON_TIMER_H */
