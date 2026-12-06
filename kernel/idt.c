/*
 * HorizonOS v1.0 "Aurora"
 * kernel/idt.c — Инициализация IDT, ремаппинг PIC 8259A и Horizon BSOD Panic
 */

#include "idt.h"
#include "gdt.h"
#include "io.h"
#include "string.h"
#include "serial.h"
#include "graphics.h"

/* Порты первичного (Master) и вторичного (Slave) контроллеров PIC 8259A */
#define PIC1_CMD   0x20u
#define PIC1_DATA  0x21u
#define PIC2_CMD   0xA0u
#define PIC2_DATA  0xA1u

#define PIC_EOI    0x20u
#define ICW1_ICW4  0x01u
#define ICW1_INIT  0x10u
#define ICW4_8086  0x01u

/* Таблица из 256 шлюзов IDT и зарегистрированные C-обработчики */
static idt_entry_t   idt_entries[IDT_ENTRIES];
static idt_ptr_t     idt_ptr;
static isr_handler_t interrupt_handlers[IDT_ENTRIES];

/* Внешние стабы из boot/interrupts.asm */
extern void isr0(void);  extern void isr1(void);  extern void isr2(void);
extern void isr3(void);  extern void isr4(void);  extern void isr5(void);
extern void isr6(void);  extern void isr7(void);  extern void isr8(void);
extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void);
extern void isr15(void); extern void isr16(void); extern void isr17(void);
extern void isr18(void); extern void isr19(void); extern void isr20(void);
extern void isr21(void); extern void isr22(void); extern void isr23(void);
extern void isr24(void); extern void isr25(void); extern void isr26(void);
extern void isr27(void); extern void isr28(void); extern void isr29(void);
extern void isr30(void); extern void isr31(void);

extern void irq0(void);  extern void irq1(void);  extern void irq2(void);
extern void irq3(void);  extern void irq4(void);  extern void irq5(void);
extern void irq6(void);  extern void irq7(void);  extern void irq8(void);
extern void irq9(void);  extern void irq10(void); extern void irq11(void);
extern void irq12(void); extern void irq13(void); extern void irq14(void);
extern void irq15(void);

/* Названия 32 аппаратных исключений процессора x86 */
static const char *exception_messages[32] = {
    "Division By Zero (#DE)",
    "Debug Exception (#DB)",
    "Non-Maskable Interrupt (NMI)",
    "Breakpoint (#BP)",
    "Overflow (#OF)",
    "Bound Range Exceeded (#BR)",
    "Invalid Opcode (#UD)",
    "Device Not Available (#NM)",
    "Double Fault (#DF)",
    "Coprocessor Segment Overrun",
    "Invalid TSS (#TS)",
    "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)",
    "General Protection Fault (#GP)",
    "Page Fault (#PF)",
    "Reserved Exception (15)",
    "x87 FPU Floating-Point Error (#MF)",
    "Alignment Check (#AC)",
    "Machine Check (#MC)",
    "SIMD Floating-Point Exception (#XM)",
    "Virtualization Exception (#VE)",
    "Control Protection Exception (#CP)",
    "Reserved Exception (22)",
    "Reserved Exception (23)",
    "Reserved Exception (24)",
    "Reserved Exception (25)",
    "Reserved Exception (26)",
    "Reserved Exception (27)",
    "Hypervisor Injection Exception (#HV)",
    "VMM Communication Exception (#VC)",
    "Security Exception (#SX)",
    "Reserved Exception (31)"
};

/*
 * idt_set_gate — записывает адрес и флаги обработчика в слот IDT.
 */
static void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags)
{
    idt_entries[num].base_low  = (uint16_t)(base & 0xFFFFu);
    idt_entries[num].base_high = (uint16_t)((base >> 16) & 0xFFFFu);
    idt_entries[num].selector  = sel;
    idt_entries[num].always0   = 0u;
    idt_entries[num].flags     = flags;
}

/*
 * pic_remap — переносит аппаратные IRQ 0..15 с пересекающихся векторов
 * BIOS (8..15) на свободные векторы IDT 32..47.
 */
