/* How many instructions things take, from the task's view: from the last one before the call, fault or interrupt to the first one
 * after it, whoever goes on then. Interrupts are off for nearly all of it. Each is done 100 times, and the least and the most is
 * printed; most of the difference is whether the clock went on by a tick. Where timers end during a call, it is done a little
 * later within a tick each time, until they end before the kernel has looked at the clock, and so in the same trap.
 *
 * demo/lander/timing.py takes INTERRUPT, ROUND_END and LONGEST from here. The test fails if they are too low. The numbers depend
 * on the compiler.
 *
 * Output:
 *   # to #: a call that changes nothing (clock)
 *   # to #: a lock that is free
 *   # to #: give, until the more urgent task that waited goes on
 *   # to #: yield, until the next task of this priority goes on
 *   # to #: unlock, until the more urgent task that waited goes on
 *   # to #: start of a less urgent task
 *   # to #: a fault, the task is started again
 *   # to #: stop of a task with a lock that another waits for
 *   # to #: stop of a task with 12 locks that others wait for
 *   # to #: a timer ends, until its task goes on
 *   # to #: 12 timers end together
 *   # to #: the end of a round, with 6 timers that end earlier than the next one begins
 *   #: sleep, and 6 timers end
 *   #: unlock for one who waits, and 5 timers end
 *   #: start of a task, and 5 timers end
 *   #: stop of a task with 2 locks for 2 who wait, and 3 timers end
 *   #: a fault of such a task, someone is told, and 3 timers end
 *   #: a fault, the task is started again, and 6 timers end
 *   #: a fault, the task is started again, 2 who wait for a lock give up, and 3 timers end
 *   #: a fault, the task is started again, 3 give up, one of them with a lock that another waits for, and 2 timers end
 *   ok   none of them takes longer than it may
 */

#include "test.h"

/* For the analysis: what the release of a task costs those it interrupts; what a round of the lander does after its last look at
 * the clock; and the longest time interrupts are off there. Of the lines above, those from "sleep" on are the longest ways through
 * the kernel found for it, with its seven tasks and two locks. In the last but one, the supervisor fails while everyone else wakes,
 * two of them because they give up waiting for the lock that telemetry has.
 *
 * LONGEST leaves out the last one. There guidance waits for a lock while it still has the other one. Its program does not do that,
 * but radiation can make it. The analysis is for flights without radiation. */
enum { INTERRUPT = 500, ROUND_END = 1300, LONGEST = 1400, WITH_A_LOCK_TOO_MANY = 1700 };

enum { LOW, EQUAL, FAULTY, RESTARTED, CROWD, OTHERS = 12 };
enum { TOLD = CROWD - 1 }; /* A semaphore. Those with the number of a task of the crowd are for its orders. */
enum order { SLEEP, LOCK, TAKE, GIVE_UP, KEEP_AND_GIVE_UP };
enum act { CLOCK, FREE_LOCK, GIVE, YIELD, UNLOCK, START, FAULT, FAULT_AND_RESTART, STOP, TIMER, ROUND, FALL_ASLEEP };

