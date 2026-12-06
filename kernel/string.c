/*
 * HorizonOS v1.0 "Aurora"
 * kernel/string.c — Реализация самописной стандартной библиотеки ядра
 *
 * См. include/string.h для описания каждой функции.
 * Все функции — чистый C без libc, без обращений к железу,
 * без глобального состояния (кроме strtok, см. ниже).
 * Компилируется с -ffreestanding -fno-builtin -Wall -Wextra -Werror.
 */

#include <stdarg.h>
#include "string.h"
#include "types.h"

/* ================================================================== */
/* Работа с памятью                                                    */
/* ================================================================== */

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;

    /* Быстрый путь: обе области выровнены по 4 байта и n >= 4. */
    if ((((uintptr_t)d | (uintptr_t)s) & 3u) == 0 && n >= 4) {
        uint32_t *dw = (uint32_t *)d;
        const uint32_t *sw = (const uint32_t *)s;
        size_t words = n / 4;
        size_t i;

        for (i = 0; i < words; i++) {
            dw[i] = sw[i];
        }
        d += words * 4;
        s += words * 4;
        n -= words * 4;
    }

    while (n > 0) {
        *d++ = *s++;
        n--;
    }
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    size_t i;

    if (d == s || n == 0) {
        return dst;
    }

    if (d < s) {
        for (i = 0; i < n; i++) {
            d[i] = s[i];
        }
    } else {
        for (i = n; i > 0; i--) {
            d[i - 1] = s[i - 1];
        }
    }
    return dst;
}

void *memset(void *dst, int value, size_t n)
{
    uint8_t *d = (uint8_t *)dst;
    uint8_t v = (uint8_t)value;
    size_t i;

    if ((((uintptr_t)d) & 3u) == 0 && n >= 4) {
        uint32_t word = ((uint32_t)v) | ((uint32_t)v << 8) |
                        ((uint32_t)v << 16) | ((uint32_t)v << 24);
        uint32_t *dw = (uint32_t *)d;
        size_t words = n / 4;

        for (i = 0; i < words; i++) {
            dw[i] = word;
        }
        d += words * 4;
        n -= words * 4;
    }

    while (n > 0) {
        *d++ = v;
        n--;
    }
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    size_t i;

    for (i = 0; i < n; i++) {
        if (pa[i] != pb[i]) {
            return (int)pa[i] - (int)pb[i];
        }
    }
    return 0;
}

void *memchr(const void *s, int value, size_t n)
{
    const uint8_t *p = (const uint8_t *)s;
    uint8_t v = (uint8_t)value;
    size_t i;

    for (i = 0; i < n; i++) {
        if (p[i] == v) {
            return (void *)(p + i);
        }
    }
    return NULL;
}

/* ================================================================== */
/* Работа со строками                                                  */
/* ================================================================== */

size_t strlen(const char *s)
{
    size_t len = 0;
    while (s[len] != '\0') {
        len++;
    }
    return len;
}

char *strcpy(char *dst, const char *src)
{
    char *d = dst;
    while ((*d++ = *src++) != '\0') {
        /* копирование в условии */
    }
    return dst;
}

char *strncpy(char *dst, const char *src, size_t n)
{
    size_t i = 0;

    while (i < n && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    while (i < n) {
        dst[i] = '\0';
        i++;
    }
    return dst;
}

char *strcat(char *dst, const char *src)
{
    char *d = dst;
    while (*d != '\0') {
        d++;
    }
    while ((*d++ = *src++) != '\0') {
        /* копирование в условии */
    }
    return dst;
}

char *strncat(char *dst, const char *src, size_t n)
{
    char *d = dst;
    size_t i = 0;

    while (*d != '\0') {
        d++;
    }
    while (i < n && src[i] != '\0') {
        *d++ = src[i++];
    }
    *d = '\0';
    return dst;
}

size_t strlcat(char *dst, const char *src, size_t size)
{
    size_t dlen = strlen(dst);
    size_t slen = strlen(src);
    size_t i = 0;

    if (dlen >= size) {
        return size + slen;
    }
    while (src[i] != '\0' && (dlen + i + 1u) < size) {
        dst[dlen + i] = src[i];
        i++;
    }
    dst[dlen + i] = '\0';
    return dlen + slen;
}

int strcmp(const char *a, const char *b)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;

    while (*pa != '\0' && *pa == *pb) {
        pa++;
        pb++;
    }
    return (int)*pa - (int)*pb;
}

