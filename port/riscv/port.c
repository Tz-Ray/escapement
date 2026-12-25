/* Between the hardware and the kernel: what a trap means, when time passes, and what tasks are allowed to do.
 *
 * Every trap goes the same way: esc_trap() finds out what happened, tells the kernel, and resume() lets time pass and picks
 * the task to go on with. Interrupts are off from the trap until the task runs, also while the processor is idle.
 */

#include "port.h"

#include "../../user/calls.h"
#include "../../user/config.h"
#include "clock.h"
#include "csr.h"
#include "pmp.h"
#include "virt.h"

_Static_assert(ESC_TASKS <= 32 && ESC_LOCKS <= 32 && ESC_SEMAPHORES <= 32 && ESC_QUEUES <= 32, "rights are 32 bits");

struct esc_kernel esc_state;
static struct esc_kernel *const k = &esc_state;

struct esc_context esc_context[ESC_TASKS];
static struct esc_context *const context = esc_context;
enum { PC = 0, SP = 2, A0 = 10, A1, A2, A3, A4, A7 = 17 };

/* Its faults. */
static struct {
    uintptr_t cause, address, pc; /* of the latest */
    uint32_t faults;
    uint32_t restarts; /* since a manager or the start of the machine started it */
} record[ESC_TASKS];

/* The end ---------------------------------------------------------------------------------------------------------- */

static void put(const char *text)
{
    while (*text)
        virt_put(*text++);
}

static void put_hex(uintptr_t n)
{
    for (int shift = __riscv_xlen - 4; shift >= 0; shift -= 4)
        virt_put("0123456789abcdef"[n >> shift & 15]);
}

#define PANIC_STATUS 99

_Noreturn void esc_panic(const char *why)
{
    put("\npanic: ");
    put(why);
    put("\n");
    virt_exit(PANIC_STATUS);
}

_Noreturn void esc_kernel_fault(void);
void esc_kernel_fault(void)
{
    put("\ncause ");
    put_hex(csr_read(mcause));
    put(" address ");
    put_hex(csr_read(mtval));
    put(" pc ");
    put_hex(csr_read(mepc));
    esc_panic("fault in the kernel");
}

/* Time -------------------------------------------------------------------------------------------------------------- */

/* The kernel is told of whole ticks, at the end of each trap. */
static uint64_t told;  /* the clock at the end of the last tick the kernel knows of */
static uint64_t ticks; /* the same, in ticks */
static uint32_t since; /* counts from then until this trap */

/* An alarm at least this often, whatever tasks do, so that `since` does not overflow: every 400 seconds. */
#define LONGEST UINT64_C(4000000000)

static void read_clock(void)
{
    since = (uint32_t)(clock_read() - told);
}

static void pass_time(void)
{
    uint32_t passed = since / CLOCK_COUNTS_PER_TICK;
    if (passed == 0)
        return;
    told += passed * CLOCK_COUNTS_PER_TICK;
    ticks += passed;
    esc_advance(k, passed);
}

static void set_alarm(void)
{
    uint64_t until = (uint64_t)esc_until_timer(k) * CLOCK_COUNTS_PER_TICK;
    clock_alarm(told + (until < LONGEST ? until : LONGEST));
}

/* A caller counts from now, but the kernel from the last tick it knows of. The difference is rounded up, so that a timeout
 * may be a little too long but never too short. */
static uint32_t timeout(uint32_t n)
{
    if (n == ESC_NOW || n == ESC_FOREVER)
        return n;
    uint32_t late = (since + CLOCK_COUNTS_PER_TICK - 1) / CLOCK_COUNTS_PER_TICK;
    return n < ESC_FOREVER - 1 - late ? n + late : ESC_FOREVER - 1;
}

static enum esc_result sleep_until(uint64_t time)
{
    uint64_t now = ticks + since / CLOCK_COUNTS_PER_TICK;
    if (time <= now)
        return time < now ? ESC_TIMEOUT : ESC_OK;
    if (time - ticks >= ESC_FOREVER)
        return ESC_INVALID;
    return esc_sleep(k, (uint32_t)(time - ticks));
}

/* Tasks ------------------------------------------------------------------------------------------------------------- */

/* At its beginning; user/begin.S does the rest. */
static void prepare(uint32_t t)
{
    const struct esc_task_config *task = &esc_config.task[t];
    uintptr_t *x = context[t].x;
    for (int i = 0; i < 32; i++) /* word by word: interrupts are off, and memset() goes byte by byte */
        x[i] = 0;
    x[PC] = (uintptr_t)esc_task_begin;
    x[SP] = task->memory.base + task->stack;
    x[A0] = task->memory.base;
    x[A1] = task->memory.base + task->memory.size;
    x[A2] = (uintptr_t)task->entry;
    x[A3] = record[t].restarts;
}

