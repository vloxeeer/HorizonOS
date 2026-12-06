/*
 * HorizonOS v1.0 "Aurora"
 * drivers/mouse.c — Драйвер PS/2 мыши (8042 Auxiliary Port, IRQ12)
 */

#include "mouse.h"
#include "idt.h"
#include "io.h"
#include "serial.h"

#define PS2_DATA_PORT   0x60u
#define PS2_STATUS_PORT 0x64u
#define PS2_CMD_PORT    0x64u

static volatile int32_t mouse_x = 512;
static volatile int32_t mouse_y = 384;
static volatile int32_t mouse_max_w = 1024;
static volatile int32_t mouse_max_h = 768;
static volatile int32_t mouse_scroll = 0;

static volatile bool mouse_left   = false;
static volatile bool mouse_right  = false;
static volatile bool mouse_middle = false;
static bool          mouse_has_wheel = false;

static uint8_t mouse_cycle = 0u;
static uint8_t mouse_packet[4];

static bool ps2_wait_write(void)
{
    uint32_t timeout = 100000u;
    while (timeout-- > 0u) {
        if ((inb(PS2_STATUS_PORT) & 0x02u) == 0u) {
            return true;
        }
        nop();
    }
    return false;
}

static bool ps2_wait_read(void)
{
    uint32_t timeout = 100000u;
    while (timeout-- > 0u) {
        if ((inb(PS2_STATUS_PORT) & 0x01u) != 0u) {
            return true;
        }
        nop();
    }
    return false;
}

static void ps2_flush_output(void)
{
    uint32_t guard = 64u;
    while ((inb(PS2_STATUS_PORT) & 0x01u) != 0u && guard-- > 0u) {
        (void)inb(PS2_DATA_PORT);
    }
}

static uint8_t mouse_write(uint8_t byte)
{
    ps2_wait_write();
    outb(PS2_CMD_PORT, 0xD4u); /* Следующий байт предназначен для мыши (aux) */
    ps2_wait_write();
    outb(PS2_DATA_PORT, byte);

    if (ps2_wait_read()) {
        return inb(PS2_DATA_PORT); /* Ожидаем 0xFA (ACK) */
    }
    return 0xFFu;
}

static void mouse_set_rate(uint8_t rate)
{
    mouse_write(0xF3u);
    mouse_write(rate);
}

static void mouse_irq_callback(registers_t *regs)
{
    uint8_t status;
    uint8_t data;
    uint8_t packet_len = mouse_has_wheel ? 4u : 3u;

    (void)regs;

    status = inb(PS2_STATUS_PORT);
    if ((status & 0x01u) == 0u || (status & 0x20u) == 0u) {
        return; /* Байт не от мыши */
    }

    data = inb(PS2_DATA_PORT);

    /* Синхронизация первого байта: в протоколе PS/2 бит 3 первого байта
     * всегда равен 1. Если он 0 — ждём начала следующего пакета. */
    if (mouse_cycle == 0u && (data & 0x08u) == 0u) {
        return;
    }

    mouse_packet[mouse_cycle++] = data;

    if (mouse_cycle < packet_len) {
        return;
    }
    mouse_cycle = 0u;

    /* Игнорируем пакет при аппаратном переполнении осей X/Y */
    if ((mouse_packet[0] & 0xC0u) != 0u) {
        return;
    }

    {
        int32_t dx = (int32_t)mouse_packet[1];
        int32_t dy = (int32_t)mouse_packet[2];

        /* Расширение знака 9-битных смещений с учётом битов 4 и 5 байта 0 */
        if ((mouse_packet[0] & 0x10u) != 0u) {
            dx |= (int32_t)0xFFFFFF00u;
        }
        if ((mouse_packet[0] & 0x20u) != 0u) {
            dy |= (int32_t)0xFFFFFF00u;
        }

        /* В PS/2 ось Y направлена вверх, а на экране — вниз */
        mouse_x += dx;
        mouse_y -= dy;

        if (mouse_x < 0) mouse_x = 0;
        if (mouse_y < 0) mouse_y = 0;
        if (mouse_x >= mouse_max_w) mouse_x = mouse_max_w - 1;
        if (mouse_y >= mouse_max_h) mouse_y = mouse_max_h - 1;

        mouse_left   = (mouse_packet[0] & 0x01u) != 0u;
        mouse_right  = (mouse_packet[0] & 0x02u) != 0u;
        mouse_middle = (mouse_packet[0] & 0x04u) != 0u;

        if (mouse_has_wheel) {
            int8_t dz = (int8_t)(mouse_packet[3] & 0x0Fu);
            if ((dz & 0x08) != 0) {
                dz = (int8_t)(dz | (int8_t)0xF0);
            }
            mouse_scroll += (int32_t)dz;
        }
    }
}

