#include "print.h"

#include <stdarg.h>

#include "task.h"

static void number(uintptr_t n, uint32_t base)
{
    char digit[24];
    int length = 0;
    do {
        digit[length++] = "0123456789abcdef"[n % base];
        n /= base;
    } while (n);
    while (length)
        sys_print(digit[--length]);
}

void print(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    for (; *format; format++) {
        if (*format != '%') {
            sys_print(*format);
            continue;
        }
        switch (*++format) {
        case 's':
            for (const char *text = va_arg(arguments, const char *); *text; text++)
                sys_print(*text);
            break;
        case 'c': sys_print((char)va_arg(arguments, int)); break;
        case 'd': {
            int value = va_arg(arguments, int);
            if (value < 0)
                sys_print('-');
            number(value < 0 ? 0u - (unsigned)value : (unsigned)value, 10);
            break;
        }
        case 'u': number(va_arg(arguments, unsigned), 10); break;
        case 'x': number(va_arg(arguments, unsigned), 16); break;
        case 'p': number((uintptr_t)va_arg(arguments, void *), 16); break;
        default: sys_print(*format); break;
        }
    }
    va_end(arguments);
}
