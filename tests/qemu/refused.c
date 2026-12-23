/* A configuration that would open the kernel to a task is not run at all.
 *
 * Status: 99
 * Output:
 *   panic: a region reaches into the kernel
 */

#include "test.h"

ESC_MEMORY(memory, 1024, struct {});

static void run(uint32_t restarts)
{
    (void)restarts;
    print("not reached\n");
}

const struct esc_config esc_config = {
    .task = {{.entry = run, .memory = ESC_REGION(memory), .stack = sizeof memory.stack, .shared = {VIRT_RAM, 1 << 20}}},
};
