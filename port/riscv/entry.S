/* The first instruction after reset, and the way into the kernel and out again.
 *
 * mscratch points to the context of the running task while a task runs, and is 0 while the kernel runs. Interrupts stay off
 * in the kernel, so a trap that finds 0 there is a fault of the kernel itself.
 */

#if __riscv_xlen == 64
#define STORE sd
#define LOAD ld
#define WORD 8
#else
#define STORE sw
#define LOAD lw
#define WORD 4
#endif

    /* All registers but x0, which is always 0, and a0, which holds the address of the context. */
    .macro all_but_a0 op
    .irp n, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    \op x\n, \n * WORD(a0)
    .endr
    .endm

    .section .boot, "ax"
    .globl _start
_start:
    csrr t0, mhartid
    bnez t0, park
    csrw mscratch, zero
    la t0, trap
    csrw mtvec, t0
    la sp, stack_top
    la t0, esc_zero
    la t1, esc_zero_end
1:  STORE zero, 0(t0)
    addi t0, t0, WORD
    bltu t0, t1, 1b
    call esc_boot
    j resume
park:
    wfi
    j park

    .text
    .balign 4
trap:
    csrrw a0, mscratch, a0
    beqz a0, kernel_fault
    all_but_a0 STORE
    csrrw t0, mscratch, zero
    STORE t0, 10 * WORD(a0)
    csrr t0, mepc
    STORE t0, 0(a0)             /* in the place of x0 */
    la sp, stack_top
    call esc_trap

resume:                         /* a0: the context to go on with */
    LOAD t0, 0(a0)
    sc.w zero, t0, (a0)         /* ends a reservation the last task made with lr; if it stores, then what is there already */
    csrw mepc, t0
    csrw mscratch, a0
    all_but_a0 LOAD
    LOAD a0, 10 * WORD(a0)
    mret

kernel_fault:                   /* whatever the stack held does not matter any more */
    la sp, stack_top
    call esc_kernel_fault

    .bss
    .balign 16
    .skip ESC_KERNEL_STACK
stack_top:
