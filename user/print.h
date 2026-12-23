/* A very small printf: %s, %c, %d, %u, %x for 32 bits, and %p for an address or register. */
#ifndef ESC_PRINT_H
#define ESC_PRINT_H

__attribute__((format(printf, 1, 2))) void print(const char *format, ...);

#endif
