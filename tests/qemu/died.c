/* A task that faults while it holds a lock is started again, cleanly, and the next owner of the lock is told.
 *
 * Output:
 *   ok   the next owner is told that the last one died
 *   ok   and only once
 *   ok   the task was started again with clean memory
 *   ok   after two more faults it stays down
 *   ok   unless someone starts it
 */

#include "test.h"

enum { SUPERVISOR, HEIR, CLUMSY };
enum { STATE };
enum { FAULT, READY, DONE };

struct shared {
    volatile uint32_t starts, last_restarts, clean, died, repaired;
};
ESC_SHARED(shared, 64, struct shared);

ESC_MEMORY(supervisor, 2048, struct {});
ESC_MEMORY(heir, 1024, struct {});
ESC_MEMORY(clumsy, 1024, struct { volatile uint32_t mark; });

static void run_clumsy(uint32_t restarts)
{
    shared.data.starts++;
    shared.data.last_restarts = restarts;
    shared.data.clean += clumsy.data.mark == 0;
    clumsy.data.mark = 0xffffffff;
    sys_lock(STATE, ESC_FOREVER);
    sys_give(READY); /* now the heir waits for the lock */
    *(volatile uint32_t *)4 = 0;
}

static void run_heir(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        sys_take(READY, ESC_FOREVER);
        shared.data.died += sys_lock(STATE, ESC_FOREVER) == ESC_OWNER_DIED;
        sys_unlock(STATE);
        shared.data.repaired += sys_lock(STATE, ESC_FOREVER) == ESC_OK;
        sys_unlock(STATE);
        sys_give(DONE);
    }
}

static bool fault_and_repair(void)
{
    return sys_take(FAULT, 10000) == ESC_OK && sys_take(DONE, 10000) == ESC_OK;
}

static void run_supervisor(uint32_t restarts)
{
    (void)restarts;
    struct sys_fault fault;
    bool good = fault_and_repair();
    expect(good && shared.data.died == 1, "the next owner is told that the last one died");
    expect(shared.data.repaired == 1, "and only once");
    good = fault_and_repair();
    expect(good && shared.data.starts == 2 && shared.data.last_restarts == 1 && shared.data.clean == 2, "the task was started again with clean memory");
    good = fault_and_repair();
    good &= sys_take(FAULT, 10000) == ESC_TIMEOUT && shared.data.starts == 3 && sys_stop(CLUMSY) == ESC_INVALID;
    good &= sys_last_fault(CLUMSY, &fault) == ESC_OK && fault.faults == 3 && fault.cause == 7 && fault.address == 4;
    expect(good, "after two more faults it stays down");
    good = sys_start(CLUMSY, 1) == ESC_OK && fault_and_repair() && fault_and_repair() && fault_and_repair();
    good &= sys_take(FAULT, 10000) == ESC_TIMEOUT && shared.data.died == 6 && shared.data.last_restarts == 2;
    expect(good && shared.data.clean == 6, "unless someone starts it");
    finish(0);
}

#define TASK(function, name, urgency)                                                                               \
    .entry = function, .memory = ESC_REGION(name), .stack = sizeof name.stack, .shared = ESC_REGION(shared),        \
    .locks = ESC_BIT(STATE), .semaphores = ESC_BIT(FAULT) | ESC_BIT(READY) | ESC_BIT(DONE), .priority = urgency

const struct esc_config esc_config = {
    .task = {
        [SUPERVISOR] = {TASK(run_supervisor, supervisor, 10), .device = FINISHER, .manages = UINT32_MAX},
        [HEIR] = {TASK(run_heir, heir, 5)},
        [CLUMSY] = {TASK(run_clumsy, clumsy, 1), .notify = ESC_BIT(FAULT), .restarts = 2},
    },
    .semaphore = {[FAULT] = {.limit = 1}, [READY] = {.limit = 1}, [DONE] = {.limit = 1}},
};