int strncmp(const char *a, const char *b, size_t n)
{
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    size_t i;

    for (i = 0; i < n; i++) {
        if (pa[i] != pb[i] || pa[i] == '\0') {
            return (int)pa[i] - (int)pb[i];
        }
    }
    return 0;
}

char *strchr(const char *s, int c)
{
    char ch = (char)c;
    while (*s != '\0') {
        if (*s == ch) {
            return (char *)s;
        }
        s++;
    }
    if (ch == '\0') {
        return (char *)s;
    }
    return NULL;
}

char *strrchr(const char *s, int c)
{
    char ch = (char)c;
    const char *last = NULL;

    while (*s != '\0') {
        if (*s == ch) {
            last = s;
        }
        s++;
    }
    if (ch == '\0') {
        return (char *)s;
    }
    return (char *)last;
}

char *strstr(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);
    size_t i;

    if (nlen == 0) {
        return (char *)haystack;
    }

    while (*haystack != '\0') {
        for (i = 0; i < nlen; i++) {
            if (haystack[i] != needle[i]) {
                break;
            }
        }
        if (i == nlen) {
            return (char *)haystack;
        }
        haystack++;
    }
    return NULL;
}

char *strtok(char *str, const char *delim)
{
    static char *strtok_state = NULL;
    char *start;
    char *p;

    if (str != NULL) {
        strtok_state = str;
    }
    if (strtok_state == NULL) {
        return NULL;
    }

    p = strtok_state;

    while (*p != '\0' && strchr(delim, *p) != NULL) {
        p++;
    }
    if (*p == '\0') {
        strtok_state = NULL;
        return NULL;
    }

    start = p;

    while (*p != '\0' && strchr(delim, *p) == NULL) {
        p++;
    }

    if (*p != '\0') {
        *p = '\0';
        strtok_state = p + 1;
    } else {
        strtok_state = NULL;
    }

    return start;
}

/* ================================================================== */
/* Преобразования чисел <-> строки                                     */
/* ================================================================== */

unsigned long strtoul(const char *s, char **endptr, int base)
{
    unsigned long value = 0;
    int negative = 0;
    int any_digits = 0;
    const char *p = s;

    while (*p == ' ' || *p == '\t' || *p == '\n' ||
           *p == '\r' || *p == '\f' || *p == '\v') {
        p++;
    }

    if (*p == '-' || *p == '+') {
        negative = (*p == '-');
        p++;
    }

    if (base == 0) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            base = 16;
            p += 2;
        } else if (p[0] == '0') {
            base = 8;
        } else {
            base = 10;
        }
    } else if (base == 16) {
        if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
            p += 2;
        }
    }

    if (base < 2 || base > 36) {
        if (endptr != NULL) {
            *endptr = (char *)s;
        }
        return 0;
    }

    while (*p != '\0') {
        unsigned int digit;
        if (*p >= '0' && *p <= '9') {
            digit = (unsigned int)(*p - '0');
        } else if (*p >= 'a' && *p <= 'z') {
            digit = (unsigned int)(*p - 'a') + 10u;
        } else if (*p >= 'A' && *p <= 'Z') {
            digit = (unsigned int)(*p - 'A') + 10u;
        } else {
            break;
        }
        if (digit >= (unsigned int)base) {
            break;
        }
        if (value > (0xFFFFFFFFUL - digit) / (unsigned long)base) {
            value = 0xFFFFFFFFUL;
        } else {
            value = value * (unsigned long)base + digit;
        }
        any_digits = 1;
        p++;
    }

    if (!any_digits) {
        if (endptr != NULL) {
            *endptr = (char *)s;
        }
        return 0;
    }

    if (endptr != NULL) {
        *endptr = (char *)p;
    }

    if (negative) {
        value = (unsigned long)(-(long)value);
    }
    return value;
}

int atoi(const char *s)
{
    return (int)strtoul(s, NULL, 10);
}

long atol(const char *s)
{
    return (long)strtoul(s, NULL, 10);
}