static const struct plan {
    enum act act;
    uint8_t locks, told;     /* how many of the crowd wait for a lock, and for TOLD */
    uint8_t give_up, timers; /* how many wait for a lock until they give up, and for their timers */
    bool chain;              /* the least urgent of those who give up has a lock itself, and the most urgent waits for that one */
    bool during;             /* these timers end during the call, and they give up */
    uint32_t limit;
    const char *what;
} plans[] = {
    {CLOCK, .limit = 1000, .what = "a call that changes nothing (clock)"},
    {FREE_LOCK, .limit = 1000, .what = "a lock that is free"},
    {GIVE, .told = 1, .limit = 1000, .what = "give, until the more urgent task that waited goes on"},
    {YIELD, .limit = 1000, .what = "yield, until the next task of this priority goes on"},
    {UNLOCK, .locks = 1, .limit = 1000, .what = "unlock, until the more urgent task that waited goes on"},
    {START, .limit = 1000, .what = "start of a less urgent task"},
    {FAULT_AND_RESTART, .limit = 1000, .what = "a fault, the task is started again"},
    {STOP, .locks = 1, .limit = 1000, .what = "stop of a task with a lock that another waits for"},
    {STOP, .locks = 12, .limit = 3000, .what = "stop of a task with 12 locks that others wait for"},
    {TIMER, .timers = 1, .limit = INTERRUPT, .what = "a timer ends, until its task goes on"},
    {TIMER, .timers = 12, .limit = 3000, .what = "12 timers end together"},
    {ROUND, .timers = 6, .limit = ROUND_END, .what = "the end of a round, with 6 timers that end earlier than the next one begins"},
    {FALL_ASLEEP, .timers = 6, .during = true, .limit = LONGEST, .what = "sleep, and 6 timers end"},
    {UNLOCK, .locks = 1, .timers = 5, .during = true, .limit = LONGEST, .what = "unlock for one who waits, and 5 timers end"},
    {START, .timers = 5, .during = true, .limit = LONGEST, .what = "start of a task, and 5 timers end"},
    {STOP, .locks = 2, .timers = 3, .during = true, .limit = LONGEST, .what = "stop of a task with 2 locks for 2 who wait, and 3 timers end"},
    {FAULT, .locks = 2, .told = 1, .timers = 3, .during = true, .limit = LONGEST, .what = "a fault of such a task, someone is told, and 3 timers end"},
    {FAULT_AND_RESTART, .timers = 6, .during = true, .limit = LONGEST, .what = "a fault, the task is started again, and 6 timers end"},
    {FAULT_AND_RESTART, .give_up = 2, .timers = 3, .during = true, .limit = LONGEST, .what = "a fault, the task is started again, 2 who wait for a lock give up, and 3 timers end"},
    {FAULT_AND_RESTART, .give_up = 3, .chain = true, .timers = 2, .during = true, .limit = WITH_A_LOCK_TOO_MANY,
     .what = "a fault, the task is started again, 3 give up, one of them with a lock that another waits for, and 2 timers end"},
};

struct shared {
    volatile uint32_t start, end;
    volatile uint32_t begin, delay, timers_end, locks; /* for this time */
    volatile bool yields, faults, ended, too_early; /* the timers have ended; and that was before the call */
    volatile uint8_t order[ESC_TASKS], object[ESC_TASKS];
};
ESC_SHARED(shared, 64, struct shared);

ESC_MEMORY(low, 2048, struct {});
ESC_MEMORY(equal, 256, struct {});
ESC_MEMORY(faulty, 512, struct {});
ESC_MEMORY(restarted, 512, struct {});

/* The kernel has just looked at the clock, so most of the time no tick passes until it looks again. */
static void start(void)
{
    sys_clock();
    shared.data.too_early = shared.data.ended;
    shared.data.end = 0;
    shared.data.start = instructions();
}

/* The first who goes on. */
static void stamp(void)
{
    if (shared.data.end == 0)
        shared.data.end = instructions();
}

static void run_equal(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        if (shared.data.yields)
            sys_yield();
        stamp();
    }
}

/* Takes its locks, and faults, or waits until it is stopped. */
static void run_victim(uint32_t restarts)
{
    if (restarts != 0)
        return;
    for (uint32_t l = 0; l < shared.data.locks; l++)
        sys_lock(l, ESC_FOREVER);
    if (!shared.data.faults)
        sys_sleep(ESC_FOREVER - 1);
    sys_sleep_until(shared.data.begin);
    work(shared.data.delay);
    start();
    *(volatile uint32_t *)4 = 0;
}

