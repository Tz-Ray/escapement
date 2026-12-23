#include "clock.h"

#include "virt.h"

#define COMPARE (VIRT_CLINT + 0x4000)
#define TIME (VIRT_CLINT + 0xbff8)

#if __riscv_xlen == 64

uint64_t clock_read(void)
{
    return *(volatile uint64_t *)TIME;
}

static void compare(uint64_t when)
{
    *(volatile uint64_t *)COMPARE = when;
}

#else

uint64_t clock_read(void)
{
    volatile uint32_t *half = (volatile uint32_t *)TIME;
    uint32_t low, high;
    do {
        high = half[1];
        low = half[0];
    } while (half[1] != high); /* the low half has overflowed in between */
    return (uint64_t)high << 32 | low;
}

static void compare(uint64_t when)
{
    volatile uint32_t *half = (volatile uint32_t *)COMPARE;
    half[0] = UINT32_MAX; /* so that no mixture of old and new is earlier than both */
    half[1] = (uint32_t)(when >> 32);
    half[0] = (uint32_t)when;
}

#endif

void clock_alarm(uint64_t when)
{
    static uint64_t set; /* 0: not yet */
    if (when != set)
        compare(when);
    set = when;
}
