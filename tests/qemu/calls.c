/* System calls do what they say, and refuse numbers, arguments and rights that are not there.
 *
 * Output:
 *   ok   calls that do not exist
 *   ok   locks, semaphores and queues that do not exist
 *   ok   tasks and priorities that do not exist
 *   ok   a guest without rights is refused everything
 *   ok   a message of 32 bits gets through, to one who waits and from one who waits
 *   ok   whoever has the right gets it all: locks, a semaphore at its limit, a deadlock
 *   ok   a task is started with a fresh stack, stopped, and started again
 *   ok   the clock goes on
 */

#include "test.h"

enum { TESTER, GUEST, HELPER, UNUSED = 5 };
enum { FIRST, SECOND };          /* locks */
enum { COUNTER, GO };            /* semaphores */
enum { MAIL, HAND_TO_HAND };     /* queues, the second of length 0 */

struct shared {
    volatile uint32_t refused, runs, clean, seen;
};
ESC_SHARED(shared, 64, struct shared);

ESC_MEMORY(tester, 2048, struct {});
ESC_MEMORY(guest, 1024, struct {});
ESC_MEMORY(helper, 1024, struct { volatile uint32_t used; });

static const uint32_t nonsense[] = {16, 31, 32, 33, 254, 255, 256, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff};
#define EACH_NONSENSE(i) for (uint32_t i = 0; i < sizeof nonsense / sizeof nonsense[0]; i++)

static bool no_such_call(void)
{
    static const uintptr_t number[] = {17, 18, 255, 256, 0x7fffffff, (uintptr_t)-1, (uintptr_t)1 << (__riscv_xlen - 1)};
    bool good = true;
    for (uint32_t i = 0; i < sizeof number / sizeof number[0]; i++)
        good &= sys_call(number[i], 0, 0, 0).result == ESC_INVALID;
    return good;
}

static bool no_such_object(void)
{
    uint32_t message = 7;
    bool good = true;
    EACH_NONSENSE(i) {
        uint32_t n = nonsense[i];
        good &= sys_lock(n, ESC_NOW) == ESC_INVALID && sys_unlock(n) == ESC_INVALID;
        good &= sys_take(n, ESC_NOW) == ESC_INVALID && sys_give(n) == ESC_INVALID;
        good &= sys_send(n, 1, ESC_NOW) == ESC_INVALID && sys_receive(n, &message, ESC_NOW) == ESC_INVALID;
        good &= sys_enable_interrupt(n) == ESC_INVALID;
    }
    return good && message == 7;
}

static bool no_such_task(void)
{
    struct sys_fault fault;
    bool good = sys_start(UNUSED, 1) == ESC_INVALID && sys_stop(UNUSED) == ESC_INVALID && sys_start(TESTER, 1) == ESC_INVALID;
    EACH_NONSENSE(i) {
        uint32_t n = nonsense[i];
        good &= sys_start(n, 1) == ESC_INVALID && sys_stop(n) == ESC_INVALID && sys_set_priority(n, 1) == ESC_INVALID;
        good &= sys_last_fault(n, &fault) == ESC_INVALID;
        if (n > 31)
            good &= sys_start(HELPER, n) == ESC_INVALID && sys_set_priority(TESTER, n) == ESC_INVALID;
    }
    return good && sys_sleep_until(UINT64_MAX) == ESC_INVALID && sys_sleep_until(sys_clock() + UINT32_MAX) == ESC_INVALID;
}

/* Has no rights at all, but asks for things that exist. */
static void run_guest(uint32_t restarts)
{
    (void)restarts;
    uint32_t message, no = 0;
    struct sys_fault fault;
    no += sys_lock(FIRST, ESC_NOW) == ESC_INVALID;
    no += sys_unlock(FIRST) == ESC_INVALID;
    no += sys_take(COUNTER, ESC_NOW) == ESC_INVALID;
    no += sys_give(COUNTER) == ESC_INVALID;
    no += sys_send(MAIL, 1, ESC_NOW) == ESC_INVALID;
    no += sys_receive(MAIL, &message, ESC_NOW) == ESC_INVALID;
    no += sys_start(HELPER, 1) == ESC_INVALID;
    no += sys_stop(TESTER) == ESC_INVALID;
    no += sys_set_priority(GUEST, 31) == ESC_INVALID;
    no += sys_last_fault(GUEST, &fault) == ESC_INVALID;
    no += sys_enable_interrupt(VIRT_UART_SOURCE) == ESC_INVALID;
    shared.data.refused = no;
}

static void run_helper(uint32_t restarts)
{
    (void)restarts;
    shared.data.clean += helper.data.used == 0;
    helper.data.used = 1;
    shared.data.runs++;
    uint32_t message = 0;
    sys_lock(SECOND, ESC_FOREVER);
    sys_receive(MAIL, &message, ESC_FOREVER); /* it waits here */
    shared.data.seen = message;
    sys_send(HAND_TO_HAND, ~message, ESC_FOREVER); /* and here */
    sys_take(GO, ESC_FOREVER);
    shared.data.seen = (uint32_t)sys_lock(FIRST, ESC_FOREVER); /* and here, with SECOND in its hands */
    sys_unlock(FIRST);
    sys_unlock(SECOND);
}

