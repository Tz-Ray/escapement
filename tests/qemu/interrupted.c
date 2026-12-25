/* How long the most urgent task takes for a round when one less urgent task after the other wakes during it. They have to wait, but
 * each timer interrupt takes its time. tests/bound.py compares this with what analysis/response.py says.
 *
 * Output:
 *   # instructions a round, # us alone, # us while 14 less urgent tasks wake
 */

#include "test.h"

enum { URGENT = ESC_TASKS - 1, OTHERS = 14, ROUNDS = 20, PERIOD = 200 };

ESC_MEMORY(urgent, 1024, struct {});

static void run_urgent(uint32_t restarts)
{
    (void)restarts;
    uint32_t cost = 0, longest[2] = {0};
    for (uint32_t round = 1; round <= ROUNDS; round++) {
        /* From the middle on, the round begins with the others and not long before them. */
        uint32_t together = round > ROUNDS / 2, begin = round * PERIOD - (together ? 0 : PERIOD / 2);
        sys_sleep_until(begin);
        uint32_t first = instructions();
        work(14000);
        uint32_t took = (uint32_t)sys_clock() - begin, instead = instructions() - first;
        if (!together && instead > cost)
            cost = instead;
        if (took > longest[together])
            longest[together] = took;
    }
    print("%u instructions a round, %u us alone, %u us while %u less urgent tasks wake\n", cost, longest[0], longest[1], OTHERS);
    finish(0);
}

static void run_other(uint32_t me)
{
    for (uint32_t begin = PERIOD + 1 + me;; begin += PERIOD)
        sys_sleep_until(begin);
}

#define OTHER(n)                                                                                                       \
    ESC_MEMORY(other_##n, 256, struct {});                                                                             \
    static void run_other_##n(uint32_t restarts)                                                                       \
    {                                                                                                                  \
        (void)restarts;                                                                                                \
        run_other(n);                                                                                                  \
    }
OTHER(0)
OTHER(1)
OTHER(2)
OTHER(3)
OTHER(4)
OTHER(5)
OTHER(6)
OTHER(7)
OTHER(8)
OTHER(9)
OTHER(10)
OTHER(11)
OTHER(12)
OTHER(13)

#define TASK(function, name, urgency)                                                                                  \
    {.entry = function, .memory = ESC_REGION(name), .stack = sizeof name.stack, .device = FINISHER, .priority = urgency}
#define OTHER_TASK(n) [n] = TASK(run_other_##n, other_##n, 1 + n)

const struct esc_config esc_config = {
    .task = {
        OTHER_TASK(0), OTHER_TASK(1), OTHER_TASK(2), OTHER_TASK(3), OTHER_TASK(4), OTHER_TASK(5), OTHER_TASK(6),
        OTHER_TASK(7), OTHER_TASK(8), OTHER_TASK(9), OTHER_TASK(10), OTHER_TASK(11), OTHER_TASK(12), OTHER_TASK(13),
        [URGENT] = TASK(run_urgent, urgent, 20),
    },
};
