/*
 * HorizonOS v1.0 "Aurora"
 * drivers/serial.c — Драйвер COM1 (16550 UART, 0x3F8)
 */

#include <stdarg.h>
#include "serial.h"
#include "io.h"
#include "string.h"

#define SERIAL_LOG_SIZE 8192u

static bool   serial_ready = false;
static char   serial_log_buf[SERIAL_LOG_SIZE];
static size_t serial_log_len = 0u;

static void log_ring_append(char c)
{
    if (serial_log_len < SERIAL_LOG_SIZE - 1u) {
        serial_log_buf[serial_log_len++] = c;
        serial_log_buf[serial_log_len] = '\0';
    } else {
        /* Сдвигаем буфер, сохраняя свежую половину журнала */
        size_t keep = SERIAL_LOG_SIZE / 2u;
        memmove(serial_log_buf, serial_log_buf + (serial_log_len - keep), keep);
        serial_log_len = keep;
        serial_log_buf[serial_log_len++] = c;
        serial_log_buf[serial_log_len] = '\0';
    }
}

void serial_init(void)
{
    outb(COM1_PORT + 1u, 0x00u); /* Отключаем все прерывания UART */
    outb(COM1_PORT + 3u, 0x80u); /* Включаем DLAB (настройка делителя скорости) */
    outb(COM1_PORT + 0u, 0x01u); /* Делитель = 1 -> 115200 бод (младший байт) */
    outb(COM1_PORT + 1u, 0x00u); /* Старший байт делителя */
    outb(COM1_PORT + 3u, 0x03u); /* 8 бит данных, без чётности, 1 стоп-бит (8N1) */
    outb(COM1_PORT + 2u, 0xC7u); /* Включаем FIFO, очищаем буферы, порог 14 байт */
    outb(COM1_PORT + 4u, 0x0Bu); /* Разрешаем IRQ/RTS/DTR */

    /* Самодиагностика Loopback (в некоторых виртуалках помогает проверить UART) */
    outb(COM1_PORT + 4u, 0x1Eu); /* Включаем loopback-режим */
    outb(COM1_PORT + 0u, 0xAEu); /* Шлём тестовый байт */
    if (inb(COM1_PORT + 0u) != 0xAEu) {
        /* Даже если loopback не поддерживается эмулятором, в QEMU/VirtualBox
         * вывод обычно работает, поэтому переводим UART в нормальный режим. */
        outb(COM1_PORT + 4u, 0x0Fu);
        serial_ready = true;
        return;
    }

    outb(COM1_PORT + 4u, 0x0Fu); /* Обычный режим работы (RTS + DTR + OUT1 + OUT2) */
    serial_ready = true;
    klog("[SERIAL] COM1 initialized (115200 8N1)\n");
}

static bool serial_tx_empty(void)
{
    return (inb(COM1_PORT + 5u) & 0x20u) != 0u;
}

void serial_putchar(char c)
{
    uint32_t timeout = 100000u;

    log_ring_append(c);
    if (!serial_ready) {
        return;
    }

    if (c == '\n') {
        while (!serial_tx_empty() && timeout-- > 0u) {
            nop();
        }
        outb(COM1_PORT, '\r');
        timeout = 100000u;
    }

    while (!serial_tx_empty() && timeout-- > 0u) {
        nop();
    }
    outb(COM1_PORT, (uint8_t)c);
}

void serial_puts(const char *s)
{
    if (s == NULL) {
        return;
    }
    while (*s != '\0') {
        serial_putchar(*s++);
    }
}

void klog(const char *fmt, ...)
{
    char buf[512];
    va_list ap;

    va_start(ap, fmt);
    kvsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    serial_puts(buf);
}

bool serial_is_ready(void)
{
    return serial_ready;
}

const char *serial_get_log_buffer(size_t *out_len)
{
    if (out_len != NULL) {
        *out_len = serial_log_len;
    }
    return serial_log_buf;
}
