/*
 * HorizonOS v1.0 "Aurora"
 * include/task.h — Вытесняющая многозадачность и планировщик (Preemptive Multitasking)
 */

#ifndef HORIZON_TASK_H
#define HORIZON_TASK_H

#include "types.h"

#define TASK_NAME_MAX   32u
#define TASK_STACK_SIZE 8192u
#define TASK_QUANTUM_MS 10u

typedef enum {
    TASK_READY = 0,
    TASK_RUNNING,
    TASK_SLEEPING,
    TASK_TERMINATED
} task_state_t;

typedef struct task {
    uint32_t     id;
    char         name[TASK_NAME_MAX];
    task_state_t state;
    uint32_t    *esp;         /* Текущий указатель стека задачи */
    uint8_t     *stack_base;  /* Начало буфера стека (для kfree) */
    uint32_t     stack_size;
    void       (*entry)(void);
    uint32_t     cpu_ticks;   /* Всего тиков PIT, полученных задачей */
    uint32_t     sleep_until; /* Время пробуждения в мс */
    bool         can_kill;    /* false для системного ядра (PID 0) */
    bool         is_idle;     /* true для idle-потока (учёт нагрузки CPU) */
    struct task *next;
} task_t;

/* Алиас pcb_t (Process Control Block) по ТЗ */
typedef task_t pcb_t;

/* Информация о задаче для команды ps и System Monitor */
typedef struct {
    uint32_t     id;
    char         name[TASK_NAME_MAX];
    task_state_t state;
    uint32_t     cpu_ticks;
    uint32_t     stack_size;
    bool         can_kill;
} task_info_t;

/* Инициализация подсистемы многозадачности (превращает поток загрузки в PID 0). */
void task_init(void);

/* Создать новый поток ядра и поставить его в очередь планировщика. */
task_t *create_kernel_thread(const char *name, void (*entry)(void));

/* Ассемблерное переключение контекста из boot/interrupts.asm */
extern void task_switch(uint32_t **old_esp, uint32_t *new_esp);

/* Вызывается из обработчика таймера PIT IRQ0 (1000 Гц). */
void task_schedule_tick(void);

/* Добровольно уступить квант времени другой задаче. */
void task_yield(void);

/* Усыпить текущую задачу на ms миллисекунд (отдаёт CPU другим потокам). */
void task_sleep(uint32_t ms);

/* Принудительное завершение задачи по PID (возвращает false для PID 0 / не найденной). */
bool task_kill(uint32_t pid);

/* Освобождение памяти завершённых потоков (вызывается из главного цикла). */
void task_reap_terminated(void);

/* Защита критических участков от вытеснения (не блокирует IRQ, но откладывает switch). */
void task_preempt_disable(void);
void task_preempt_enable(void);

/* Снимок списка активных задач и текущей загрузки CPU (0..100%). */
uint32_t task_list_snapshot(task_info_t *out_list, uint32_t max_count);
uint32_t task_get_cpu_usage(void);
task_t  *task_get_current(void);

/* Получить указатель на служебный idle-флаг / пометить задачу как idle */
void task_mark_idle(task_t *t);

#endif /* HORIZON_TASK_H */
