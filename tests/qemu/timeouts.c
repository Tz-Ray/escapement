/* A timeout counts from the call and is never too short, however long ago the kernel last ran.
 *
 * Seeds: 1 2 3
 * Output:
 *   ok   sleeps last as long as asked, and at most 2 us longer
 *   ok   so do timeouts for a semaphore, a queue and a lock
 *   ok   not waiting takes no time
 */

#include "test.h"

enum { TESTER, OWNER };
enum { HELD };
enum { NEVER };
enum { EMPTY };

ESC_MEMORY(tester, 2048, struct {});
ESC_MEMORY(owner, 1024, struct {});

static enum esc_result wait_for(uint32_t what, uint32_t ticks)
{
    uint32_t message;
    switch (what) {
    case 0: return sys_sleep(ticks);
    case 1: return sys_take(NEVER, ticks);
    case 2: return sys_receive(EMPTY, &message, ticks);
    default: return sys_lock(HELD, ticks);
    }
}

static bool lasts(uint32_t what, uint32_t ticks, uint32_t before)
{
    work(before);
    uint32_t start = nanoseconds();
    enum esc_result result = wait_for(what, ticks);
    uint32_t took = nanoseconds() - start;
    if (result == (what ? ESC_TIMEOUT : ESC_OK) && took >= ticks * 1000 && took <= ticks * 1000 + 2000)
        return true;
    print("waiting %u for %u us after %u instructions took %u ns and returned %u\n", what, ticks, before, took, (unsigned)result);
    return false;
}

static void run_tester(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = SEED;
    bool good = true;
    sys_sleep(10); /* until the owner has the lock */
    for (int i = 0; i < 300 && good; i++)
        good = lasts(0, 1 + random_below(&random, 60), random_below(&random, 100000));
    expect(good, "sleeps last as long as asked, and at most 2 us longer");
    for (int i = 0; i < 300 && good; i++)
        good = lasts(1 + random_below(&random, 3), 1 + random_below(&random, 60), random_below(&random, 100000));
    expect(good, "so do timeouts for a semaphore, a queue and a lock");
    uint32_t start = nanoseconds();
    good = wait_for(0, 0) == ESC_OK;
    for (uint32_t what = 1; what < 4; what++)
        good &= wait_for(what, ESC_NOW) == ESC_TIMEOUT;
    expect(good && nanoseconds() - start < 3000, "not waiting takes no time");
    finish(0);
}

static void run_owner(uint32_t restarts)
{
    (void)restarts;
    sys_lock(HELD, ESC_FOREVER);
    sys_sleep(ESC_FOREVER);
}

const struct esc_config esc_config = {
    .task = {
        [TESTER] = {
            .entry = run_tester, .memory = ESC_REGION(tester), .stack = sizeof tester.stack,
            .shared = {SEED_PAGE, 4096}, .device = FINISHER,
            .locks = ESC_BIT(HELD), .semaphores = ESC_BIT(NEVER), .queues = ESC_BIT(EMPTY), .priority = 2,
        },
        [OWNER] = {
            .entry = run_owner, .memory = ESC_REGION(owner), .stack = sizeof owner.stack,
            .locks = ESC_BIT(HELD), .priority = 1,
        },
    },
    .semaphore = {[NEVER] = {.limit = 1}},
    .queue_length = {[EMPTY] = 1},
};
