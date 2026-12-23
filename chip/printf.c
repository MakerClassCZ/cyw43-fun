// SPDX-License-Identifier: MIT
// A small printf into the ring that the host reads with cyw_print_log().
#include <stdarg.h>
#include "cyw_chip.h"

static int printed;

static void put(char c) {
    uint32_t in = CYW_LOG->in;
    CYW_LOG->text[in % CYW_LOG_BYTES] = c;
    __asm volatile("dmb");
    CYW_LOG->in = in + 1;
    printed++;
}

typedef struct {
    int width, precision;  // precision -1 = not given
    bool left, zero;
    char sign;  // '+' or ' ' in front of positive numbers, 0 = nothing
} style_t;

static void put_padded(const char *text, int len, char sign, const style_t *s) {
    int fill = s->width - len - (sign != 0);
    if (!s->left && !s->zero)
        while (fill-- > 0)
            put(' ');
    if (sign)
        put(sign);
    if (!s->left && s->zero)
        while (fill-- > 0)
            put('0');
    for (int i = 0; i < len; i++)
        put(text[i]);
    while (fill-- > 0)
        put(' ');
}

// Digits from the end of the buffer; returns where they start
static char *digits(char *end, uint64_t v, uint32_t base, bool upper, int at_least) {
    do {
        uint32_t d = v % base;
        *--end = d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10;
        v /= base;
        at_least--;
    } while (v || at_least > 0);
    return end;
}

static void put_float(double v, style_t *s) {
    char buffer[40], *end = buffer + sizeof buffer, *p = end;
    char sign = v < 0 ? '-' : s->sign;
    if (v < 0)
        v = -v;
    if (v != v || v > 1e18) {
        s->zero = false;
        put_padded(v != v ? "nan" : "big", 3, sign, s);
        return;
    }
    int precision = s->precision < 0 ? 6 : s->precision > 9 ? 9 : s->precision;
    uint32_t scale = 1;
    for (int i = 0; i < precision; i++)
        scale *= 10;
    uint64_t whole = v;
    uint32_t part = (v - whole) * scale + 0.5;
    if (part >= scale) {
        part -= scale;
        whole++;
    }
    if (precision) {
        p = digits(p, part, 10, false, precision);
        *--p = '.';
    }
    p = digits(p, whole, 10, false, 1);
    put_padded(p, end - p, sign, s);
}

int printf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    printed = 0;
    for (const char *f = format; *f; f++) {
        if (*f != '%') {
            put(*f);
            continue;
        }
        style_t s = {.precision = -1};
        for (f++;; f++) {
            if (*f == '-')
                s.left = true;
            else if (*f == '0')
                s.zero = true;
            else if (*f == '+' || *f == ' ')
                s.sign = *f;
            else if (*f != '#')
                break;
        }
        if (*f == '*') {
            s.width = va_arg(args, int);
            f++;
        }
        while (*f >= '0' && *f <= '9')
            s.width = s.width * 10 + *f++ - '0';
        if (*f == '.') {
            f++;
            s.precision = 0;
            if (*f == '*') {
                s.precision = va_arg(args, int);
                f++;
            }
            while (*f >= '0' && *f <= '9')
                s.precision = s.precision * 10 + *f++ - '0';
        }
        int longs = 0, at_least = s.precision > 64 ? 64 : s.precision;  // digits; buffer[] has 70
        for (; *f == 'l' || *f == 'h' || *f == 'z' || *f == 't' || *f == 'j'; f++)
            longs += *f == 'l' ? 1 : *f == 'j' ? 2 : 0;

        char buffer[70], *end = buffer + sizeof buffer, *p = end, sign = 0;
        switch (*f) {
        case 'c':
            buffer[0] = va_arg(args, int);
            put_padded(buffer, 1, 0, &s);
            break;
        case 's': {
            const char *text = va_arg(args, const char *);
            int len = 0;
            if (!text)
                text = "(null)";
            while (text[len] && (s.precision < 0 || len < s.precision))
                len++;
            put_padded(text, len, 0, &s);
            break;
        }
        case 'f':
        case 'g':
        case 'e':
            put_float(va_arg(args, double), &s);
            break;
        case 'd':
        case 'i': {
            int64_t v = longs > 1 ? va_arg(args, int64_t) : va_arg(args, int32_t);
            sign = v < 0 ? '-' : s.sign;
            p = digits(p, v < 0 ? -(uint64_t)v : (uint64_t)v, 10, false, at_least);
            put_padded(p, end - p, sign, &s);
            break;
        }
        case 'p':
            put('0');
            put('x');
            at_least = 8;
            // fall through
        case 'u':
        case 'x':
        case 'X': {
            uint64_t v = longs > 1 ? va_arg(args, uint64_t) : va_arg(args, uint32_t);
            p = digits(p, v, *f == 'u' ? 10 : 16, *f == 'X', at_least);
            put_padded(p, end - p, 0, &s);
            break;
        }
        case 0:
            f--;
            break;
        default:
            put(*f);
        }
    }
    va_end(args);
    return printed;
}