char *itoa_base(unsigned int value, char *buf, int base)
{
    char tmp[34];
    int len = 0;
    int i;

    if (base < 2 || base > 36) {
        buf[0] = '\0';
        return buf;
    }

    if (value == 0) {
        buf[0] = '0';
        buf[1] = '\0';
        return buf;
    }

    while (value > 0) {
        unsigned int digit = value % (unsigned int)base;
        tmp[len++] = hex_digit(digit);
        value /= (unsigned int)base;
    }

    for (i = 0; i < len; i++) {
        buf[i] = tmp[len - 1 - i];
    }
    buf[len] = '\0';
    return buf;
}

char *utoa(unsigned int value, char *buf)
{
    return itoa_base(value, buf, 10);
}

char *itoa(int value, char *buf)
{
    if (value < 0) {
        unsigned int mag = (unsigned int)(-(value + 1)) + 1u;
        buf[0] = '-';
        itoa_base(mag, buf + 1, 10);
        return buf;
    }
    return itoa_base((unsigned int)value, buf, 10);
}

/* ================================================================== */
/* Проверка и преобразование символов                                  */
/* ================================================================== */

int isdigit(int c)  { return (c >= '0' && c <= '9'); }
int isalpha(int c)  { return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')); }
int isalnum(int c)  { return (isalpha(c) || isdigit(c)); }
int isspace(int c)  { return (c == ' ' || c == '\t' || c == '\n' ||
                              c == '\r' || c == '\f' || c == '\v'); }
int isupper(int c)  { return (c >= 'A' && c <= 'Z'); }
int islower(int c)  { return (c >= 'a' && c <= 'z'); }

int toupper(int c)
{
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 'A';
    }
    return c;
}

int tolower(int c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A' + 'a';
    }
    return c;
}

/* ================================================================== */
/* Утилиты                                                             */
/* ================================================================== */

char hex_digit(unsigned int v)
{
    if (v < 10u) {
        return (char)('0' + v);
    }
    if (v < 16u) {
        return (char)('a' + (v - 10u));
    }
    return '?';
}

void bin_to_hex(uint32_t value, char *buf)
{
    int i;
    for (i = 0; i < 8; i++) {
        unsigned int nibble = (value >> (28 - i * 4)) & 0xFu;
        buf[i] = hex_digit(nibble);
    }
    buf[8] = '\0';
}

/* ================================================================== */
/* kvsnprintf / ksnprintf / ksprintf — мини-printf                     */
/* ================================================================== */

static size_t ksnprintf_putc(char *buf, size_t size, size_t pos, char c)
{
    if (size > 0 && pos < size - 1) {
        buf[pos] = c;
    }
    return pos + 1;
}