static void pic_remap(void)
{
    /* ICW1: запускаем последовательность инициализации в каскадном режиме */
    outb(PIC1_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();
    outb(PIC2_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();

    /* ICW2: базовые смещения векторов IDT */
    outb(PIC1_DATA, PIC1_OFFSET); /* IRQ 0..7  -> IDT 32..39 */
    io_wait();
    outb(PIC2_DATA, PIC2_OFFSET); /* IRQ 8..15 -> IDT 40..47 */
    io_wait();

    /* ICW3: каскадирование (Slave подключён к линии IRQ2 Master) */
    outb(PIC1_DATA, 0x04u);
    io_wait();
    outb(PIC2_DATA, 0x02u);
    io_wait();

    /* ICW4: режим 8086 */
    outb(PIC1_DATA, ICW4_8086);
    io_wait();
    outb(PIC2_DATA, ICW4_8086);
    io_wait();

    /* По умолчанию разрешаем все IRQ кроме неиспользуемых?
     * Безопаснее замаскировать всё, кроме каскада (IRQ2), а драйверы
     * сами размаскируют нужные линии по мере инициализации. */
    outb(PIC1_DATA, 0xFBu); /* открыта только линия каскада IRQ2 */
    outb(PIC2_DATA, 0xFFu);
}

void pic_clear_mask(uint8_t irq_line)
{
    uint16_t port;
    uint8_t value;

    if (irq_line < 8u) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq_line = (uint8_t)(irq_line - 8u);
    }
    value = (uint8_t)(inb(port) & ~(1u << irq_line));
    outb(port, value);
}

void pic_set_mask(uint8_t irq_line)
{
    uint16_t port;
    uint8_t value;

    if (irq_line < 8u) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq_line = (uint8_t)(irq_line - 8u);
    }
    value = (uint8_t)(inb(port) | (1u << irq_line));
    outb(port, value);
}

void pic_send_eoi(uint8_t irq_line)
{
    if (irq_line >= 8u) {
        outb(PIC2_CMD, PIC_EOI);
    }
    outb(PIC1_CMD, PIC_EOI);
}

/* Чтение In-Service Register (ISR) контроллера PIC для отлова ложных IRQ7/IRQ15 */
static uint16_t pic_get_isr(void)
{
    outb(PIC1_CMD, 0x0Bu);
    outb(PIC2_CMD, 0x0Bu);
    return (uint16_t)inb(PIC1_CMD) | ((uint16_t)inb(PIC2_CMD) << 8);
}

static uint32_t read_cr2(void)
{
    uint32_t val;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(val));
    return val;
}

static uint32_t read_cr0(void)
{
    uint32_t val;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(val));
    return val;
}

static uint32_t read_cr3(void)
{
    uint32_t val;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(val));
    return val;
}

