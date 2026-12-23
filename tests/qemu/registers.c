/* A task that is interrupted at any instruction finds all its registers as they were.
 *
 * Three tasks fill every register with random numbers, let time pass and look at them again. The most urgent ones sleep
 * meanwhile, for random times, so when they wake they interrupt the least urgent one at random places, and each other. Not even
 * the stack pointer is valid while they do this, which the kernel must not mind.
 *
 * Seeds: 1 2 3 4 5 6 7 8
 * Output:
 *   ok   2000 rounds with all 31 registers
 *   ok   at least 500 of them were interrupted by another task
 */

#include "test.h"

struct area {
    uintptr_t before[32], after[32], stack;
};

/* In hold.S. Each needs some registers for itself and cannot check them, but no register is left out by all. */
void hold_a(struct area *area, uintptr_t loops);
void hold_b(struct area *area, uintptr_t loops);
void hold_c(struct area *area, uintptr_t ticks);

static const struct {
    void (*hold)(struct area *area, uintptr_t n);
    uint32_t needs;
} way[] = {
    {hold_a, ESC_BIT(5) | ESC_BIT(6)},
    {hold_b, ESC_BIT(9) | ESC_BIT(15)},
    {hold_c, ESC_BIT(10) | ESC_BIT(11) | ESC_BIT(17) | ESC_BIT(18)},
};

enum { LOW, MIDDLE, HIGH };

ESC_MEMORY(low, 4096, struct area);
ESC_MEMORY(middle, 4096, struct area);
ESC_MEMORY(high, 4096, struct area);

static void round(struct area *area, uint32_t *random, int how, uintptr_t n)
{
    for (int r = 1; r < 32; r++) {
        area->before[r] = random_below(random, UINT32_MAX);
        area->before[r] |= area->before[r] << (__riscv_xlen / 2);
    }
    way[how].hold(area, n);
    for (int r = 1; r < 32; r++) {
        if (!(way[how].needs >> r & 1) && area->before[r] != area->after[r]) {
            print("FAIL x%d was %p and is %p\n", r, (void *)area->before[r], (void *)area->after[r]);
            finish(1);
        }
    }
}

static void other(struct area *area, uint32_t random, uint32_t sleep)
{
    for (;;) {
        round(area, &random, 2, 1 + random_below(&random, sleep));
        round(area, &random, (int)random_below(&random, 2), 1 + random_below(&random, 300));
    }
}

static void run_high(uint32_t restarts)
{
    (void)restarts;
    other(&high.data, SEED * 3 + 1, 30);
}

static void run_middle(uint32_t restarts)
{
    (void)restarts;
    other(&middle.data, SEED * 5 + 2, 10);
}

static void run_low(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = SEED * 7 + 3, interrupted = 0;
    for (int i = 0; i < 2000; i++) {
        uint32_t loops = 1 + random_below(&random, 3000), start = instructions();
        round(&low.data, &random, i % 2, loops);
        interrupted += instructions() - start > 2 * loops + 2500; /* it takes less than that by itself */
    }
    expect(true, "2000 rounds with all 31 registers");
    expect(interrupted >= 500, "at least 500 of them were interrupted by another task");
    finish(0);
}

#define TASK(function, name, urgency)                                                                               \
    {                                                                                                               \
        .entry = function, .memory = ESC_REGION(name), .stack = sizeof name.stack, .shared = {SEED_PAGE, 4096},     \
        .device = FINISHER, .priority = urgency                                                                     \
    }

const struct esc_config esc_config = {
    .task = {
        [LOW] = TASK(run_low, low, 1),
        [MIDDLE] = TASK(run_middle, middle, 2),
        [HIGH] = TASK(run_high, high, 3),
    },
};
