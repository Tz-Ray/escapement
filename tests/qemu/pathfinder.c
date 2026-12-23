/* The Mars Pathfinder scenario: the most urgent task shares a lock with the least urgent one, and tasks in between have a lot
 * to do. In 1997 the bus task then waited until the communication was done, and a watchdog reset the spacecraft. Here the
 * weather task inherits the priority of the bus task and gives the lock back at once.
 *
 * Output:
 *   ok   the bus task had to wait for the lock at least 50 times
 *   ok   at least 20 times while the communication had work to do
 *   ok   never longer than the weather task holds it
 *   ok   500 cycles without missing a deadline
 */

#include "test.h"

enum { BUS, COMMUNICATION, WEATHER };
enum { BUS_LOCK };

#define CYCLE 1000         /* us */
#define HOLDS 50           /* us that the weather task has the lock for */
#define TRANSMISSION 3500  /* us */

struct shared {
    volatile bool transmitting;
};
ESC_SHARED(shared, 64, struct shared);

ESC_MEMORY(bus, 2048, struct {});
ESC_MEMORY(communication, 2048, struct {});
ESC_MEMORY(weather, 2048, struct {});

static void run_bus(uint32_t restarts)
{
    (void)restarts;
    uint64_t due = sys_clock();
    uint32_t waited = 0, inversions = 0, worst = 0, missed = 0;
    for (int i = 0; i < 500; i++) {
        due += CYCLE;
        missed += sys_sleep_until(due) != ESC_OK;
        bool transmitting = shared.data.transmitting;
        uint64_t before = sys_clock();
        sys_lock(BUS_LOCK, ESC_FOREVER);
        uint32_t took = (uint32_t)(sys_clock() - before);
        work(20000);
        sys_unlock(BUS_LOCK);
        waited += took > 2;
        inversions += took > 2 && transmitting;
        if (took > worst)
            worst = took;
    }
    expect(waited >= 50, "the bus task had to wait for the lock at least 50 times");
    expect(inversions >= 20, "at least 20 times while the communication had work to do");
    expect(worst <= HOLDS + 10, "never longer than the weather task holds it");
    expect(missed == 0, "500 cycles without missing a deadline");
    finish(0);
}

static void run_communication(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = 1;
    for (;;) {
        sys_sleep(2000 + random_below(&random, 2000));
        shared.data.transmitting = true;
        work(TRANSMISSION * 1000);
        shared.data.transmitting = false;
    }
}

static void run_weather(uint32_t restarts)
{
    (void)restarts;
    uint32_t random = 2;
    for (;;) {
        sys_lock(BUS_LOCK, ESC_FOREVER);
        work(HOLDS * 1000);
        sys_unlock(BUS_LOCK);
        sys_sleep(random_below(&random, 100));
    }
}

#define TASK(function, name, urgency)                                                                                  \
    {                                                                                                                  \
        .entry = function, .memory = ESC_REGION(name), .stack = sizeof name.stack, .shared = ESC_REGION(shared),       \
        .device = FINISHER, .locks = ESC_BIT(BUS_LOCK), .priority = urgency                                            \
    }

const struct esc_config esc_config = {
    .task = {
        [BUS] = TASK(run_bus, bus, 30),
        [COMMUNICATION] = TASK(run_communication, communication, 20),
        [WEATHER] = TASK(run_weather, weather, 5),
    },
};
