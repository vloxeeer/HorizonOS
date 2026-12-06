/*
 * HorizonOS v1.0 "Aurora"
 * include/speaker.h — Драйвер системного динамика PC Speaker (порты 0x61, 0x42, 0x43)
 */

#ifndef HORIZON_SPEAKER_H
#define HORIZON_SPEAKER_H

#include "types.h"

/* Включить звук заданной частоты (Гц) непрерывно. */
void speaker_play(uint32_t freq);

/* Выключить PC Speaker. */
void speaker_stop(void);

/* Блокирующий звуковой сигнал заданной частоты и длительности (мс). */
void beep(uint32_t freq, uint32_t duration_ms);

/* Неблокирующий звуковой сигнал (останавливается автоматически в timer IRQ0). */
void beep_async(uint32_t freq, uint32_t duration_ms);

/* Обновление таймера асинхронного звука (вызывается из drivers/timer.c). */
void speaker_tick(void);

/* Приветственная мелодия загрузки HorizonOS. */
void speaker_play_startup_melody(void);

#endif /* HORIZON_SPEAKER_H */
