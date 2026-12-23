/* A fault in the kernel itself ends everything, says why, and does not look like success. Here the kernel runs a handler of
 * the application that reads address 0.
 *
 * Status: 99
 * Output:
 *   cause #5 address #0 pc #
 *   panic: fault in the kernel
 */

#include "test.h"

ESC_MEMORY(memory, 1024, struct {});

static void run(uint32_t restarts)
{
    (void)restarts;
    *(volatile uint32_t *)VIRT_CLINT = 1; /* a software interrupt */
    print("not reached\n");
}

static void handler(void)
{
    (void)*(volatile uint32_t *)0;
}

const struct esc_config esc_config = {
    .task = {{.entry = run, .memory = ESC_REGION(memory), .stack = sizeof memory.stack, .device = {VIRT_CLINT, 8}}},
    .software_interrupt = handler,
};
