/* Nor is a configuration in which a task could write to the memory of another.
 *
 * Status: 99
 * Output:
 *   panic: a task may use the memory of another
 */

#include "test.h"

ESC_MEMORY(victim, 1024, struct {});
ESC_MEMORY(thief, 1024, struct {});

static void run(uint32_t restarts)
{
    (void)restarts;
    print("not reached\n");
}

const struct esc_config esc_config = {
    .task = {
        {.entry = run, .memory = ESC_REGION(victim), .stack = sizeof victim.stack},
        {.entry = run, .memory = ESC_REGION(thief), .stack = sizeof thief.stack, .shared = ESC_REGION(victim)},
    },
};
