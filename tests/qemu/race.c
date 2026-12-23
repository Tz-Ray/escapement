/* A timer that ends at the very moment of a system call does not make the call act for the wrong task.
 *
 * One task makes calls at random moments. Another is woken every few microseconds and is more urgent. Each call takes a
 * noticeable part of a microsecond, so in many thousand calls the timer ends during quite a few of them.
 *
 * Seeds: 1 2 3
 * Output:
 *   ok   20000 rounds in which every call did what it should
 */

#include "test.h"

enum { CALLER, WAKER };
enum { LOCK };
enum { QUEUE };

ESC_MEMORY(caller, 2048, struct {});
ESC_MEMORY(waker, 1024, struct {});

static void run_caller(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = SEED;
    for (uint32_t i = 0; i < 20000; i++) {
        uint32_t message = 0;
        work(random_below(&random, 100));
        if (sys_lock(LOCK, ESC_NOW) != ESC_OK || sys_unlock(LOCK) != ESC_OK)
            expect(false, "the lock is mine");
        if (sys_send(QUEUE, i, ESC_NOW) != ESC_OK || sys_receive(QUEUE, &message, ESC_NOW) != ESC_OK || message != i)
            expect(false, "the message is mine");
    }
    expect(true, "20000 rounds in which every call did what it should");
    finish(0);
}

static void run_waker(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = SEED + 1;
    for (;;)
        if (sys_sleep(1 + random_below(&random, 5)) != ESC_OK)
            for (;;) /* then the caller never ends */
                ;
}

const struct esc_config esc_config = {
    .task = {
        [CALLER] = {
            .entry = run_caller, .memory = ESC_REGION(caller), .stack = sizeof caller.stack,
            .shared = {SEED_PAGE, 4096}, .device = FINISHER,
            .locks = ESC_BIT(LOCK), .queues = ESC_BIT(QUEUE), .priority = 1,
        },
        [WAKER] = {
            .entry = run_waker, .memory = ESC_REGION(waker), .stack = sizeof waker.stack,
            .shared = {SEED_PAGE, 4096}, .priority = 2,
        },
    },
    .queue_length = {[QUEUE] = 1},
};
