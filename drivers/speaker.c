/*
 * HorizonOS v1.0 "Aurora"
 * drivers/speaker.c — Драйвер PC Speaker (PIT канал 2 + порт 0x61)
 */

#include "speaker.h"
#include "io.h"
#include "timer.h"

#define PIT_CHANNEL2 0x42u
#define PIT_COMMAND  0x43u
#define SPEAKER_PORT 0x61u

static volatile uint32_t speaker_async_ticks = 0u;

void speaker_play(uint32_t freq)
{
    uint32_t divisor;
    uint8_t tmp;

    if (freq < 20u || freq > 20000u) {
        speaker_stop();
        return;
    }

    divisor = PIT_BASE_FREQ / freq;
    if (divisor > 0xFFFFu) {
        divisor = 0xFFFFu;
    }
    if (divisor < 1u) {
        divisor = 1u;
    }

    /* Канал 2 PIT, lobyte/hibyte, режим 3 (Square Wave) */
    outb(PIT_COMMAND, 0xB6u);
    outb(PIT_CHANNEL2, (uint8_t)(divisor & 0xFFu));
    outb(PIT_CHANNEL2, (uint8_t)((divisor >> 8) & 0xFFu));

    /* Включаем биты 0 (gate канала 2) и 1 (выход на динамик) в порту 0x61 */
    tmp = inb(SPEAKER_PORT);
    if ((tmp & 0x03u) != 0x03u) {
        outb(SPEAKER_PORT, (uint8_t)(tmp | 0x03u));
    }
}

void speaker_stop(void)
{
    uint8_t tmp = (uint8_t)(inb(SPEAKER_PORT) & 0xFCu);
    outb(SPEAKER_PORT, tmp);
    speaker_async_ticks = 0u;
}

void beep(uint32_t freq, uint32_t duration_ms)
{
    if (duration_ms == 0u) {
        return;
    }
    speaker_async_ticks = 0u;
    speaker_play(freq);
    sleep(duration_ms);
    speaker_stop();
}

void beep_async(uint32_t freq, uint32_t duration_ms)
{
    if (duration_ms == 0u) {
        return;
    }
    speaker_async_ticks = duration_ms;
    speaker_play(freq);
}

void speaker_tick(void)
{
    if (speaker_async_ticks > 0u) {
        speaker_async_ticks--;
        if (speaker_async_ticks == 0u) {
            uint8_t tmp = (uint8_t)(inb(SPEAKER_PORT) & 0xFCu);
            outb(SPEAKER_PORT, tmp);
        }
    }
}

void speaker_play_startup_melody(void)
{
    /* Короткий чистый аккорд "Aurora" (C5 -> E5 -> G5 -> C6) */
    beep(523u, 70u);
    beep(659u, 70u);
    beep(784u, 70u);
    beep(1047u, 140u);
}
