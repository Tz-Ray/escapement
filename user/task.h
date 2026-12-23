/* What a task can ask the kernel for.
 *
 * sys_lock() is the system call that ends up in esc_lock() of kernel/escapement.h, and so on; the meaning of each is there.
 * A call for something the task's configuration does not allow returns ESC_INVALID.
 *
 * Time is in ticks of one microsecond. A timeout of n ticks lasts at least n microseconds; ESC_NOW and ESC_FOREVER work
 * everywhere a timeout is asked for.
 */
#ifndef ESC_TASK_H
#define ESC_TASK_H

#include "../kernel/escapement.h"
#include "calls.h"

struct sys_reply {
    uintptr_t result, message;
};

static inline struct sys_reply sys_call(uintptr_t number, uintptr_t a, uintptr_t b, uintptr_t c)
{
    register uintptr_t a0 __asm__("a0") = a;
    register uintptr_t a1 __asm__("a1") = b;
    register uintptr_t a2 __asm__("a2") = c;
    register uintptr_t a7 __asm__("a7") = number;
    __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a2), "r"(a7) : "memory"); /* others may run before it returns */
    return (struct sys_reply){a0, a1};
}

static inline enum esc_result sys_lock(uint32_t lock, uint32_t timeout)
{
    return (enum esc_result)sys_call(ESC_CALL_LOCK, lock, timeout, 0).result;
}

static inline enum esc_result sys_unlock(uint32_t lock)
{
    return (enum esc_result)sys_call(ESC_CALL_UNLOCK, lock, 0, 0).result;
}

static inline enum esc_result sys_take(uint32_t semaphore, uint32_t timeout)
{
    return (enum esc_result)sys_call(ESC_CALL_TAKE, semaphore, timeout, 0).result;
}

static inline enum esc_result sys_give(uint32_t semaphore)
{
    return (enum esc_result)sys_call(ESC_CALL_GIVE, semaphore, 0, 0).result;
}

static inline enum esc_result sys_send(uint32_t queue, uint32_t message, uint32_t timeout)
{
    return (enum esc_result)sys_call(ESC_CALL_SEND, queue, message, timeout).result;
}

/* Changes *message only if it returns ESC_OK. */
static inline enum esc_result sys_receive(uint32_t queue, uint32_t *message, uint32_t timeout)
{
    struct sys_reply reply = sys_call(ESC_CALL_RECEIVE, queue, timeout, 0);
    if (reply.result == ESC_OK)
        *message = (uint32_t)reply.message;
    return (enum esc_result)reply.result;
}

static inline enum esc_result sys_sleep(uint32_t ticks)
{
    return (enum esc_result)sys_call(ESC_CALL_SLEEP, ticks, 0, 0).result;
}

/* Ticks since the start of the machine. */
static inline uint64_t sys_clock(void)
{
    struct sys_reply reply = sys_call(ESC_CALL_CLOCK, 0, 0, 0);
    return (uint64_t)(uint32_t)reply.message << 32 | (uint32_t)reply.result;
}

/* For periodic work: add the period to the time and sleep until then, and no delay adds up. Returns ESC_TIMEOUT, at once, if
 * that time is over, which means that a deadline was missed; ESC_INVALID if it is more than 71 minutes away. */
static inline enum esc_result sys_sleep_until(uint64_t time)
{
    return (enum esc_result)sys_call(ESC_CALL_SLEEP_UNTIL, (uint32_t)time, (uint32_t)(time >> 32), 0).result;
}

static inline void sys_yield(void)
{
    sys_call(ESC_CALL_YIELD, 0, 0, 0);
}

/* The same as returning from the task's function. */
_Noreturn static inline void sys_exit(void)
{
    sys_call(ESC_CALL_EXIT, 0, 0, 0);
    __builtin_unreachable();
}

/* The next four are for tasks that may manage others. */

static inline enum esc_result sys_start(uint32_t task, uint32_t priority)
{
    return (enum esc_result)sys_call(ESC_CALL_START, task, priority, 0).result;
}

static inline enum esc_result sys_stop(uint32_t task)
{
    return (enum esc_result)sys_call(ESC_CALL_STOP, task, 0, 0).result;
}

static inline enum esc_result sys_set_priority(uint32_t task, uint32_t priority)
{
    return (enum esc_result)sys_call(ESC_CALL_SET_PRIORITY, task, priority, 0).result;
}

struct sys_fault {
    uintptr_t cause, address, pc; /* mcause, mtval and mepc of the latest */
    uint32_t faults;              /* since the start of the machine */
};

static inline enum esc_result sys_last_fault(uint32_t task, struct sys_fault *fault)
{
    register uintptr_t a0 __asm__("a0") = task;
    register uintptr_t a1 __asm__("a1");
    register uintptr_t a2 __asm__("a2");
    register uintptr_t a3 __asm__("a3");
    register uintptr_t a4 __asm__("a4");
    register uintptr_t a7 __asm__("a7") = ESC_CALL_LAST_FAULT;
    __asm__ volatile("ecall" : "+r"(a0), "=r"(a1), "=r"(a2), "=r"(a3), "=r"(a4) : "r"(a7) : "memory");
    if (a0 == ESC_OK)
        *fault = (struct sys_fault){a1, a2, a3, (uint32_t)a4};
    return (enum esc_result)a0;
}

/* Only for the task the source belongs to. The source is off at the start, and after each interrupt. */
static inline enum esc_result sys_enable_interrupt(uint32_t source)
{
    return (enum esc_result)sys_call(ESC_CALL_ENABLE_INTERRUPT, source, 0, 0).result;
}

/* For tests and debugging: the kernel waits for the UART with interrupts off. */
static inline void sys_print(char c)
{
    sys_call(ESC_CALL_PRINT, (unsigned char)c, 0, 0);
}

#endif