enum esc_result esc_begin(uint32_t t, uint32_t priority)
{
    if (t >= ESC_TASKS || !esc_config.task[t].entry)
        return ESC_INVALID;
    enum esc_result result = esc_start(k, t, priority);
    if (result == ESC_OK) {
        record[t].restarts = 0;
        prepare(t);
    }
    return result;
}

/* A task did something it may not do. It loses its locks, and whoever gets them is told. */
static void fault(uint8_t t, uintptr_t cause)
{
    const struct esc_task_config *task = &esc_config.task[t];
    record[t].cause = cause;
    record[t].address = csr_read(mtval);
    record[t].pc = context[t].x[PC];
    record[t].faults++;
    esc_stop(k, t);
    if (record[t].restarts < task->restarts) {
        record[t].restarts++;
        esc_start(k, t, task->priority);
        prepare(t);
    }
    for (uint32_t s = 0; s < ESC_SEMAPHORES; s++)
        if (task->notify >> s & 1)
            esc_give(k, s);
}

/* System calls ------------------------------------------------------------------------------------------------------ */

static bool in(uint32_t rights, uint32_t n)
{
    return n < 32 && (rights >> n & 1);
}

static enum esc_result enable_interrupt(uint8_t me, uint32_t source)
{
    for (int i = 0; i < ESC_INTERRUPTS; i++) {
        const struct esc_interrupt_config *interrupt = &esc_config.interrupt[i];
        if (source != 0 && interrupt->source == source && interrupt->task == me) {
            virt_interrupt_enable(source);
            return ESC_OK;
        }
    }
    return ESC_INVALID;
}

/* The arguments can be anything. Each is checked against what the task may do, or by the kernel. */
static void system_call(uint8_t me)
{
    const struct esc_task_config *may = &esc_config.task[me];
    uintptr_t *x = context[me].x;
    uint32_t a = (uint32_t)x[A0], b = (uint32_t)x[A1], c = (uint32_t)x[A2];
    enum esc_result result = ESC_INVALID;
    uint32_t message = 0;

    x[PC] += 4; /* behind the ecall */
    switch (x[A7]) {
    case ESC_CALL_LOCK:
        if (in(may->locks, a))
            result = esc_lock(k, a, timeout(b));
        break;
    case ESC_CALL_UNLOCK:
        if (in(may->locks, a))
            result = esc_unlock(k, a);
        break;
    case ESC_CALL_TAKE:
        if (in(may->semaphores, a))
            result = esc_take(k, a, timeout(b));
        break;
    case ESC_CALL_GIVE:
        if (in(may->semaphores, a))
            result = esc_give(k, a);
        break;
    case ESC_CALL_SEND:
        if (in(may->queues, a))
            result = esc_send(k, a, b, timeout(c));
        break;
    case ESC_CALL_RECEIVE:
        if (in(may->queues, a))
            result = esc_receive(k, a, &message, timeout(b));
        break;
    case ESC_CALL_SLEEP: result = esc_sleep(k, timeout(a)); break;
    case ESC_CALL_SLEEP_UNTIL: result = sleep_until((uint64_t)b << 32 | a); break;
    case ESC_CALL_CLOCK: {
        uint64_t now = ticks + since / CLOCK_COUNTS_PER_TICK;
        x[A0] = (uint32_t)now;
        x[A1] = (uint32_t)(now >> 32);
        return;
    }
    case ESC_CALL_YIELD:
        esc_yield(k);
        result = ESC_OK;
        break;
    case ESC_CALL_EXIT: result = esc_stop(k, me); break;
    case ESC_CALL_START:
        if (in(may->manages, a))
            result = esc_begin(a, b);
        break;
    case ESC_CALL_STOP:
        if (in(may->manages, a))
            result = esc_stop(k, a);
        break;
    case ESC_CALL_SET_PRIORITY:
        if (in(may->manages, a))
            result = esc_set_priority(k, a, b);
        break;
    case ESC_CALL_LAST_FAULT:
        if (in(may->manages, a) && a < ESC_TASKS) {
            x[A0] = ESC_OK;
            x[A1] = record[a].cause;
            x[A2] = record[a].address;
            x[A3] = record[a].pc;
            x[A4] = record[a].faults;
            return;
        }
        break;
    case ESC_CALL_ENABLE_INTERRUPT: result = enable_interrupt(me, a); break;
    case ESC_CALL_PRINT:
        virt_put((char)a);
        result = ESC_OK;
        break;
    default: break;
    }
    /* If it waits now, resume() will write over this. */
    x[A0] = result;
    x[A1] = message;
}

/* Traps ------------------------------------------------------------------------------------------------------------- */

