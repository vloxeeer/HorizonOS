/*
 * HorizonOS 2.0.0 "Aurora Fluent Edition"
 * drivers/timer.c — PIT 8253/8254 (1000 Гц)
 */

#include "timer.h"
#include "idt.h"
#include "io.h"
#include "serial.h"
#include "audio.h"
#include "task.h"

#define PIT_CHANNEL0 0x40u
#define PIT_COMMAND  0x43u

static volatile uint32_t system_ticks = 0u;
static uint32_t timer_frequency = TIMER_HZ;

static void timer_irq_callback(registers_t *regs)
{
    (void)regs;
    system_ticks++;
    audio_tick();
    task_schedule_tick();
}

void timer_init(uint32_t frequency)
{
    uint32_t divisor;
    if (frequency == 0u) frequency = TIMER_HZ;
    timer_frequency = frequency;
    divisor = PIT_BASE_FREQ / frequency;
    if (divisor > 0xFFFFu) divisor = 0xFFFFu;
    if (divisor < 1u) divisor = 1u;

    register_interrupt_handler(IRQ0, timer_irq_callback);

    outb(PIT_COMMAND, 0x36u);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFFu));
    outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xFFu));
    pic_clear_mask(0u);

    klog("[TIMER] PIT configured at %u Hz\n", timer_frequency);
}

uint32_t timer_get_ticks(void) { return system_ticks; }

uint32_t timer_get_uptime_ms(void)
{
    if (timer_frequency == 1000u) return system_ticks;
    return (system_ticks / timer_frequency) * 1000u +
           ((system_ticks % timer_frequency) * 1000u) / timer_frequency;
}

uint32_t timer_get_uptime_sec(void) { return timer_get_uptime_ms() / 1000u; }
uint32_t timer_get_frequency(void)  { return timer_frequency; }

void sleep(uint32_t ms)
{
    uint32_t start = timer_get_uptime_ms();
    uint32_t eflags;
    if (ms == 0u) return;

    __asm__ volatile ("pushf\n\tpop %0" : "=r"(eflags));
    if ((eflags & (1u << 9)) == 0u) {
        uint32_t loops = ms * 1000u;
        while (loops-- > 0u) io_wait();
        return;
    }

    while ((uint32_t)(timer_get_uptime_ms() - start) < ms) {
        hlt();
    }
}
