/*
 * HorizonOS v1.0 "Aurora"
 * include/serial.h — Драйвер последовательного порта COM1 (0x3F8)
 *
 * Используется для отладочного вывода ядра (klog) в консоль QEMU
 * (-serial stdio) и в лог-файл/канал VirtualBox, а также для
 * сохранения последних сообщений ядра в кольцевом журнале (dmesg).
 */

#ifndef HORIZON_SERIAL_H
#define HORIZON_SERIAL_H

#include "types.h"

#define COM1_PORT 0x3F8u

/* Инициализация COM1 (115200 бод, 8N1, аппаратный FIFO). */
void serial_init(void);

/* Отправить один символ / строку на COM1. */
void serial_putchar(char c);
void serial_puts(const char *s);

/* Форматированный вывод отладочного сообщения ядра на COM1 + в буфер лога. */
void klog(const char *fmt, ...);

/* Проверка, включён ли порт COM1. */
bool serial_is_ready(void);

/* Получить указатель на кольцевой лог ядра (для команды dmesg / boot.log). */
const char *serial_get_log_buffer(size_t *out_len);

#endif /* HORIZON_SERIAL_H */
