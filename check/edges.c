/* What the explorer does not try: arguments out of range, calls while no task runs, whether esc_init() sets everything and
 * keeps to its memory, and time that passes in one go instead of tick by tick. */
#include "escapement.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failed;

#define CHECK(condition) ((condition) ? (void)0 : (void)(printf("%s:%d: %s\n", __FILE__, __LINE__, #condition), failed = 1))

/* The call has to return ESC_INVALID and change nothing. */
#define REFUSED(k, call)                                    \
    do {                                                    \
        struct esc_kernel before = *(k);                    \
        CHECK((call) == ESC_INVALID);                       \
        CHECK(memcmp(&before, (k), sizeof before) == 0);    \
    } while (0)

static uint32_t below(uint32_t limit)
{
    static uint32_t state = 1;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (state >> 8) % limit;
}

static void anything(struct esc_kernel *k)
{
    static const uint32_t timeouts[] = {ESC_NOW, 1, 2, 3, 5, 8, ESC_FOREVER};
    uint32_t timeout = timeouts[below(sizeof timeouts / sizeof *timeouts)], message;
    enum esc_result result;
    switch (below(11)) {
    case 0: esc_lock(k, below(ESC_LOCKS), timeout); break;
    case 1: esc_unlock(k, below(ESC_LOCKS)); break;
    case 2: esc_take(k, below(ESC_SEMAPHORES), timeout); break;
    case 3: esc_give(k, below(ESC_SEMAPHORES)); break;
    case 4: esc_send(k, below(ESC_QUEUES), below(9), timeout); break;
    case 5: esc_receive(k, below(ESC_QUEUES), &message, timeout); break;
    case 6: esc_sleep(k, below(9)); break;
    case 7: esc_start(k, below(ESC_TASKS), below(ESC_PRIORITIES)); break;
    case 8: below(8) ? (void)0 : (void)esc_stop(k, below(ESC_TASKS)); break;
    case 9: esc_set_priority(k, below(ESC_TASKS), below(ESC_PRIORITIES)); break;
    default: esc_collect(k, &result, &message); break;
    }
}

/* The explorer lets one tick pass at a time, but the machine often many, over the ends of several timers. */
static void time_in_one_go(void)
{
    unsigned several = 0;
    struct esc_kernel k;
    for (int walk = 0; walk < 2000; walk++) {
        esc_init(&k);
        for (uint32_t s = 0; s < ESC_SEMAPHORES; s++)
            esc_semaphore_init(&k, s, 0, 1);
        for (uint32_t q = 0; q < ESC_QUEUES; q++)
            esc_queue_init(&k, q, below(ESC_QUEUE_LENGTH + 1));
        for (int step = 0; step < 100; step++) {
            anything(&k);
            struct esc_kernel at_once = k, one_by_one = k;
            uint32_t ticks = below(10), ended = 0;
            esc_advance(&at_once, ticks);
            for (uint32_t i = 0; i < ticks; i++) {
                ended += esc_until_timer(&one_by_one) == 1;
                esc_advance(&one_by_one, 1);
            }
            CHECK(memcmp(&at_once, &one_by_one, sizeof k) == 0);
            several += ended > 1;
            if (failed)
                return;
            if (below(2))
                k = at_once;
        }
    }
    CHECK(several > 1000); /* or this would not try much */
}