static void run_crowd(uint32_t me)
{
    for (;;) {
        sys_take(me, ESC_FOREVER);
        uint32_t object = shared.data.object[me];
        switch (shared.data.order[me]) {
        case SLEEP: sys_sleep_until(shared.data.timers_end); break;
        case LOCK: sys_lock(object, 5000); break;
        case KEEP_AND_GIVE_UP:
            sys_lock(1, ESC_FOREVER);
            sys_sleep(8); /* the others give up before this one */
            /* fall through */
        case GIVE_UP: /* exactly when the others wake: a timeout counts from the next tick on, and this one has just begun */
            sys_sleep(1);
            sys_lock(object, shared.data.timers_end - (uint32_t)sys_clock() - 1);
            break;
        default: sys_take(object, 5000); break;
        }
        stamp();
        if (shared.data.order[me] == LOCK)
            sys_unlock(object);
        else if (shared.data.order[me] == KEEP_AND_GIVE_UP)
            sys_unlock(1);
        else if (shared.data.order[me] == SLEEP)
            shared.data.ended = true;
    }
}

/* Runs at once until it waits. */
static void tell(uint32_t who, enum order order, uint32_t object)
{
    shared.data.order[who] = (uint8_t)order;
    shared.data.object[who] = (uint8_t)object;
    sys_give(who);
}

static uint32_t once(const struct plan *p, uint32_t i)
{
    bool faults = p->act == FAULT || p->act == FAULT_AND_RESTART;
    uint32_t victim = p->act == FAULT_AND_RESTART ? RESTARTED : FAULTY, next = CROWD;
    shared.data.begin = (uint32_t)sys_clock() + 10 + 2 * (p->locks + p->told + p->timers) + 5 * p->give_up; /* when all are where they should be */
    shared.data.timers_end = shared.data.begin + (p->act == ROUND ? 5 : 2);
    shared.data.delay = 10 * i;
    shared.data.locks = p->locks;
    shared.data.faults = faults;
    shared.data.yields = p->act == YIELD;
    shared.data.start = 0;
    shared.data.ended = false;

    if (p->act == UNLOCK || p->give_up)
        sys_lock(0, ESC_FOREVER);
    if (p->act == STOP || faults)
        sys_start(victim, p->give_up ? 3 + p->give_up : 2); /* above those whose priority this task inherits */
    for (uint32_t l = 0; l < p->locks; l++)
        tell(next++, LOCK, l);
    if (p->told)
        tell(next++, TAKE, TOLD);
    if (p->chain)
        tell(next, KEEP_AND_GIVE_UP, 0);
    for (uint32_t g = p->give_up; g-- > p->chain;) { /* the most urgent first, so this task loses priority each time one gives up */
        tell(next + g, GIVE_UP, p->chain && g == p->give_up - 1u);
        sys_sleep(3);
    }
    next += p->give_up;
    for (uint32_t t = 0; t < p->timers; t++)
        tell(next++, SLEEP, 0);

    if (faults) {
        while (shared.data.start == 0)
            ;
    } else {
        sys_sleep_until(shared.data.begin);
        work(shared.data.delay);
        switch (p->act) {
        case CLOCK: start(); sys_clock(); break;
        case FREE_LOCK: start(); sys_lock(0, ESC_FOREVER); break;
        case GIVE: start(); sys_give(TOLD); break;
        case YIELD: start(); sys_yield(); break;
        case UNLOCK: start(); sys_unlock(0); break;
        case START: start(); sys_start(FAULTY, 0); break;
        case STOP: start(); sys_stop(FAULTY); break;
        case TIMER:
            start();
            for (uint32_t now = instructions(); shared.data.end == 0; now = instructions())
                shared.data.start = now;
            break;
        case ROUND: /* as the supervisor of the lander does it, who has the longest way: finish_round(), and what follows */
            start();
            sys_clock();
            work(60);
            sys_clock();
            work(20);
            sys_take(TOLD, 6);
            break;
        default: start(); sys_sleep(6); break;
        }
    }
    stamp();
    uint32_t took = shared.data.end - shared.data.start;

    if (p->act == START)
        sys_stop(FAULTY);
    sys_sleep(6); /* until all have what they wait for, or have given up */
    if (p->act == FREE_LOCK || p->give_up)
        sys_unlock(0);
    return took;
}

