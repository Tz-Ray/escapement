/* The interrupts through which the script's events from outside arrive. Tasks and the kernel's side both cause them. */
#ifndef INTERRUPT_H
#define INTERRUPT_H

#include "../../port/riscv/virt.h"
#include "script.h"

#define SOFTWARE ((volatile uint32_t *)VIRT_CLINT)
#define COMPARE ((volatile uint32_t *)(VIRT_CLINT + 0x4000))

static inline void interrupt_for(uint32_t kind)
{
    if (kind == TICK)
        COMPARE[0] = COMPARE[1] = 0; /* long ago */
    else
        SOFTWARE[0] = 1;
}

static inline void no_interrupt(void)
{
    COMPARE[0] = COMPARE[1] = UINT32_MAX;
    SOFTWARE[0] = 0;
}

#endif
