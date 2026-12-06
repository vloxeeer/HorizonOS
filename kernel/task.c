/*
 * HorizonOS v1.0 "Aurora"
 * kernel/task.c — Вытесняющий планировщик (Round-Robin по IRQ0 PIT)
 */

#include "task.h"
#include "kheap.h"
#include "string.h"
#include "io.h"
#include "timer.h"
#include "serial.h"

static task_t   *task_list_head = NULL;
static task_t   *current_task   = NULL;
static uint32_t  next_pid       = 1u;
static bool      tasking_active = false;
static volatile uint32_t preempt_depth = 0u;
static volatile uint32_t slice_left    = TASK_QUANTUM_MS;

/* Счётчики для расчёта процента загрузки CPU за окно 250 мс */
static volatile uint32_t window_total_ticks = 0u;
static volatile uint32_t window_idle_ticks  = 0u;
static volatile uint32_t cached_cpu_usage   = 0u;

/* Обёртка входа в любой новый ядерный поток */
static void task_trampoline(void)
{
    /* Вход сюда происходит после task_switch() из-под CLI — включаем прерывания! */
    sti();

    if (current_task != NULL && current_task->entry != NULL) {
        current_task->entry();
    }

    /* Если функция потока вернулась, помечаем поток завершённым и ждём */
    cli();
    if (current_task != NULL) {
        current_task->state = TASK_TERMINATED;
    }
    sti();

    for (;;) {
        task_yield();
        hlt();
    }
}

void task_init(void)
{
    task_t *boot_task = (task_t *)kcalloc(1u, sizeof(task_t));
    if (boot_task == NULL) {
        return;
    }

    boot_task->id         = 0u;
    strncpy(boot_task->name, "horizon_desktop", TASK_NAME_MAX - 1u);
    boot_task->state      = TASK_RUNNING;
    boot_task->esp        = NULL; /* Сохранится при первом task_switch */
    boot_task->stack_base = NULL; /* Стек из .bss, освобождать нельзя */
    boot_task->stack_size = 16384u;
    boot_task->entry      = NULL;
    boot_task->cpu_ticks  = 0u;
    boot_task->can_kill   = false;
    boot_task->is_idle    = false;
    boot_task->next       = boot_task; /* Кольцевой список */

    task_list_head = boot_task;
    current_task   = boot_task;
    slice_left     = TASK_QUANTUM_MS;
    tasking_active = true;

    klog("[TASK] Preemptive multitasking initialized (PID 0: %s)\n",
         boot_task->name);
}

task_t *create_kernel_thread(const char *name, void (*entry)(void))
{
    task_t *t;
    uint8_t *stack;
    uint32_t *sp;
    uint32_t eflags;

    if (!tasking_active || entry == NULL) {
        return NULL;
    }

    t = (task_t *)kcalloc(1u, sizeof(task_t));
    stack = (uint8_t *)kmalloc(TASK_STACK_SIZE);
    if (t == NULL || stack == NULL) {
        if (t != NULL) kfree(t);
        if (stack != NULL) kfree(stack);
        return NULL;
    }

    memset(stack, 0, TASK_STACK_SIZE);

    t->id         = next_pid++;
    strncpy(t->name, (name != NULL) ? name : "worker", TASK_NAME_MAX - 1u);
    t->state      = TASK_READY;
    t->stack_base = stack;
    t->stack_size = TASK_STACK_SIZE;
    t->entry      = entry;
    t->cpu_ticks  = 0u;
    t->can_kill   = true;
    t->is_idle    = false;

    /* Настраиваем начальный кадр стека под task_switch (см. boot/interrupts.asm):
     *   ret -> task_trampoline
     *   ebp, ebx, esi, edi (снимаются через pop в обратном порядке). */
    sp = (uint32_t *)(stack + TASK_STACK_SIZE);
    *(--sp) = (uint32_t)(uintptr_t)task_trampoline; /* Адрес возврата RET */
    *(--sp) = 0u; /* EBP */
    *(--sp) = 0u; /* EBX */
    *(--sp) = 0u; /* ESI */
    *(--sp) = 0u; /* EDI */
    t->esp = sp;

    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    t->next = task_list_head->next;
    task_list_head->next = t;
    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }

    klog("[TASK] Created kernel thread PID=%u '%s'\n", t->id, t->name);
    return t;
}

void task_mark_idle(task_t *t)
{
    if (t != NULL) {
        t->is_idle = true;
        t->can_kill = false;
    }
}

static task_t *pick_next_task(uint32_t now_ms)
{
    task_t *start;
    task_t *cur;
    task_t *chosen = NULL;

    if (current_task == NULL) {
        return NULL;
    }

    /* Пробуждаем спящие задачи, чьё время истекло */
    cur = task_list_head;
    if (cur != NULL) {
        do {
            if (cur->state == TASK_SLEEPING && now_ms >= cur->sleep_until) {
                cur->state = TASK_READY;
            }
            cur = cur->next;
        } while (cur != task_list_head);
    }

    /* Круговой поиск следующей READY-задачи, начиная после current_task */
    start = current_task->next;
    cur = start;
    do {
        if (cur->state == TASK_READY) {
            chosen = cur;
            break;
        }
        cur = cur->next;
    } while (cur != start);

    if (chosen == NULL) {
        if (current_task->state == TASK_RUNNING || current_task->state == TASK_READY) {
            return current_task;
        }
        /* Крайний случай: возвращаемся к PID 0 */
        return task_list_head;
    }
    return chosen;
}

