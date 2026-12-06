/*
 * HorizonOS v1.0 "Aurora"
 * include/io.h — Низкоуровневый ввод/вывод через порты x86
 *
 * На x86 CPU общается с устройствами (PIC, PIT, клавиатура, PCI, COM1...)
 * через порты ввода/вывода: инструкции IN / OUT.
 *   IN  AL, DX   — прочитать байт с порта DX в AL
 *   OUT DX, AL   — записать байт из AL на порт DX
 * Аналогично для слов (AX, 16 бит) и двойных слов (EAX, 32 бита).
 *
 * Все функции — static inline с asm volatile:
 *   - volatile запрещает компилятору удалять/переставлять вызовы;
 *   - "memory" в clobber-листе запрещает кэширование памяти между
 *     операциями с портами (важно для драйверов, где порядок важен).
 *
 * Порты — 16-битные адреса (0x0000–0xFFFF). Старший бит адреса
 * в DX игнорируется CPU, поэтому передаём uint16_t.
 */

#ifndef HORIZON_IO_H
#define HORIZON_IO_H

#include "types.h"

/* ------------------------------------------------------------------ */
/* Чтение из портов                                                    */
/* ------------------------------------------------------------------ */

/* inb — прочитать 8 бит с порта. Пример: inb(0x60) — скан-код клавиатуры. */
static inline uint8_t inb(uint16_t port)
{
    uint8_t ret;
    __asm__ volatile ("inb %1, %0"
                      : "=a"(ret)
                      : "Nd"(port));
    return ret;
}

/* inw — прочитать 16 бит с порта. Пример: inw(0xCFC) — данные PCI. */
static inline uint16_t inw(uint16_t port)
{
    uint16_t ret;
    __asm__ volatile ("inw %1, %0"
                      : "=a"(ret)
                      : "Nd"(port));
    return ret;
}

/* inl — прочитать 32 бита с порта. Пример: inl(0xCFC) — 32 бита PCI. */
static inline uint32_t inl(uint16_t port)
{
    uint32_t ret;
    __asm__ volatile ("inl %1, %0"
                      : "=a"(ret)
                      : "Nd"(port));
    return ret;
}

/* ------------------------------------------------------------------ */
/* Запись в порты                                                      */
/* ------------------------------------------------------------------ */

/* outb — записать 8 бит на порт. Пример: outb(0x20, 0x20) — EOI контроллеру PIC. */
static inline void outb(uint16_t port, uint8_t val)
{
    __asm__ volatile ("outb %0, %1"
                      :
                      : "a"(val), "Nd"(port));
}

/* outw — записать 16 бит на порт. */
static inline void outw(uint16_t port, uint16_t val)
{
    __asm__ volatile ("outw %0, %1"
                      :
                      : "a"(val), "Nd"(port));
}

/* outl — записать 32 бита на порт. Пример: outl(0xCF8, addr) — адрес PCI. */
static inline void outl(uint16_t port, uint32_t val)
{
    __asm__ volatile ("outl %0, %1"
                      :
                      : "a"(val), "Nd"(port));
}

/* ------------------------------------------------------------------ */
/* io_wait — короткая задержка после записи в порт                     */
/* ------------------------------------------------------------------ */
/* Некоторые устройства (старый PIC 8259, контроллер 8042) нуждаются
 * в ~1 мкс паузы после команды, чтобы успеть обработать её.
 * Классический приём: чтение с «пустого» порта 0x80 (POST-код),
 * который ни к чему не подключён, но чтение занимает время на шине.
 * Используется в драйверах клавиатуры/мыши (Фаза 3).                  */

static inline void io_wait(void)
{
    __asm__ volatile ("outb %%al, $0x80" : : "a"((uint8_t)0));
}

/* ------------------------------------------------------------------ */
/* Алиасы в стиле OSDev (для совместимости с учебными примерами)        */
/* ------------------------------------------------------------------ */

static inline uint8_t  inportb(uint16_t port)  { return inb(port); }
static inline uint16_t inportw(uint16_t port)  { return inw(port); }
static inline uint32_t inportl(uint16_t port)  { return inl(port); }
static inline void     outportb(uint16_t port, uint8_t val)  { outb(port, val); }
static inline void     outportw(uint16_t port, uint16_t val) { outw(port, val); }
static inline void     outportl(uint16_t port, uint32_t val) { outl(port, val); }

/* ------------------------------------------------------------------ */
/* Управление прерываниями CPU                                         */
/* ------------------------------------------------------------------ */
/* CLI — Clear Interrupt Flag: запретить аппаратные прерывания.        */
/* STI — Set Interrupt Flag: разрешить аппаратные прерывания.         */
/* Используются в планировщике (Фаза 4) при критических секциях,       */
/* где нельзя допустить переключение задачи посреди операции.          */

static inline void cli(void)
{
    __asm__ volatile ("cli" ::: "memory");
}

static inline void sti(void)
{
    __asm__ volatile ("sti" ::: "memory");
}

/* ------------------------------------------------------------------ */
/* HLT — остановить CPU до следующего прерывания                       */
/* ------------------------------------------------------------------ */
/* Главный цикл ядра (kernel.c, Фаза 5) в простое вызывает hlt(),
 * чтобы не крутить CPU на 100% вхолостую. Пробуждение — по IRQ.      */

static inline void hlt(void)
{
    __asm__ volatile ("hlt" ::: "memory");
}

/* ------------------------------------------------------------------ */
/* NOP — пустая инструкция (1 такт, выравнивание кода)                 */
/* ------------------------------------------------------------------ */

static inline void nop(void)
{
    __asm__ volatile ("nop" ::: "memory");
}

static inline void wbinvd(void)
{
    __asm__ volatile ("wbinvd" ::: "memory");
}

static inline void cpuid(uint32_t leaf, uint32_t *eax, uint32_t *ebx,
                         uint32_t *ecx, uint32_t *edx)
{
    __asm__ volatile ("cpuid"
                      : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
                      : "a"(leaf), "c"(0u));
}

static inline uint64_t rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t val)
{
    uint32_t lo = (uint32_t)(val & 0xFFFFFFFFu);
    uint32_t hi = (uint32_t)(val >> 32);
    __asm__ volatile ("wrmsr" : : "a"(lo), "d"(hi), "c"(msr));
}

#endif /* HORIZON_IO_H */