void idt_init(void)
{
    uint32_t i;
    uint8_t flags = IDT_FLAG_PRESENT | IDT_FLAG_RING0 | IDT_GATE_INT32;

    memset(&idt_entries, 0, sizeof(idt_entries));
    memset(interrupt_handlers, 0, sizeof(interrupt_handlers));

    /* Сначала перепрограммируем PIC 8259A */
    pic_remap();

    /* Заполняем ISR 0..31 */
    idt_set_gate(0,  (uint32_t)(uintptr_t)isr0,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(1,  (uint32_t)(uintptr_t)isr1,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(2,  (uint32_t)(uintptr_t)isr2,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(3,  (uint32_t)(uintptr_t)isr3,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(4,  (uint32_t)(uintptr_t)isr4,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(5,  (uint32_t)(uintptr_t)isr5,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(6,  (uint32_t)(uintptr_t)isr6,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(7,  (uint32_t)(uintptr_t)isr7,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(8,  (uint32_t)(uintptr_t)isr8,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(9,  (uint32_t)(uintptr_t)isr9,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(10, (uint32_t)(uintptr_t)isr10, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(11, (uint32_t)(uintptr_t)isr11, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(12, (uint32_t)(uintptr_t)isr12, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(13, (uint32_t)(uintptr_t)isr13, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(14, (uint32_t)(uintptr_t)isr14, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(15, (uint32_t)(uintptr_t)isr15, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(16, (uint32_t)(uintptr_t)isr16, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(17, (uint32_t)(uintptr_t)isr17, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(18, (uint32_t)(uintptr_t)isr18, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(19, (uint32_t)(uintptr_t)isr19, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(20, (uint32_t)(uintptr_t)isr20, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(21, (uint32_t)(uintptr_t)isr21, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(22, (uint32_t)(uintptr_t)isr22, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(23, (uint32_t)(uintptr_t)isr23, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(24, (uint32_t)(uintptr_t)isr24, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(25, (uint32_t)(uintptr_t)isr25, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(26, (uint32_t)(uintptr_t)isr26, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(27, (uint32_t)(uintptr_t)isr27, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(28, (uint32_t)(uintptr_t)isr28, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(29, (uint32_t)(uintptr_t)isr29, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(30, (uint32_t)(uintptr_t)isr30, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(31, (uint32_t)(uintptr_t)isr31, GDT_KERNEL_CODE_SEL, flags);

    /* Заполняем IRQ 0..15 (векторы 32..47) */
    idt_set_gate(32, (uint32_t)(uintptr_t)irq0,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(33, (uint32_t)(uintptr_t)irq1,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(34, (uint32_t)(uintptr_t)irq2,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(35, (uint32_t)(uintptr_t)irq3,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(36, (uint32_t)(uintptr_t)irq4,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(37, (uint32_t)(uintptr_t)irq5,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(38, (uint32_t)(uintptr_t)irq6,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(39, (uint32_t)(uintptr_t)irq7,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(40, (uint32_t)(uintptr_t)irq8,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(41, (uint32_t)(uintptr_t)irq9,  GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(42, (uint32_t)(uintptr_t)irq10, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(43, (uint32_t)(uintptr_t)irq11, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(44, (uint32_t)(uintptr_t)irq12, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(45, (uint32_t)(uintptr_t)irq13, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(46, (uint32_t)(uintptr_t)irq14, GDT_KERNEL_CODE_SEL, flags);
    idt_set_gate(47, (uint32_t)(uintptr_t)irq15, GDT_KERNEL_CODE_SEL, flags);

    /* Остальные векторы направляем на безопасную заглушку isr31 до регистрации */
    for (i = 48u; i < IDT_ENTRIES; i++) {
        idt_set_gate((uint8_t)i, (uint32_t)(uintptr_t)isr31,
                     GDT_KERNEL_CODE_SEL, flags);
    }

    idt_ptr.limit = (uint16_t)(sizeof(idt_entries) - 1u);
    idt_ptr.base  = (uint32_t)(uintptr_t)&idt_entries[0];

    __asm__ volatile ("lidt (%0)" : : "r"(&idt_ptr) : "memory");
}

void register_interrupt_handler(uint8_t vector, isr_handler_t handler)
{
    interrupt_handlers[vector] = handler;
}

/* Fallback-вывод BSOD в текстовый буфер VGA (0xB8000), если графика ещё не готова */
static void vga_panic_print(const char *lines[], int line_count)
{
    volatile uint16_t *vga = (volatile uint16_t *)0xB8000;
    int row, col;

    /* Заливка тёмно-синим фоном (0x1F = белый текст на синем фоне) */
    for (row = 0; row < 25; row++) {
        for (col = 0; col < 80; col++) {
            vga[row * 80 + col] = (uint16_t)((0x1Fu << 8) | ' ');
        }
    }
    for (row = 0; row < line_count && row < 25; row++) {
        const char *s = lines[row];
        for (col = 0; col < 80 && s[col] != '\0'; col++) {
            vga[row * 80 + col] = (uint16_t)((0x1Fu << 8) | (uint8_t)s[col]);
        }
    }
}

void kernel_panic(const char *message, const registers_t *regs)
{
    static char l0[96], l1[96], l2[96], l3[96], l4[96], l5[96], l6[96];
    static char l7[96], l8[96], l9[96], l10[96], l11[96], l12[96];
    const char *lines[13];
    uint32_t cr2 = read_cr2();
    uint32_t cr0 = read_cr0();
    uint32_t cr3 = read_cr3();
    int i;

    cli();

    ksnprintf(l0, sizeof(l0), "HORIZON OS v1.0 \"AURORA\"  —  CRITICAL KERNEL PANIC (BSOD)");
    ksnprintf(l1, sizeof(l1), "Reason: %s", message ? message : "Unknown Kernel Fault");

    if (regs != NULL) {
        const char *exc = (regs->int_no < 32u)
                              ? exception_messages[regs->int_no]
                              : "Software / Fatal Trap";
        ksnprintf(l2, sizeof(l2), "Exception #%u: %s  |  Error Code: 0x%08X",
                  regs->int_no, exc, regs->err_code);
        ksnprintf(l3, sizeof(l3), "--------------------------------------------------------------------------");
        ksnprintf(l4, sizeof(l4), "EAX: 0x%08X   EBX: 0x%08X   ECX: 0x%08X   EDX: 0x%08X",
                  regs->eax, regs->ebx, regs->ecx, regs->edx);
        ksnprintf(l5, sizeof(l5), "ESI: 0x%08X   EDI: 0x%08X   EBP: 0x%08X   ESP: 0x%08X",
                  regs->esi, regs->edi, regs->ebp, regs->esp);
        ksnprintf(l6, sizeof(l6), "EIP: 0x%08X   CS : 0x%04X       EFLAGS: 0x%08X",
                  regs->eip, regs->cs & 0xFFFFu, regs->eflags);
        ksnprintf(l7, sizeof(l7), "DS : 0x%04X       ES : 0x%04X       FS : 0x%04X       GS : 0x%04X",
                  regs->ds & 0xFFFFu, regs->es & 0xFFFFu,
                  regs->fs & 0xFFFFu, regs->gs & 0xFFFFu);
        ksnprintf(l8, sizeof(l8), "CR0: 0x%08X   CR2: 0x%08X   CR3: 0x%08X",
                  cr0, cr2, cr3);
        if (regs->int_no == 14u) {
            ksnprintf(l9, sizeof(l9), "Page Fault Details: %s | %s | %s | %s",
                      (regs->err_code & 1u) ? "Protection" : "Non-Present",
                      (regs->err_code & 2u) ? "Write" : "Read",
                      (regs->err_code & 4u) ? "User" : "Supervisor",
                      (regs->err_code & 16u) ? "InstFetch" : "DataAccess");
        } else {
            ksnprintf(l9, sizeof(l9), "System state captured safely. Multitasking halted.");
        }
    } else {
        ksnprintf(l2, sizeof(l2), "Manual Panic / Hardware Initialization Failure");
        ksnprintf(l3, sizeof(l3), "--------------------------------------------------------------------------");
        ksnprintf(l4, sizeof(l4), "CR0: 0x%08X   CR2: 0x%08X   CR3: 0x%08X",
                  cr0, cr2, cr3);
        ksnprintf(l5, sizeof(l5), "No CPU exception frame provided.");
        l6[0] = '\0'; l7[0] = '\0'; l8[0] = '\0'; l9[0] = '\0';
    }

    ksnprintf(l10, sizeof(l10), "--------------------------------------------------------------------------");
    ksnprintf(l11, sizeof(l11), "Check COM1 serial output for full diagnostic trace.");
    ksnprintf(l12, sizeof(l12), "CPU halted. Please reboot VirtualBox / QEMU or reset your PC.");

    lines[0] = l0;  lines[1] = l1;  lines[2] = l2;  lines[3] = l3;
    lines[4] = l4;  lines[5] = l5;  lines[6] = l6;  lines[7] = l7;
    lines[8] = l8;  lines[9] = l9;  lines[10] = l10; lines[11] = l11;
    lines[12] = l12;

    /* Дублируем дамп в COM1 для быстрой отладки */
    klog("\n================ HORIZON KERNEL PANIC ================\n");
    for (i = 0; i < 13; i++) {
        if (lines[i][0] != '\0') {
            klog("%s\n", lines[i]);
        }
    }
    klog("======================================================\n");

    /* Если графический фреймбуфер уже инициализирован — рисуем BSOD в LFB */
    if (gfx_is_initialized()) {
        gfx_draw_bsod(lines, 13);
    } else {
        vga_panic_print(lines, 13);
    }

    for (;;) {
        cli();
        hlt();
    }
}

void isr_handler(registers_t *regs)
{
    if (regs->int_no < IDT_ENTRIES && interrupt_handlers[regs->int_no] != NULL) {
        interrupt_handlers[regs->int_no](regs);
        return;
    }

    /* Неперехваченное исключение CPU — вызываем BSOD */
    kernel_panic("Unhandled CPU Exception", regs);
}

void irq_handler(registers_t *regs)
{
    uint8_t irq_line;

    if (regs->int_no < 32u || regs->int_no > 47u) {
        return;
    }

    irq_line = (uint8_t)(regs->int_no - 32u);

    /* Проверка ложного прерывания (Spurious IRQ7 / IRQ15) */
    if (irq_line == 7u) {
        if ((pic_get_isr() & (1u << 7)) == 0u) {
            return; /* Ложное IRQ7: EOI не отправляется */
        }
    } else if (irq_line == 15u) {
        if ((pic_get_isr() & (1u << 15)) == 0u) {
            outb(PIC1_CMD, PIC_EOI); /* Для Master всё же нужен EOI за каскад */
            return;
        }
    }

    /* ВАЖНО: отправляем EOI ДО вызова обработчика!
     * Планировщик в IRQ0 может переключиться на новую задачу через task_switch(),
     * и если EOI не был послан заранее, PIC останется заблокированным. */
    pic_send_eoi(irq_line);

    if (interrupt_handlers[regs->int_no] != NULL) {
        interrupt_handlers[regs->int_no](regs);
    }
}