/* A timer interrupt needs nothing here: time passes in every trap. */
static void interrupts(void)
{
    uintptr_t waiting = csr_read(mip) & csr_read(mie);
    if (waiting & INTERRUPT_SOFTWARE)
        esc_config.software_interrupt();
    if (waiting & INTERRUPT_EXTERNAL) {
        for (uint32_t source; (source = virt_interrupt_claim()) != 0;)
            for (int i = 0; i < ESC_INTERRUPTS; i++)
                if (esc_config.interrupt[i].source == source)
                    esc_give(k, esc_config.interrupt[i].semaphore);
    }
}

static struct esc_context *resume(void)
{
    static const struct esc_task_config *loaded; /* whose rights user mode has */
    for (;;) {
        pass_time();
        uint8_t next = k->running;
        enum esc_result result;
        uint32_t message;
        if (esc_collect(k, &result, &message)) {
            context[next].x[A0] = result;
            context[next].x[A1] = message;
        }
        set_alarm();
        if (next != ESC_NONE) {
            if (loaded != &esc_config.task[next])
                pmp_load(loaded = &esc_config.task[next]);
            return &context[next];
        }
        /* This ends when an interrupt waits, although interrupts are off, so none can slip in before it. */
        __asm__ volatile("wfi");
        read_clock();
        interrupts();
    }
}

struct esc_context *esc_trap(void);
struct esc_context *esc_trap(void)
{
    uintptr_t cause = csr_read(mcause);
    uint8_t me = k->running;
    read_clock();
    /* First the call, then the time: when time passes, another task may become the running one. */
    if (cause == CAUSE_CALL)
        system_call(me);
    else if (cause & CAUSE_INTERRUPT)
        interrupts();
    else
        fault(me, cause);
    return resume();
}

/* The start --------------------------------------------------------------------------------------------------------- */

static void check_region(struct esc_region r)
{
    if (r.size == 0 && r.base == 0)
        return;
    if (r.size < 8 || (r.size & (r.size - 1)) || (r.base & (r.size - 1)))
        esc_panic("a region is not a power of two, or not aligned to it");
    if (r.base < (uintptr_t)esc_memory && r.base + (r.size - 1) >= VIRT_RAM)
        esc_panic("a region reaches into the kernel");
}

static bool overlap(struct esc_region a, struct esc_region b)
{
    return a.size && b.size && a.base <= b.base + (b.size - 1) && b.base <= a.base + (a.size - 1);
}

static void check_task(uint32_t t)
{
    const struct esc_task_config *task = &esc_config.task[t];
    check_region(task->memory);
    check_region(task->shared);
    check_region(task->device);
    if (task->memory.size < 256 || task->stack > task->memory.size || task->stack < 128 || task->stack % 16)
        esc_panic("a task has no proper memory or stack");
    for (uint32_t other = 0; other < ESC_TASKS; other++) {
        const struct esc_task_config *o = &esc_config.task[other];
        if (other != t &&
            (overlap(task->memory, o->memory) || overlap(task->memory, o->shared) || overlap(task->memory, o->device)))
            esc_panic("a task may use the memory of another");
    }
}

struct esc_context *esc_boot(void);
struct esc_context *esc_boot(void)
{
    /* Traps return to user mode; there, machine interrupts are on whatever mstatus says. Tasks may count instructions and
     * cycles, but have no floating point. */
    csr_clear(mstatus, MSTATUS_MPP | MSTATUS_UNITS);
    csr_write(mcounteren, COUNTERS);
    if (csr_read(misa) & MISA_S) {
        csr_write(scounteren, COUNTERS); /* asked as well if there is a supervisor mode */
        csr_write(medeleg, 0);
        csr_write(mideleg, 0);
        csr_write(satp, 0);
    }
    pmp_init();
    virt_interrupts_init();
    csr_write(mie, INTERRUPT_TIMER | INTERRUPT_EXTERNAL | (esc_config.software_interrupt ? INTERRUPT_SOFTWARE : 0));
    told = clock_read();

    esc_init(k);
    for (uint32_t s = 0; s < ESC_SEMAPHORES; s++)
        if (esc_semaphore_init(k, s, esc_config.semaphore[s].count, esc_config.semaphore[s].limit) != ESC_OK)
            esc_panic("a semaphore begins above its limit");
    for (uint32_t q = 0; q < ESC_QUEUES; q++)
        if (esc_queue_init(k, q, esc_config.queue_length[q]) != ESC_OK)
            esc_panic("a queue is too long");
    for (uint32_t t = 0; t < ESC_TASKS; t++) {
        if (!esc_config.task[t].entry)
            continue;
        check_task(t);
        if (!esc_config.task[t].dormant && esc_begin(t, esc_config.task[t].priority) != ESC_OK)
            esc_panic("a priority is too high");
    }
    return resume();
}