void mouse_init(int32_t screen_width, int32_t screen_height)
{
    uint8_t status;
    uint8_t dev_id;

    mouse_set_bounds(screen_width, screen_height);
    mouse_x = mouse_max_w / 2;
    mouse_y = mouse_max_h / 2;

    ps2_flush_output();

    /* Включаем вспомогательный порт 8042 (PS/2 Mouse) */
    ps2_wait_write();
    outb(PS2_CMD_PORT, 0xA8u);

    /* Читаем Compaq Status Byte (0x20) и включаем IRQ12 (бит 1),
     * сбрасываем Disable Mouse Clock (бит 5). */
    ps2_wait_write();
    outb(PS2_CMD_PORT, 0x20u);
    if (ps2_wait_read()) {
        status = (uint8_t)((inb(PS2_DATA_PORT) | 0x02u) & ~0x20u);
        ps2_wait_write();
        outb(PS2_CMD_PORT, 0x60u);
        ps2_wait_write();
        outb(PS2_DATA_PORT, status);
    }

    /* Устанавливаем параметры по умолчанию (0xF6) */
    mouse_write(0xF6u);

    /* Попытка активировать расширенный протокол IntelliMouse (колесо прокрутки):
     * магическая последовательность частоты 200 -> 100 -> 80, затем Get ID (0xF2). */
    mouse_set_rate(200u);
    mouse_set_rate(100u);
    mouse_set_rate(80u);
    mouse_write(0xF2u);
    dev_id = ps2_wait_read() ? inb(PS2_DATA_PORT) : 0u;
    mouse_has_wheel = (dev_id == 3u || dev_id == 4u);

    /* Включаем передачу пакетов от мыши (0xF4) */
    mouse_write(0xF4u);
    ps2_flush_output();

    register_interrupt_handler(IRQ12, mouse_irq_callback);
    pic_clear_mask(2u);  /* Каскад PIC2 */
    pic_clear_mask(12u); /* Линия PS/2 мыши */

    klog("[MOUSE] PS/2 mouse initialized (wheel=%s, bounds=%dx%d)\n",
         mouse_has_wheel ? "yes" : "no", mouse_max_w, mouse_max_h);
}

void mouse_set_bounds(int32_t screen_width, int32_t screen_height)
{
    if (screen_width > 0) mouse_max_w = screen_width;
    if (screen_height > 0) mouse_max_h = screen_height;
    if (mouse_x >= mouse_max_w) mouse_x = mouse_max_w - 1;
    if (mouse_y >= mouse_max_h) mouse_y = mouse_max_h - 1;
}

void mouse_get_state(mouse_state_t *out_state)
{
    uint32_t eflags;

    if (out_state == NULL) {
        return;
    }

    __asm__ volatile ("pushf\n\tpop %0\n\tcli" : "=r"(eflags) : : "memory");
    out_state->x            = mouse_x;
    out_state->y            = mouse_y;
    out_state->left_btn     = mouse_left;
    out_state->right_btn    = mouse_right;
    out_state->middle_btn   = mouse_middle;
    out_state->has_wheel    = mouse_has_wheel;
    out_state->scroll_delta = mouse_scroll;
    mouse_scroll = 0;
    if ((eflags & (1u << 9)) != 0u) {
        sti();
    }
}

int32_t mouse_get_x(void)
{
    return mouse_x;
}

int32_t mouse_get_y(void)
{
    return mouse_y;
}
