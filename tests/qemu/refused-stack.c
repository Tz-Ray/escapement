/* Nor is one with a stack that is larger than the memory of its task.
 *
 * Status: 99
 * Output:
 *   panic: a task has no proper memory or stack
 */

#include "test.h"

ESC_MEMORY(memory, 1024, struct {});

static void run(uint32_t restarts)
{
    (void)restarts;
    print("not reached\n");
}

const struct esc_config esc_config = {
    .task = {{.entry = run, .memory = ESC_REGION(memory), .stack = sizeof memory + 16}},
};
