/*
 * HorizonOS v1.0 "Aurora"
 * include/string.h — Самописная стандартная библиотека ядра
 *
 * В freestanding-окружении libc нет, поэтому все строковые и
 * байтовые операции реализованы вручную в kernel/string.c:
 *   - работа с памятью: memcpy, memmove, memset, memcmp, memchr;
 *   - работа со строками: strlen, strcpy, strncpy, strcat, strncat,
 *     strcmp, strncmp, strchr, strrchr, strstr, strtok;
 *   - преобразования: atoi, atol, strtoul, itoa, utoa, itoa_base, hex-дамп;
 *   - проверка символов: isdigit, isalpha, isspace и т.д.;
 *   - форматированный вывод: kvsnprintf, ksnprintf, ksprintf.
 *
 * ВАЖНО: сигнатуры memcpy/memset/memcmp/strlen/strcpy/strcmp
 * обязаны ТОЧНО совпадать с встроенными версиями GCC, иначе
 * компилятор с -fno-builtin всё равно может подставить
 * свои вызовы и получить конфликт типов при -Werror.
 * Поэтому size_t берём из types.h (__SIZE_TYPE__).
 *
 * Все функции работают с C-строками (завершаются '\0').
 * Ни одна функция не обращается к железу — их можно вызывать в любом
 * контексте, включая обработчики прерываний (с оговоркой про
 * не-реентрантность strtok — см. комментарий ниже).
 */

#ifndef HORIZON_STRING_H
#define HORIZON_STRING_H

#include <stdarg.h>
#include "types.h"

/* ------------------------------------------------------------------ */
/* Работа с памятью (байтовые операции)                                */
/* ------------------------------------------------------------------ */

void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int value, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
void *memchr(const void *s, int value, size_t n);

/* ------------------------------------------------------------------ */
/* Работа со строками (C-строки, '\0'-терминированные)                 */
/* ------------------------------------------------------------------ */

size_t strlen(const char *s);
char  *strcpy(char *dst, const char *src);
char  *strncpy(char *dst, const char *src, size_t n);
char  *strcat(char *dst, const char *src);
char  *strncat(char *dst, const char *src, size_t n);
size_t strlcat(char *dst, const char *src, size_t size);
int    strcmp(const char *a, const char *b);
int    strncmp(const char *a, const char *b, size_t n);
char  *strchr(const char *s, int c);
char  *strrchr(const char *s, int c);
char  *strstr(const char *haystack, const char *needle);
int    strncasecmp(const char *a, const char *b, size_t n);
char  *strcasestr(const char *haystack, const char *needle);
char  *strtrim(char *s);

/* strtok — разбить строку на токены по разделителям delim.
 * ВНИМАНИЕ: использует статику — НЕ реентрантна, не вызывать
 * вложенно и из IRQ-обработчиков. */
char  *strtok(char *str, const char *delim);

/* ------------------------------------------------------------------ */
/* Преобразования чисел <-> строки                                     */
/* ------------------------------------------------------------------ */

int           atoi(const char *s);
long          atol(const char *s);
unsigned long strtoul(const char *s, char **endptr, int base);
char         *itoa(int value, char *buf);
char         *utoa(unsigned int value, char *buf);
char         *itoa_base(unsigned int value, char *buf, int base);

/* ------------------------------------------------------------------ */
/* Проверка и преобразование символов                                  */
/* ------------------------------------------------------------------ */

int isdigit(int c);
int isalpha(int c);
int isalnum(int c);
int isspace(int c);
int isupper(int c);
int islower(int c);
int toupper(int c);
int tolower(int c);

/* ------------------------------------------------------------------ */
/* Утилиты                                                             */
/* ------------------------------------------------------------------ */

char hex_digit(unsigned int v);
void bin_to_hex(uint32_t value, char *buf);

/* ------------------------------------------------------------------ */
/* Форматированный вывод в строку (мини-printf)                        */
/* ------------------------------------------------------------------ */
/* Поддерживаемые спецификаторы:
 *   %d / %i — знаковое десятичное (int)
 *   %u      — беззнаковое десятичное (unsigned int)
 *   %x / %X — hex строчными/заглавными (unsigned int)
 *   %c      — символ (int)
 *   %s      — строка (const char*), NULL выводится как "(null)"
 *   %p      — указатель как 0xXXXXXXXX (void*)
 *   %%      — буквальный '%'
 * Поддерживаемые флаги и ширина поля:
 *   '-'     — выравнивание по левому краю (иначе по правому)
 *   '0'     — дополнение нулями (например %08X, %02u, %04x)
 *   число   — минимальная ширина поля (например %8s, %-10s, %08x)
 *   модификатор 'l' (например %lu, %ld, %lx) — игнорируется, так как
 *             на 32-битном x86 sizeof(long) == sizeof(int) == 4 байта.
 *
 * Возвращают число символов, которые были бы записаны без '\0',
 * но никогда не пишут за пределы size (и всегда ставят '\0',
 * если size > 0).                                                    */

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int ksnprintf(char *buf, size_t size, const char *fmt, ...);
int ksprintf(char *buf, const char *fmt, ...);

#endif /* HORIZON_STRING_H */
