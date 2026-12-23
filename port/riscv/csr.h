/* Control and status registers, by name. */
#ifndef CSR_H
#define CSR_H

#include <stdint.h>

#define csr_read(name)                                       \
    ({                                                       \
        uintptr_t value_;                                    \
        __asm__ volatile("csrr %0, " #name : "=r"(value_));  \
        value_;                                              \
    })
#define csr_write(name, value) __asm__ volatile("csrw " #name ", %0" : : "r"((uintptr_t)(value)))
#define csr_clear(name, bits) __asm__ volatile("csrc " #name ", %0" : : "r"((uintptr_t)(bits)))

/* mcause: the top bit is set for interrupts, and these are exceptions. */
#define CAUSE_INTERRUPT ((uintptr_t)1 << (__riscv_xlen - 1))
#define CAUSE_CALL 8

/* mip and mie */
#define INTERRUPT_SOFTWARE (1u << 3)
#define INTERRUPT_TIMER (1u << 7)
#define INTERRUPT_EXTERNAL (1u << 11)

/* misa: there is a supervisor mode */
#define MISA_S (1u << 18)

/* mstatus: the mode to return to (0 is user mode), and the use of floating point, vectors and custom extensions */
#define MSTATUS_MPP (3u << 11)
#define MSTATUS_UNITS (3u << 9 | 3u << 13 | 3u << 15)

/* mcounteren: cycles and instructions, but not the time */
#define COUNTERS (1u << 0 | 1u << 2)

#endif