int main(void)
{
    static struct {
        unsigned char before[64];
        struct esc_kernel k;
        unsigned char after[64];
    } memory;
    memset(&memory, 0xa5, sizeof memory);
    struct esc_kernel *k = &memory.k;
    esc_init(k);
    for (unsigned i = 0; i < sizeof memory.before; i++)
        CHECK(memory.before[i] == 0xa5 && memory.after[i] == 0xa5);
    CHECK(k->running == ESC_NONE && esc_until_timer(k) == ESC_FOREVER);
    for (int t = 0; t < ESC_TASKS; t++)
        CHECK(k->task[t].state == ESC_DORMANT && k->task[t].held == ESC_NONE && k->task[t].next == ESC_NONE &&
              k->task[t].previous == ESC_NONE && k->task[t].earlier == ESC_NONE && k->task[t].later == ESC_NONE);
    for (int l = 0; l < ESC_LOCKS; l++)
        CHECK(k->lock[l].owner == ESC_NONE && k->lock[l].waiters == ESC_NONE && !k->lock[l].orphan);
    for (int s = 0; s < ESC_SEMAPHORES; s++)
        CHECK(k->semaphore[s].count == 0 && k->semaphore[s].limit == 0 && k->semaphore[s].waiters == ESC_NONE);
    for (int q = 0; q < ESC_QUEUES; q++)
        CHECK(k->queue[q].length == 0 && k->queue[q].count == 0 && k->queue[q].senders == ESC_NONE && k->queue[q].receivers == ESC_NONE);
    time_in_one_go();

    CHECK(esc_semaphore_init(k, 1, 2, 3) == ESC_OK && k->semaphore[1].count == 2 && k->semaphore[1].limit == 3);
    CHECK(esc_semaphore_init(k, 0, 1, 1) == ESC_OK && k->semaphore[0].count == 1 && k->semaphore[0].limit == 1);
    CHECK(esc_queue_init(k, 0, ESC_QUEUE_LENGTH) == ESC_OK && k->queue[0].length == ESC_QUEUE_LENGTH);
    CHECK(esc_queue_init(k, 1, 1) == ESC_OK && k->queue[1].length == 1);
    REFUSED(k, esc_semaphore_init(k, 0, 2, 1));

    /* Nobody runs. */
    enum esc_result result;
    uint32_t message = 7;
    REFUSED(k, esc_lock(k, 0, ESC_NOW));
    REFUSED(k, esc_unlock(k, 0));
    REFUSED(k, esc_take(k, 0, ESC_NOW));
    REFUSED(k, esc_send(k, 0, 1, ESC_NOW));
    REFUSED(k, esc_receive(k, 0, &message, ESC_NOW));
    REFUSED(k, esc_sleep(k, 1));
    CHECK(!esc_collect(k, &result, &message) && message == 7);
    esc_yield(k);
    CHECK(k->running == ESC_NONE);

    /* The first number that is too high, and the highest there is. */
    CHECK(esc_start(k, ESC_TASKS - 1, ESC_PRIORITIES - 1) == ESC_OK && k->running == ESC_TASKS - 1);
    const uint32_t beyond[] = {0, 1, UINT32_MAX};
    for (int i = 0; i < 3; i++) {
        uint32_t more = beyond[i];
#define TOO_HIGH(count) (more == UINT32_MAX ? more : (count) + more)
        REFUSED(k, esc_lock(k, TOO_HIGH(ESC_LOCKS), ESC_NOW));
        REFUSED(k, esc_unlock(k, TOO_HIGH(ESC_LOCKS)));
        REFUSED(k, esc_semaphore_init(k, TOO_HIGH(ESC_SEMAPHORES), 0, 1));
        REFUSED(k, esc_take(k, TOO_HIGH(ESC_SEMAPHORES), ESC_NOW));
        REFUSED(k, esc_give(k, TOO_HIGH(ESC_SEMAPHORES)));
        REFUSED(k, esc_queue_init(k, TOO_HIGH(ESC_QUEUES), 1));
        REFUSED(k, esc_queue_init(k, 0, TOO_HIGH(ESC_QUEUE_LENGTH + 1)));
        REFUSED(k, esc_send(k, TOO_HIGH(ESC_QUEUES), 1, ESC_NOW));
        REFUSED(k, esc_receive(k, TOO_HIGH(ESC_QUEUES), &message, ESC_NOW));
        REFUSED(k, esc_start(k, TOO_HIGH(ESC_TASKS), 1));
        REFUSED(k, esc_start(k, 0, TOO_HIGH(ESC_PRIORITIES)));
        REFUSED(k, esc_stop(k, TOO_HIGH(ESC_TASKS)));
        REFUSED(k, esc_set_priority(k, TOO_HIGH(ESC_TASKS), 1));
        REFUSED(k, esc_set_priority(k, ESC_TASKS - 1, TOO_HIGH(ESC_PRIORITIES)));
    }
    REFUSED(k, esc_start(k, ESC_TASKS - 1, 1)); /* already started */
    REFUSED(k, esc_stop(k, 0));                 /* not started */
    REFUSED(k, esc_set_priority(k, 0, 1));
    CHECK(esc_set_priority(k, ESC_TASKS - 1, 1) == ESC_OK && k->task[ESC_TASKS - 1].priority == 1);

    /* The longest and the shortest wait */
    CHECK(esc_sleep(k, 0) == ESC_OK && k->running == ESC_TASKS - 1);
    CHECK(esc_sleep(k, ESC_FOREVER - 1) == ESC_WAIT && esc_until_timer(k) == ESC_FOREVER - 1);
    esc_advance(k, ESC_FOREVER - 2);
    CHECK(k->running == ESC_NONE && esc_until_timer(k) == 1);
    esc_advance(k, UINT32_MAX);
    CHECK(k->running == ESC_TASKS - 1 && esc_until_timer(k) == ESC_FOREVER);
    CHECK(esc_collect(k, &result, &message) && result == ESC_OK && message == 0);
    CHECK(!esc_collect(k, &result, &message));

    if (!failed)
        printf("edges: all as it should be\n");
    return failed;
}
