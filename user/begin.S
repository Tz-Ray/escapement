/* The first steps of a task. They run in user mode, so cleaning its memory takes the task's own time and not the kernel's.
 * a0, a1: its memory, from and to; a2: its function; a3: the argument for it. sp is set, but not used before the memory is
 * clean. */

#include "calls.h"

    .text
    .globl esc_task_begin
esc_task_begin:
    sw zero, 0(a0)
    addi a0, a0, 4
    bltu a0, a1, esc_task_begin
    mv a0, a3
    jalr a2
    li a7, ESC_CALL_EXIT
    ecall