static bool measure(const struct plan *p)
{
    uint32_t least = UINT32_MAX, most = 0;
    sys_set_priority(EQUAL, p->act == YIELD);
    once(p, 0); /* gets the others to where they should be */
    if (p->during) {
        /* The kernel looks at the clock after more than 50 instructions. So with 10 more each time, the timers have ended in the
         * same trap the last three times before they end too early. If they end later, a trap of their own follows. */
        uint32_t latest[3] = {0};
        bool too_early = false;
        for (uint32_t i = 0; i < 300 && !too_early; i++) {
            uint32_t took = once(p, i);
            too_early = shared.data.too_early || (int32_t)took < 0;
            if (!too_early)
                latest[i % 3] = took;
        }
        for (int i = 0; i < 3; i++)
            most = latest[i] > most ? latest[i] : most;
        print("%u: %s\n", most, p->what);
        return too_early && most <= p->limit;
    }
    for (uint32_t i = 0; i < 100; i++) {
        uint32_t took = once(p, i);
        least = took < least ? took : least;
        most = took > most ? took : most;
    }
    print("%u to %u: %s\n", least, most, p->what);
    return most <= p->limit;
}

static void run_low(uint32_t restarts)
{
    (void)restarts;
    bool good = true;
    for (uint32_t i = 0; i < sizeof plans / sizeof *plans; i++)
        good &= measure(&plans[i]);
    expect(good, "none of them takes longer than it may");
    finish(0);
}

#define ONE_OF_THE_CROWD(n)                                                                                            \
    ESC_MEMORY(crowd_##n, 512, struct {});                                                                             \
    static void run_crowd_##n(uint32_t restarts)                                                                       \
    {                                                                                                                  \
        (void)restarts;                                                                                                \
        run_crowd(CROWD + n);                                                                                          \
    }
ONE_OF_THE_CROWD(0)
ONE_OF_THE_CROWD(1)
ONE_OF_THE_CROWD(2)
ONE_OF_THE_CROWD(3)
ONE_OF_THE_CROWD(4)
ONE_OF_THE_CROWD(5)
ONE_OF_THE_CROWD(6)
ONE_OF_THE_CROWD(7)
ONE_OF_THE_CROWD(8)
ONE_OF_THE_CROWD(9)
ONE_OF_THE_CROWD(10)
ONE_OF_THE_CROWD(11)

#define TASK(function, name, urgency)                                                                                  \
    .entry = function, .memory = ESC_REGION(name), .stack = sizeof name.stack, .shared = ESC_REGION(shared),           \
    .device = FINISHER, .locks = UINT32_MAX, .semaphores = UINT32_MAX, .manages = UINT32_MAX, .priority = urgency
#define CROWD_TASK(n) [CROWD + n] = {TASK(run_crowd_##n, crowd_##n, 3 + n)}

const struct esc_config esc_config = {
    .task = {
        [LOW] = {TASK(run_low, low, 1)},
        [EQUAL] = {TASK(run_equal, equal, 0)},
        [FAULTY] = {TASK(run_victim, faulty, 0), .notify = ESC_BIT(TOLD), .dormant = true},
        [RESTARTED] = {TASK(run_victim, restarted, 1), .restarts = 255, .dormant = true},
        CROWD_TASK(0), CROWD_TASK(1), CROWD_TASK(2), CROWD_TASK(3), CROWD_TASK(4), CROWD_TASK(5),
        CROWD_TASK(6), CROWD_TASK(7), CROWD_TASK(8), CROWD_TASK(9), CROWD_TASK(10), CROWD_TASK(11),
    },
    .semaphore = {
        [TOLD] = {.limit = 1},
        {.limit = 1}, {.limit = 1}, {.limit = 1}, {.limit = 1}, {.limit = 1}, {.limit = 1},
        {.limit = 1}, {.limit = 1}, {.limit = 1}, {.limit = 1}, {.limit = 1}, {.limit = 1},
    },
};
