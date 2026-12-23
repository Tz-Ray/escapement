/* A periodic task is woken on time, every time, whatever less urgent tasks do.
 *
 * Seeds: 1 2 3
 * Output:
 *   ok   woken 2000 times at intervals of 200 us, each at most 1 us late
 *   ok   no time was lost on the way
 *   ok   a deadline that is over is reported at once
 */

#include "test.h"

enum { HEARTBEAT, BURSTS, BUSY };
enum { STATE };

ESC_MEMORY(heartbeat, 2048, struct {});
ESC_MEMORY(bursts, 2048, struct {});
ESC_MEMORY(busy, 2048, struct {});

static void run_heartbeat(uint32_t restarts)
{
    (void)restarts;
    uint64_t start = sys_clock() + 200, due = start;
    uint32_t worst = 0;
    for (int i = 0; i < 2000; i++) {
        if (sys_sleep_until(due) != ESC_OK)
            expect(false, "the sleep ends well");
        uint32_t late = (uint32_t)(sys_clock() - due);
        if (late > worst)
            worst = late;
        work(20000);
        due += 200;
    }
    uint32_t total = (uint32_t)(sys_clock() - start);
    expect(worst <= 1, "woken 2000 times at intervals of 200 us, each at most 1 us late");
    expect(total >= 1999 * 200 + 20 && total <= 1999 * 200 + 22, "no time was lost on the way");
    expect(sys_sleep_until(due - 200) == ESC_TIMEOUT, "a deadline that is over is reported at once");
    finish(0);
}

static void run_bursts(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = SEED;
    for (;;) {
        sys_sleep(random_below(&random, 150));
        sys_lock(STATE, ESC_FOREVER);
        work(random_below(&random, 50000));
        sys_unlock(STATE);
    }
}

static void run_busy(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = SEED + 1;
    for (;;) {
        sys_lock(STATE, random_below(&random, 100));
        work(random_below(&random, 5000));
        sys_unlock(STATE);
    }
}

#define TASK(function, name, urgency)                                                                               \
    {                                                                                                               \
        .entry = function, .memory = ESC_REGION(name), .stack = sizeof name.stack, .shared = {SEED_PAGE, 4096},     \
        .device = FINISHER, .locks = ESC_BIT(STATE), .priority = urgency                                            \
    }

const struct esc_config esc_config = {
    .task = {
        [HEARTBEAT] = TASK(run_heartbeat, heartbeat, 20),
        [BURSTS] = TASK(run_bursts, bursts, 10),
        [BUSY] = TASK(run_busy, busy, 5),
    },
};
