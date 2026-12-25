/* A driver in user mode. The kernel only turns the interrupt into a semaphore; the driver reads the characters, and another
 * task decides what to answer.
 *
 * Input: The driver of this UART has no more rights than any other task. It gets one page of memory and eight registers.
 * Output:
 *   THE DRIVER OF THIS UART HAS NO MORE RIGHTS THAN ANY OTHER TASK. IT GETS ONE PAGE OF MEMORY AND EIGHT REGISTERS.
 *   ok   one interrupt for each character
 *   ok   only the driver can enable it
 */

#include "test.h"

enum { DRIVER, SHOUTER };
enum { RECEIVED };
enum { TYPED };

struct shared {
    volatile uint32_t interrupts;
};
ESC_SHARED(shared, 64, struct shared);

ESC_MEMORY(driver, 2048, struct {});
ESC_MEMORY(shouter, 2048, struct {});

static void run_driver(uint32_t restarts)
{
    (void)restarts;
    volatile uint8_t *uart = (volatile uint8_t *)VIRT_UART;
    uart[1] = 1; /* interrupt while a character waits */
    for (;;) {
        sys_enable_interrupt(VIRT_UART_SOURCE);
        sys_take(RECEIVED, ESC_FOREVER);
        shared.data.interrupts++;
        sys_send(TYPED, uart[0], ESC_FOREVER); /* if there is another one, the next interrupt comes at once */
    }
}

static void run_shouter(uint32_t restarts)
{
    (void)restarts;
    uint32_t c = 0, count = 0;
    while (c != '\n') {
        sys_receive(TYPED, &c, ESC_FOREVER);
        count++;
        sys_print((char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c));
    }
    expect(count == shared.data.interrupts, "one interrupt for each character");
    expect(sys_enable_interrupt(VIRT_UART_SOURCE) == ESC_INVALID, "only the driver can enable it");
    finish(0);
}

const struct esc_config esc_config = {
    .task = {
        [DRIVER] = {
            .entry = run_driver, .memory = ESC_REGION(driver), .stack = sizeof driver.stack, .device = {VIRT_UART, 8},
            .shared = ESC_REGION(shared), .semaphores = ESC_BIT(RECEIVED), .queues = ESC_BIT(TYPED), .priority = 10,
        },
        [SHOUTER] = {
            .entry = run_shouter, .memory = ESC_REGION(shouter), .stack = sizeof shouter.stack, .device = FINISHER,
            .shared = ESC_REGION(shared), .queues = ESC_BIT(TYPED), .priority = 5,
        },
    },
    .semaphore = {[RECEIVED] = {.limit = 1}},
    .queue_length = {[TYPED] = 8},
    .interrupt = {{.source = VIRT_UART_SOURCE, .semaphore = RECEIVED, .task = DRIVER}},
};
