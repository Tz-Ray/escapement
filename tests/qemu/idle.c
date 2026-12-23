/* A machine with nothing to do sleeps: hours pass in a few thousand instructions.
 *
 * Output:
 *   ok   an hour has passed
 *   ok   in at most 3000 instructions
 *   ok   the longest timeout, 71 minutes, does not overflow
 *   ok   times that need more than 32 bits
 */

#include "test.h"

#define HOUR UINT32_C(3600000000)

ESC_MEMORY(sleeper, 2048, struct {});

static void run_sleeper(uint32_t restarts)
{
    (void)restarts;
    uint64_t start = sys_clock();
    uint32_t before = instructions();
    sys_sleep(HOUR);
    uint32_t took = instructions() - before;
    uint64_t passed = sys_clock() - start;
    expect(passed >= HOUR && passed <= HOUR + 2, "an hour has passed");
    expect(took <= 3000, "in at most 3000 instructions");

    start = sys_clock();
    work(20000); /* so that the kernel has to add 20 us to the timeout */
    sys_sleep(ESC_FOREVER - 1);
    passed = sys_clock() - start;
    expect(passed >= ESC_FOREVER - 1 && passed <= (uint64_t)ESC_FOREVER + 25, "the longest timeout, 71 minutes, does not overflow");

    start = sys_clock();
    bool good = sys_sleep_until(start + 500) == ESC_OK;
    passed = sys_clock() - start;
    expect(good && start > UINT32_MAX && passed >= 500 && passed <= 502, "times that need more than 32 bits");
    finish(0);
}

const struct esc_config esc_config = {
    .task = {{.entry = run_sleeper, .memory = ESC_REGION(sleeper), .stack = sizeof sleeper.stack, .device = FINISHER}},
};