static void perform_switch_locked(void)
{
    task_t *prev = current_task;
    task_t *next = pick_next_task(timer_get_uptime_ms());

    if (next == NULL || next == prev) {
        if (prev != NULL && prev->state != TASK_TERMINATED) {
            prev->state = TASK_RUNNING;
        }
        return;
    }

    if (prev->state == TASK_RUNNING) {
        prev->state = TASK_READY;
    }
    next->state = TASK_RUNNING;
    current_task = next;

    task_switch(&prev->esp, next->esp);
}

void task_schedule_tick(void)
{
    if (!tasking_active || current_task == NULL) {
        return;
    }

    current_task->cpu_ticks++;
    window_total_ticks++;
    if (current_task->is_idle) {
        window_idle_ticks++;
    }

    if (window_total_ticks >= 250u) {
        uint32_t busy = window_total_ticks - window_idle_ticks;
        uint32_t pct = (busy * 100u) / window_total_ticks;
        if (pct > 100u) pct = 100u;
        cached_cpu_usage = pct;
        window_total_ticks = 0u;
        window_idle_ticks  = 0u;
    }

    if (slice_left > 0u) {
        slice_left--;
    }

    if (slice_left == 0u && preempt_depth == 0u) {
        slice_left = TASK_QUANTUM_MS;
        perform_switch_locked();
    }
}

void task_yield(void)
{
    uint32_t eflags;

    if (!tasking_active || current_task == NULL || preempt_depth > 0u) {
        return;
    }

    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    slice_left = TASK_QUANTUM_MS;
    perform_switch_locked();
    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }
}

void task_sleep(uint32_t ms)
{
    uint32_t eflags;

    if (ms == 0u) {
        task_yield();
        return;
    }

    if (!tasking_active || current_task == NULL || preempt_depth > 0u) {
        sleep(ms);
        return;
    }

    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    current_task->sleep_until = timer_get_uptime_ms() + ms;
    current_task->state       = TASK_SLEEPING;
    slice_left = TASK_QUANTUM_MS;
    perform_switch_locked();
    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }
}

bool task_kill(uint32_t pid)
{
    uint32_t eflags;
    task_t *cur;
    bool found = false;

    if (!tasking_active || task_list_head == NULL || pid == 0u) {
        return false;
    }

    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    cur = task_list_head;
    do {
        if (cur->id == pid) {
            if (cur->can_kill && cur != current_task) {
                cur->state = TASK_TERMINATED;
                found = true;
            }
            break;
        }
        cur = cur->next;
    } while (cur != task_list_head);

    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }
    return found;
}

void task_reap_terminated(void)
{
    uint32_t eflags;
    task_t *prev;
    task_t *cur;
    task_t *to_free_list = NULL;

    if (!tasking_active || task_list_head == NULL) {
        return;
    }

    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    prev = task_list_head;
    cur  = task_list_head->next;

    while (cur != task_list_head) {
        task_t *nxt = cur->next;
        if (cur->state == TASK_TERMINATED && cur != current_task) {
            prev->next = nxt;
            cur->next = to_free_list;
            to_free_list = cur;
        } else {
            prev = cur;
        }
        cur = nxt;
    }

    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }

    while (to_free_list != NULL) {
        task_t *victim = to_free_list;
        to_free_list = to_free_list->next;
        if (victim->stack_base != NULL) {
            kfree(victim->stack_base);
        }
        kfree(victim);
    }
}

void task_preempt_disable(void)
{
    preempt_depth++;
}

void task_preempt_enable(void)
{
    if (preempt_depth > 0u) {
        preempt_depth--;
    }
}

uint32_t task_list_snapshot(task_info_t *out_list, uint32_t max_count)
{
    uint32_t eflags;
    uint32_t count = 0u;
    task_t *cur;

    if (!tasking_active || task_list_head == NULL || out_list == NULL || max_count == 0u) {
        return 0u;
    }

    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    cur = task_list_head;
    do {
        if (count < max_count) {
            out_list[count].id         = cur->id;
            strncpy(out_list[count].name, cur->name, TASK_NAME_MAX - 1u);
            out_list[count].name[TASK_NAME_MAX - 1u] = '\0';
            out_list[count].state      = cur->state;
            out_list[count].cpu_ticks  = cur->cpu_ticks;
            out_list[count].stack_size = cur->stack_size;
            out_list[count].can_kill   = cur->can_kill;
            count++;
        }
        cur = cur->next;
    } while (cur != task_list_head && count < max_count);

    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }
    return count;
}

uint32_t task_get_cpu_usage(void)
{
    return cached_cpu_usage;
}

task_t *task_get_current(void)
{
    return current_task;
}
