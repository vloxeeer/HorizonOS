/*
 * HorizonOS v1.0 "Aurora"
 * drivers/rtc.c — Чтение часов реального времени из CMOS (0x70 / 0x71)
 */

#include "rtc.h"
#include "io.h"
#include "string.h"
#include "serial.h"

#define CMOS_ADDR 0x70u
#define CMOS_DATA 0x71u

static uint8_t cmos_read(uint8_t reg)
{
    /* Старший бит (0x80) запрещает NMI на время выбора регистра,
     * хотя сразу после чтения лучше не оставлять его замаскированным. */
    outb(CMOS_ADDR, reg);
    return inb(CMOS_DATA);
}

static bool cmos_update_in_progress(void)
{
    outb(CMOS_ADDR, 0x0Au);
    return (inb(CMOS_DATA) & 0x80u) != 0u;
}

static uint8_t bcd_to_bin(uint8_t bcd)
{
    return (uint8_t)(((bcd >> 4) * 10u) + (bcd & 0x0Fu));
}

static void rtc_read_raw(rtc_time_t *t, uint8_t *century_out)
{
    while (cmos_update_in_progress()) {
        nop();
    }

    t->second     = cmos_read(0x00u);
    t->minute     = cmos_read(0x02u);
    t->hour       = cmos_read(0x04u);
    t->weekday    = cmos_read(0x06u);
    t->day        = cmos_read(0x07u);
    t->month      = cmos_read(0x08u);
    t->year       = cmos_read(0x09u);
    *century_out  = cmos_read(0x32u);
}

void rtc_read(rtc_time_t *out_time)
{
    rtc_time_t last;
    uint8_t century = 0u;
    uint8_t last_century = 0u;
    uint8_t reg_b;
    uint32_t retries = 16u;

    if (out_time == NULL) {
        return;
    }

    /* Читаем дважды подряд до полного совпадения (защита от перескока секунды) */
    rtc_read_raw(out_time, &century);
    do {
        last = *out_time;
        last_century = century;
        rtc_read_raw(out_time, &century);
    } while (retries-- > 0u &&
             (last.second != out_time->second ||
              last.minute != out_time->minute ||
              last.hour   != out_time->hour   ||
              last.day    != out_time->day    ||
              last.month  != out_time->month  ||
              last.year   != out_time->year   ||
              last_century != century));

    reg_b = cmos_read(0x0Bu);

    /* Если бит 2 регистра B сброшен — значения в формате BCD */
    if ((reg_b & 0x04u) == 0u) {
        out_time->second = bcd_to_bin(out_time->second);
        out_time->minute = bcd_to_bin(out_time->minute);
        /* Бит 7 часа хранит признак PM в 12-часовом режиме */
        out_time->hour   = (uint8_t)(bcd_to_bin(out_time->hour & 0x7Fu) |
                                     (out_time->hour & 0x80u));
        out_time->day    = bcd_to_bin(out_time->day);
        out_time->month  = bcd_to_bin(out_time->month);
        out_time->year   = bcd_to_bin((uint8_t)out_time->year);
        century          = bcd_to_bin(century);
    }

    /* Преобразуем 12-часовой формат в 24-часовой, если бит 1 регистра B == 0 */
    if ((reg_b & 0x02u) == 0u && (out_time->hour & 0x80u) != 0u) {
        out_time->hour = (uint8_t)(((out_time->hour & 0x7Fu) + 12u) % 24u);
    }

    if (century >= 19u && century <= 21u) {
        out_time->year = (uint16_t)(century * 100u + out_time->year);
    } else {
        out_time->year = (uint16_t)(2000u + out_time->year);
    }
}

void rtc_init(void)
{
    rtc_time_t now;
    rtc_read(&now);
    klog("[RTC] CMOS Time: %02u.%02u.%04u %02u:%02u:%02u UTC\n",
         now.day, now.month, now.year,
         now.hour, now.minute, now.second);
}

void rtc_format_time(const rtc_time_t *t, char *buf, size_t size)
{
    if (t == NULL || buf == NULL || size == 0u) {
        return;
    }
    ksnprintf(buf, size, "%02u:%02u:%02u", t->hour, t->minute, t->second);
}

void rtc_format_date(const rtc_time_t *t, char *buf, size_t size)
{
    if (t == NULL || buf == NULL || size == 0u) {
        return;
    }
    ksnprintf(buf, size, "%02u.%02u.%04u", t->day, t->month, t->year);
}