static bool messages(void)
{
    uint32_t message = 0;
    bool good = sys_send(MAIL, 0xdeadbeef, ESC_NOW) == ESC_OK && shared.data.seen == 0xdeadbeef;
    good &= sys_receive(HAND_TO_HAND, &message, ESC_NOW) == ESC_OK && message == ~0xdeadbeef;
    good &= sys_receive(HAND_TO_HAND, &message, ESC_NOW) == ESC_TIMEOUT;
    for (uint32_t i = 0; i < 3; i++)
        good &= sys_send(MAIL, i, ESC_NOW) == (i < 2 ? ESC_OK : ESC_TIMEOUT);
    for (uint32_t i = 0; i < 2; i++)
        good &= sys_receive(MAIL, &message, ESC_NOW) == ESC_OK && message == i;
    return good;
}

static bool rights(void)
{
    bool good = sys_lock(FIRST, ESC_NOW) == ESC_OK && sys_lock(FIRST, ESC_FOREVER) == ESC_DEADLOCK;
    good &= sys_unlock(SECOND) == ESC_NOT_OWNER && sys_lock(SECOND, ESC_NOW) == ESC_TIMEOUT;
    good &= sys_give(COUNTER) == ESC_OK && sys_give(COUNTER) == ESC_OK && sys_give(COUNTER) == ESC_FULL;
    good &= sys_take(COUNTER, ESC_NOW) == ESC_OK && sys_take(COUNTER, ESC_NOW) == ESC_OK && sys_take(COUNTER, 5) == ESC_TIMEOUT;
    good &= sys_give(GO) == ESC_OK; /* now the helper waits for FIRST and has SECOND */
    good &= sys_lock(SECOND, ESC_FOREVER) == ESC_DEADLOCK;
    shared.data.seen = ESC_INVALID;
    good &= sys_unlock(FIRST) == ESC_OK && shared.data.seen == ESC_OK;
    return good && sys_lock(SECOND, ESC_NOW) == ESC_OK && sys_unlock(SECOND) == ESC_OK;
}

static bool starting(void)
{
    bool good = shared.data.runs == 1 && sys_stop(HELPER) == ESC_INVALID; /* it has ended by itself */
    good &= sys_start(HELPER, 20) == ESC_OK && shared.data.runs == 2;
    good &= sys_start(HELPER, 20) == ESC_INVALID && sys_stop(HELPER) == ESC_OK && sys_stop(HELPER) == ESC_INVALID;
    good &= sys_lock(SECOND, ESC_NOW) == ESC_OWNER_DIED && sys_unlock(SECOND) == ESC_OK;
    good &= sys_start(HELPER, 1) == ESC_OK && shared.data.runs == 2; /* less urgent than this task */
    good &= sys_set_priority(HELPER, 20) == ESC_OK && shared.data.runs == 3;
    return good && shared.data.clean == 3;
}

static void run_tester(uint32_t restarts)
{
    (void)restarts;
    uint64_t start = sys_clock();
    expect(no_such_call(), "calls that do not exist");
    expect(no_such_object(), "locks, semaphores and queues that do not exist");
    expect(no_such_task(), "tasks and priorities that do not exist");
    expect(sys_start(GUEST, 20) == ESC_OK && shared.data.refused == 11, "a guest without rights is refused everything");
    expect(sys_start(HELPER, 20) == ESC_OK && messages(), "a message of 32 bits gets through, to one who waits and from one who waits");
    expect(rights(), "whoever has the right gets it all: locks, a semaphore at its limit, a deadlock");
    expect(starting(), "a task is started with a fresh stack, stopped, and started again");
    work(5000);
    uint64_t end = sys_clock();
    expect(end >= start + 5 && end < start + 1000000, "the clock goes on");
    finish(0);
}

const struct esc_config esc_config = {
    .task = {
        [TESTER] = {
            .entry = run_tester, .memory = ESC_REGION(tester), .stack = sizeof tester.stack, .shared = ESC_REGION(shared),
            .device = FINISHER, .priority = 10, .manages = UINT32_MAX,
            .locks = UINT32_MAX, .semaphores = UINT32_MAX, .queues = UINT32_MAX,
        },
        [GUEST] = {
            .entry = run_guest, .memory = ESC_REGION(guest), .stack = sizeof guest.stack, .shared = ESC_REGION(shared),
            .dormant = true,
        },
        [HELPER] = {
            .entry = run_helper, .memory = ESC_REGION(helper), .stack = sizeof helper.stack, .shared = ESC_REGION(shared),
            .dormant = true,
            .locks = ESC_BIT(FIRST) | ESC_BIT(SECOND), .semaphores = ESC_BIT(GO), .queues = ESC_BIT(MAIL) | ESC_BIT(HAND_TO_HAND),
        },
    },
    .semaphore = {[COUNTER] = {.limit = 2}, [GO] = {.limit = 1}},
    .queue_length = {[MAIL] = 2},
};
