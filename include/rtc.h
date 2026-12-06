/*
 * HorizonOS v1.0 "Aurora"
 * include/rtc.h — Real-Time Clock (CMOS RTC, порты 0x70/0x71)
 */

#ifndef HORIZON_RTC_H
#define HORIZON_RTC_H

#include "types.h"

typedef struct {
    uint8_t  second;
    uint8_t  minute;
    uint8_t  hour;
    uint8_t  day;
    uint8_t  month;
    uint16_t year;
    uint8_t  weekday;
} rtc_time_t;

/* Инициализация и первичное чтение часов реального времени CMOS. */
void rtc_init(void);

/* Безопасное чтение текущих даты и времени из CMOS RTC. */
void rtc_read(rtc_time_t *out_time);

/* Форматирование времени ("HH:MM:SS") и даты ("DD.MM.YYYY"). */
void rtc_format_time(const rtc_time_t *t, char *buf, size_t size);
void rtc_format_date(const rtc_time_t *t, char *buf, size_t size);

#endif /* HORIZON_RTC_H */
