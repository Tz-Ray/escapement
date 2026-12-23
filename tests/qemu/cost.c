/* How many instructions things take, from the task's view: from the last one before the call to the first one after it. Each
 * is done 100 times, and the least and the most is printed; most of the difference is whether the clock went on by a tick.
 * The numbers depend on the compiler. The test fails only if they are out of all proportion.
 *
 * Output:
 *   # to #: a call that changes nothing (clock)
 *   # to #: a lock that is free
 *   # to #: give, until the more urgent task that waited goes on
 *   # to #: yield, until the next task of this priority goes on
 *   # to #: unlock, until the more urgent task that waited goes on
 *   ok   none of them takes more than 1000
 */

#include "test.h"

enum { LOW, EQUAL, TAKER, LOCKER };
enum { LOCK };
enum { GIVEN, TRY };

struct shared {
    volatile uint32_t start, end;
};
ESC_SHARED(shared, 64, struct shared);

ESC_MEMORY(low, 2048, struct {});
ESC_MEMORY(equal, 1024, struct {});
ESC_MEMORY(taker, 1024, struct {});
ESC_MEMORY(locker, 1024, struct {});

static void run_equal(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        sys_yield();
        shared.data.end = instructions();
    }
}

static void run_taker(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        sys_take(GIVEN, ESC_FOREVER);
        shared.data.end = instructions();
    }
}

static void run_locker(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        sys_take(TRY, ESC_FOREVER);
        sys_lock(LOCK, ESC_FOREVER);
        shared.data.end = instructions();
        sys_unlock(LOCK);
    }
}

static void do_clock(void)
{
    shared.data.start = instructions();
    sys_clock();
    shared.data.end = instructions();
}

static void do_lock(void)
{
    shared.data.start = instructions();
    sys_lock(LOCK, ESC_FOREVER);
    shared.data.end = instructions();
    sys_unlock(LOCK);
}

static void do_give(void)
{
    shared.data.start = instructions();
    sys_give(GIVEN);
}

static void do_yield(void)
{
    shared.data.start = instructions();
    sys_yield();
}

static void do_unlock(void)
{
    sys_lock(LOCK, ESC_FOREVER);
    sys_give(TRY); /* now the other one waits for the lock */
    shared.data.start = instructions();
    sys_unlock(LOCK);
}

static bool measure(void (*action)(void), const char *what)
{
    uint32_t least = UINT32_MAX, most = 0;
    action(); /* gets the others to where they should be */
    for (int i = 0; i < 100; i++) {
        action();
        uint32_t took = shared.data.end - shared.data.start;
        least = took < least ? took : least;
        most = took > most ? took : most;
    }
    print("%u to %u: %s\n", least, most, what);
    return most <= 1000;
}

static void run_low(uint32_t restarts)
{
    (void)restarts;
    bool good = measure(do_clock, "a call that changes nothing (clock)");
    good &= measure(do_lock, "a lock that is free");
    good &= measure(do_give, "give, until the more urgent task that waited goes on");
    good &= measure(do_yield, "yield, until the next task of this priority goes on");
    good &= measure(do_unlock, "unlock, until the more urgent task that waited goes on");
    expect(good, "none of them takes more than 1000");
    finish(0);
}

#define TASK(function, name, urgency)                                                                                  \
    {                                                                                                                  \
        .entry = function, .memory = ESC_REGION(name), .stack = sizeof name.stack, .shared = ESC_REGION(shared),       \
        .device = FINISHER, .locks = ESC_BIT(LOCK), .semaphores = ESC_BIT(GIVEN) | ESC_BIT(TRY), .priority = urgency   \
    }

const struct esc_config esc_config = {
    .task = {
        [LOW] = TASK(run_low, low, 1),
        [EQUAL] = TASK(run_equal, equal, 1),
        [TAKER] = TASK(run_taker, taker, 2),
        [LOCKER] = TASK(run_locker, locker, 2),
    },
    .semaphore = {[GIVEN] = {.limit = 1}, [TRY] = {.limit = 1}},
};
