/* For images that test themselves. The comment at the top of each says what it must print; run.py compares.
 * Seeds, input and an exit status other than 0 are given there too. */
#ifndef TEST_H
#define TEST_H

#include "../../port/riscv/virt.h"
#include "../../user/config.h"
#include "../../user/print.h"
#include "../../user/task.h"

/* For the task that ends the test. */
#define FINISHER {VIRT_FINISHER, 8}

_Noreturn static inline void finish(uint32_t status)
{
    *(volatile uint32_t *)VIRT_FINISHER = status ? status << 16 | 0x3333 : 0x5555;
    for (;;)
        ;
}

static inline void expect(bool holds, const char *what)
{
    print("%s %s\n", holds ? "ok  " : "FAIL", what);
    if (!holds)
        finish(1);
}

/* Here run.py puts the seed. The rest of the page is free for what the tasks of a test share. */
#define SEED_PAGE UINT32_C(0x87000000)
#define SEED (*(const uint32_t *)SEED_PAGE)

static inline uint32_t random_below(uint32_t *state, uint32_t limit)
{
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state % limit;
}

/* Instructions this processor has executed. Not counted while it is idle. */
static inline uint32_t instructions(void)
{
    uintptr_t n;
    __asm__ volatile("rdinstret %0" : "=r"(n));
    return (uint32_t)n;
}

/* With -icount shift=0 QEMU counts a nanosecond for each instruction, and those in which it is idle as well. */
static inline uint32_t nanoseconds(void)
{
    uintptr_t n;
    __asm__ volatile("rdcycle %0" : "=r"(n));
    return (uint32_t)n;
}

/* Keeps the processor busy for so many instructions of this task. */
static inline void work(uint32_t count)
{
    uintptr_t left = count / 2 + 1;
    __asm__ volatile("1: addi %0, %0, -1; bnez %0, 1b" : "+r"(left));
}

#endif
