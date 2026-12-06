/*
 * HorizonOS v1.0 "Aurora"
 * include/idt.h — Interrupt Descriptor Table (IDT), PIC 8259A и BSOD Panic
 *
 * IDT связывает 256 векторов прерываний с их обработчиками:
 *   0..31  — исключения процессора (ISR: Divide Error, Page Fault, GPF...)
 *   32..47 — аппаратные прерывания IRQ 0..15 после перепрограммирования PIC
 *   48..255 — зарезервировано для программных прерываний (syscalls и т.д.)
 */

#ifndef HORIZON_IDT_H
#define HORIZON_IDT_H

#include "types.h"

/* Количество векторов IDT */
#define IDT_ENTRIES 256u

/* Базовые векторы после ремаппинга контроллера PIC 8259A */
#define PIC1_OFFSET 32u
#define PIC2_OFFSET 40u

/* Номера аппаратных прерываний (векторы IDT = 32 + IRQ) */
#define IRQ0  32u
#define IRQ1  33u
#define IRQ2  34u
#define IRQ3  35u
#define IRQ4  36u
#define IRQ5  37u
#define IRQ6  38u
#define IRQ7  39u
#define IRQ8  40u
#define IRQ9  41u
#define IRQ10 42u
#define IRQ11 43u
#define IRQ12 44u
#define IRQ13 45u
#define IRQ14 46u
#define IRQ15 47u

/* Типы шлюзов IDT */
#define IDT_FLAG_PRESENT    0x80u
#define IDT_FLAG_RING0      0x00u
#define IDT_FLAG_RING3      0x60u
#define IDT_GATE_INT32      0x0Eu  /* 32-bit Interrupt Gate (сбрасывает IF) */
#define IDT_GATE_TRAP32     0x0Fu  /* 32-bit Trap Gate (оставляет IF) */

/*
 * Структура registers_t — снимок всех регистров на стеке при входе
 * в isr_common_stub / irq_common_stub (см. контракт в boot/interrupts.asm).
 */
typedef struct registers {
    uint32_t gs, fs, es, ds;
    uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax;
    uint32_t int_no, err_code;
    uint32_t eip, cs, eflags, useresp, ss;
} __attribute__((packed)) registers_t;

/* Один 8-байтовый дескриптор (gate) в таблице IDT */
typedef struct {
    uint16_t base_low;   /* Младшие 16 бит адреса обработчика */
    uint16_t selector;   /* Селектор сегмента кода (0x08 — Kernel Code) */
    uint8_t  always0;    /* Всегда 0 */
    uint8_t  flags;      /* Флаги: P | DPL | Gate Type */
    uint16_t base_high;  /* Старшие 16 бит адреса обработчика */
} __attribute__((packed)) idt_entry_t;

/* Указатель IDTR — передаётся инструкции LIDT */
typedef struct {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) idt_ptr_t;

/* Инициализация PIC 8259A и таблицы IDT (256 векторов). */
void idt_init(void);

/* Регистрация C-обработчика для вектора прерывания (ISR или IRQ). */
void register_interrupt_handler(uint8_t vector, isr_handler_t handler);

/* Разрешение / маскирование отдельной линии IRQ (0..15) на PIC 8259A. */
void pic_clear_mask(uint8_t irq_line);
void pic_set_mask(uint8_t irq_line);

/* Отправка End Of Interrupt контроллеру PIC. */
void pic_send_eoi(uint8_t irq_line);

/* Аварийная остановка ядра с выводом Horizon BSOD Panic Screen. */
void kernel_panic(const char *message, const registers_t *regs);

/* Вызывается из boot/interrupts.asm */
void isr_handler(registers_t *regs);
void irq_handler(registers_t *regs);

#endif /* HORIZON_IDT_H */
