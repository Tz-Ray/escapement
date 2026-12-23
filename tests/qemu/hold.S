/* Fill the registers from area->before, let some time pass, and put them into area->after.
 *
 *   void hold_a(struct area *area, uintptr_t n)    waits in a loop, n times
 *   void hold_b(struct area *area, uintptr_t n)    the same, but needs other registers for itself
 *   void hold_c(struct area *area, uintptr_t n)    sleeps for n ticks
 */

#include "../../user/calls.h"

#if __riscv_xlen == 64
#define STORE sd
#define LOAD ld
#define WORD 8
#else
#define STORE sw
#define LOAD lw
#define WORD 4
#endif

    /* All registers but these four. x0 is never among them. */
    .macro all_but a, b, c, d, op, first
    .irp n, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    .if \n != \a && \n != \b && \n != \c && \n != \d
    \op x\n, (\first + \n) * WORD(x\a)
    .endif
    .endr
    .endm

    /* Those that belong to the caller: ra, gp, tp, s0 to s11 */
    .macro callers op
    .irp n, 1, 3, 4, 8, 9, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27
    \op x\n, (\n - 1) * WORD(sp)
    .endr
    .endm

    .macro begin name, area
    .globl \name
\name:
    addi sp, sp, -32 * WORD
    callers STORE
    STORE sp, 64 * WORD(a0)
    mv x\area, a0
    .endm

    .macro end area
    LOAD sp, 64 * WORD(x\area)
    callers LOAD
    addi sp, sp, 32 * WORD
    ret
    .endm

    .text

    begin hold_a, 6
    mv x5, a1
    all_but 6, 5, 0, 0, LOAD, 0
1:  addi x5, x5, -1
    bnez x5, 1b
    all_but 6, 5, 0, 0, STORE, 32
    end 6

    begin hold_b, 15
    mv x9, a1
    all_but 15, 9, 0, 0, LOAD, 0
1:  addi x9, x9, -1
    bnez x9, 1b
    all_but 15, 9, 0, 0, STORE, 32
    end 15

    begin hold_c, 18
    mv a0, a1
    li a7, ESC_CALL_SLEEP
    all_but 18, 10, 11, 17, LOAD, 0
    ecall
    all_but 18, 10, 11, 17, STORE, 32
    end 18