static size_t ksnprintf_puts_padded(char *buf, size_t size, size_t pos,
                                    const char *s, int width,
                                    int left_align, char pad_char)
{
    int len = (int)strlen(s);
    int pad = (width > len) ? (width - len) : 0;
    int i;

    if (!left_align) {
        for (i = 0; i < pad; i++) {
            pos = ksnprintf_putc(buf, size, pos, pad_char);
        }
    }
    while (*s != '\0') {
        pos = ksnprintf_putc(buf, size, pos, *s);
        s++;
    }
    if (left_align) {
        for (i = 0; i < pad; i++) {
            pos = ksnprintf_putc(buf, size, pos, ' ');
        }
    }
    return pos;
}

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    size_t pos = 0;
    const char *p = fmt;

    while (*p != '\0') {
        int left_align = 0;
        int zero_pad = 0;
        int width = 0;
        char pad_char = ' ';

        if (*p != '%') {
            pos = ksnprintf_putc(buf, size, pos, *p);
            p++;
            continue;
        }

        p++;
        if (*p == '\0') {
            pos = ksnprintf_putc(buf, size, pos, '%');
            break;
        }

        /* Разбор флагов '-' и '0'. */
        while (*p == '-' || *p == '0') {
            if (*p == '-') {
                left_align = 1;
            } else if (*p == '0') {
                zero_pad = 1;
            }
            p++;
        }
        if (zero_pad && !left_align) {
            pad_char = '0';
        }

        /* Разбор минимальной ширины поля. */
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            p++;
        }

        /* Пропуск модификатора длины 'l' (на 32-битном x86 int == long). */
        if (*p == 'l') {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        switch (*p) {
            case '%':
                pos = ksnprintf_putc(buf, size, pos, '%');
                break;

            case 'c': {
                int c = va_arg(ap, int);
                char ch[2];
                ch[0] = (char)c;
                ch[1] = '\0';
                pos = ksnprintf_puts_padded(buf, size, pos, ch,
                                            width, left_align, ' ');
                break;
            }

            case 's': {
                const char *s = va_arg(ap, const char *);
                if (s == NULL) {
                    s = "(null)";
                }
                pos = ksnprintf_puts_padded(buf, size, pos, s,
                                            width, left_align, ' ');
                break;
            }

            case 'd':
            case 'i': {
                int v = va_arg(ap, int);
                char tmp[16];
                if (v < 0 && pad_char == '0' && !left_align && width > 1) {
                    /* Для отрицательных чисел с %05d знак '-' идёт до нулей. */
                    unsigned int mag = (unsigned int)(-(v + 1)) + 1u;
                    pos = ksnprintf_putc(buf, size, pos, '-');
                    utoa(mag, tmp);
                    pos = ksnprintf_puts_padded(buf, size, pos, tmp,
                                                width - 1, 0, '0');
                } else {
                    itoa(v, tmp);
                    pos = ksnprintf_puts_padded(buf, size, pos, tmp,
                                                width, left_align, pad_char);
                }
                break;
            }

            case 'u': {
                unsigned int v = va_arg(ap, unsigned int);
                char tmp[16];
                utoa(v, tmp);
                pos = ksnprintf_puts_padded(buf, size, pos, tmp,
                                            width, left_align, pad_char);
                break;
            }

            case 'x': {
                unsigned int v = va_arg(ap, unsigned int);
                char tmp[16];
                itoa_base(v, tmp, 16);
                pos = ksnprintf_puts_padded(buf, size, pos, tmp,
                                            width, left_align, pad_char);
                break;
            }

            case 'X': {
                unsigned int v = va_arg(ap, unsigned int);
                char tmp[16];
                char *q;
                itoa_base(v, tmp, 16);
                for (q = tmp; *q != '\0'; q++) {
                    if (*q >= 'a' && *q <= 'f') {
                        *q = (char)(*q - 'a' + 'A');
                    }
                }
                pos = ksnprintf_puts_padded(buf, size, pos, tmp,
                                            width, left_align, pad_char);
                break;
            }

            case 'p': {
                void *ptr = va_arg(ap, void *);
                char tmp[16];
                tmp[0] = '0';
                tmp[1] = 'x';
                bin_to_hex((uint32_t)(uintptr_t)ptr, tmp + 2);
                pos = ksnprintf_puts_padded(buf, size, pos, tmp,
                                            width, left_align, ' ');
                break;
            }

            default:
                pos = ksnprintf_putc(buf, size, pos, '%');
                pos = ksnprintf_putc(buf, size, pos, *p);
                break;
        }
        p++;
    }

    if (size > 0) {
        size_t term = (pos < size - 1) ? pos : (size - 1);
        buf[term] = '\0';
    }

    return (int)pos;
}

int ksnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = kvsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return ret;
}

int ksprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int ret;

    va_start(ap, fmt);
    ret = kvsnprintf(buf, UINT32_MAX, fmt, ap);
    va_end(ap);
    return ret;
}

int strncasecmp(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0u; i < n; i++) {
        int ca = tolower((unsigned char)a[i]);
        int cb = tolower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
        if (ca == 0) return 0;
    }
    return 0;
}

char *strcasestr(const char *haystack, const char *needle)
{
    size_t nlen;
    if (haystack == NULL || needle == NULL) return NULL;
    nlen = strlen(needle);
    if (nlen == 0u) return (char *)(uintptr_t)haystack;
    while (*haystack != '\0') {
        if (strncasecmp(haystack, needle, nlen) == 0) {
            return (char *)(uintptr_t)haystack;
        }
        haystack++;
    }
    return NULL;
}

char *strtrim(char *s)
{
    char *end;
    if (s == NULL) return NULL;
    while (*s != '\0' && isspace((unsigned char)*s)) s++;
    if (*s == '\0') return s;
    end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) {
        *end-- = '\0';
    }
    return s;
}
