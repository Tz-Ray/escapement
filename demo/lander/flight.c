/* The software of the lander, and the world it flies in, as tasks. */
#include "flight.h"

#include "../../port/riscv/virt.h"
#include "../../user/task.h"

union outside outside __attribute__((aligned(512), section(".bss.shared.outside")));
union board_memory board __attribute__((aligned(256), section(".bss.shared.board")));

_Static_assert(sizeof outside == 512 && sizeof board == 256 && sizeof(struct bus) <= 128 && sizeof(struct instruments) <= 128,
               "a region has to be a power of two");

/* The end of a round ------------------------------------------------------------------------------------------------------- */

/* Makes a system call in which the task waits, and then begins again: with its memory cleared, a new stack and no register that
 * still matters. A bit that was flipped in them while the task slept is gone. Nothing after the ecall depends on a register or
 * on memory, except the one that says where to go on. */
#define CALL_AND_RENEW(name, number, a, b, c)                                                                            \
    do {                                                                                                                 \
        register uintptr_t a0 __asm__("a0") = (a);                                                                       \
        register uintptr_t a1 __asm__("a1") = (b);                                                                       \
        register uintptr_t a2 __asm__("a2") = (c);                                                                       \
        register uintptr_t a7 __asm__("a7") = (number);                                                                  \
        __asm__ volatile("ecall\n la a0, %4\n la sp, %5\n la a1, %6\n la a2, %7\n li a3, 0\n j esc_task_begin"            \
                         : : "r"(a0), "r"(a1), "r"(a2), "r"(a7), "i"(name.all), "i"(name.all + sizeof name.stack),        \
                         "i"(name.all + sizeof name), "i"(run_##name) : "memory");                                       \
        __builtin_unreachable();                                                                                         \
    } while (0)

/* Rounds begin at multiples of their period, whenever a task was started. So every now and then all of them want to run at
 * once, which is the worst that can happen. */
static uint32_t phase(uint32_t options, uint32_t me)
{
    static const uint16_t apart[TASKS] = {[SUPERVISOR] = 100, [ATTITUDE] = 200, [ESTIMATOR] = 300, [GUIDANCE] = 400, [TELEMETRY] = 500, [SCIENCE] = 600};
    return options & SPREAD ? apart[me] : 0;
}

static uint32_t next_release(uint32_t period)
{
    uint32_t now = (uint32_t)sys_clock();
    return now - now % period + period;
}

static void note(struct timing *timing, uint32_t took)
{
    if (timing->rounds++ != 0 && took > timing->longest) /* the first round did not begin at a release */
        timing->longest = took;
}

/* Returns when the next one begins. */
static uint32_t finish_round(uint32_t options, struct timing *timing, uint32_t me, uint32_t period)
{
    uint32_t now = (uint32_t)sys_clock(), took = (now + period - phase(options, me)) % period;
    board.data.task[me].beat++;
    note(timing, took);
    return now - took + period;
}

#define END_ROUND(name, me, period)                                                                                      \
    do {                                                                                                                 \
        uint32_t next = finish_round(outside.bus.options, &outside.bus.timing[me], me, period);                          \
        if (outside.bus.options & RENEWALS)                                                                              \
            CALL_AND_RENEW(name, ESC_CALL_SLEEP_UNTIL, next, 0, 0);                                                      \
        sys_sleep_until(next);                                                                                           \
    } while (0)

/* The world: highest priority, because it does not wait for the computer. Not a part of the lander. ------------------- */

ESC_MEMORY(world, 1024, struct { uint32_t random; });

static void ask(uint32_t request)
{
    volatile uint32_t *answer = &outside.instruments.request;
    *answer = request;
    *(volatile uint32_t *)VIRT_CLINT = 1; /* a software interrupt, for outside.c */
    while (*answer != 0)
        ;
}

static void run_world(uint32_t restarts)
{
    (void)restarts;
    struct craft *craft = &outside.craft;
    ask(BEGIN);
    const struct order order = outside.instruments.order;
    outside.bus.options = order.options;
    craft_begin(craft, order.seed);
    world.data.random = order.seed * UINT32_C(2246822519) | 1;
    /* Time begins after all this, or the first rounds would be late. */
    uint64_t release = next_release(STEP_US);
    uint32_t until_hit = order.gap;
    sys_sleep_until(release);
    for (;;) {
        craft_step(craft, &outside.bus.actuators, &outside.bus.sensors);
        if (craft->outcome != FLYING)
            ask(REPORT | END);
        if (craft->steps % 50 == 0)
            ask(craft->steps % 100 == 0 && !(order.options & NO_REPORTS) ? WATCH | REPORT : WATCH);
        note(&outside.bus.timing[WORLD], (uint32_t)(sys_clock() - release));
        release += STEP_US;
        if (order.gap != 0) {
            /* Hits come at random: the time to the next one is spread evenly between 0 and twice the mean. */
            while (until_hit < STEP_US) {
                sys_sleep_until(release - STEP_US + until_hit);
                ask(HIT);
                uint32_t part = random_bits(&world.data.random) >> 16;
                until_hit += (uint32_t)((uint64_t)part * 2 * order.gap >> 16) + 1;
            }
            until_hit -= STEP_US;
        }
        sys_sleep_until(release);
    }
}

/* The supervisor starts tasks again that have failed or got stuck. ---------------------------------------------------- */

ESC_MEMORY(supervisor, 1024, struct {});

#define WATCH_US 10000
/* Rounds of the watch without a sign of life until a task counts as stuck: a few of its own */
static const uint8_t patience[TASKS] = {[ATTITUDE] = 2, [ESTIMATOR] = 3, [GUIDANCE] = 12, [SCIENCE] = 60, [TELEMETRY] = 60};

static void look_after(uint32_t t, bool new_round)
{
    bool help = outside.instruments.order.options & RESTARTS;
    struct sys_fault fault;
    if (sys_last_fault(t, &fault) != ESC_OK)
        return;
    if (fault.faults != board.data.task[t].faults) {
        board.data.task[t].faults = fault.faults;
        board.data.task[t].still = 0;
        outside.instruments.faults[t] = fault.faults;
        if (help)
            sys_start(t, esc_config.task[t].priority);
    } else if (new_round && board.data.task[t].beat != board.data.task[t].seen) {
        board.data.task[t].seen = board.data.task[t].beat;
        board.data.task[t].still = 0;
    } else if (new_round && help && ++board.data.task[t].still > patience[t]) {
        board.data.task[t].still = 0;
        outside.instruments.stuck[t]++;
        sys_stop(t); /* its locks go to whoever waits for them; ESC_INVALID if it had ended by itself */
        sys_start(t, esc_config.task[t].priority);
    }
}

static void run_supervisor(uint32_t restarts)
{
    if (restarts != 0) /* the kernel has just started it again itself, because it failed */
        outside.instruments.faults[SUPERVISOR]++;
    for (;;) {
        outside.instruments.alive++;
        uint32_t round = (uint32_t)sys_clock() / WATCH_US;
        for (uint32_t t = ATTITUDE; t < TASKS; t++)
            look_after(t, round != board.data.watched);
        board.data.watched = round;
        /* Until the next round, or until a task fails */
        uint32_t next = finish_round(outside.instruments.order.options, &outside.instruments.watch, SUPERVISOR, WATCH_US);
        uint32_t left = next - (uint32_t)sys_clock();
        left = left - 1 < WATCH_US ? left : 1;
        if (outside.instruments.order.options & RENEWALS)
            CALL_AND_RENEW(supervisor, ESC_CALL_TAKE, FAULT, left, 0);
        sys_take(FAULT, left);
    }
}

/* Records ----------------------------------------------------------------------------------------------------------------- */

/* Nobody waits for ever. No task takes a second lock, so "deadlock" means that it still has this one, from a round in which it
 * was hit. If the last owner died, the sums tell what is still good. */
static bool enter(uint32_t lock)
{
    enum esc_result got = sys_lock(lock, 5000);
    return got == ESC_OK || got == ESC_OWNER_DIED || got == ESC_DEADLOCK;
}

static uint32_t sum_of(const uint32_t *word, uint32_t words)
{
    uint32_t sum = 0x1badcafe;
    for (uint32_t i = 0; i < words; i++)
        sum = (sum << 5 | sum >> 27) ^ word[i] * UINT32_C(2654435761);
    return sum;
}

/* `record` is laid out as in struct board. */
static bool read_record(uint32_t lock, const uint32_t *record, uint32_t *to, uint32_t words)
{
    if (!enter(lock))
        return false;
    bool good = false;
    for (uint32_t i = 0; i < 2 && !good; i++) {
        const uint32_t *place = record + 1 + ((record[0] ^ i) & 1) * (words + 1);
        for (uint32_t w = 0; w < words; w++)
            to[w] = place[w];
        good = sum_of(to, words) == place[words];
        outside.bus.doubts += !good;
    }
    sys_unlock(lock);
    return good;
}

static void write_record(uint32_t lock, uint32_t *record, const uint32_t *from, uint32_t words)
{
    if (!enter(lock))
        return;
    uint32_t older = (record[0] ^ 1) & 1, *place = record + 1 + older * (words + 1);
    for (uint32_t w = 0; w < words; w++)
        place[w] = from[w];
    place[words] = sum_of(from, words);
    record[0] = older;
    sys_unlock(lock);
}

#define WORDS(x) (sizeof(x) / 4)
_Static_assert(sizeof(struct state_record) == 4 * (1 + 2 * (WORDS(struct state) + 1)), "no gaps");
_Static_assert(sizeof(struct command_record) == 4 * (1 + 2 * (WORDS(struct command) + 1)), "no gaps");

static bool read_state(struct state *state)
{
    return read_record(STATE, (const uint32_t *)&board.data.state, (uint32_t *)state, WORDS(*state));
}

/* The lander -------------------------------------------------------------------------------------------------------------- */

ESC_MEMORY(estimator, 1024, struct {});

static void run_estimator(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        struct state state;
        if (!read_state(&state))
            state = (struct state){0};
        struct sensors sensors = outside.bus.sensors;
        estimate(&state, &sensors, (uint32_t)sys_clock());
        write_record(STATE, (uint32_t *)&board.data.state, (const uint32_t *)&state, WORDS(state));
        END_ROUND(estimator, ESTIMATOR, 10000);
    }
}

/* Either formulas decide, or a neural network. Its weights are in the memory of the task, where radiation reaches them, for as
 * long as the task runs: with renewals, for one round. */
#ifdef BRAIN
#include "brain.h"
ESC_MEMORY(guidance, 1024, struct brain);
#define REMEMBER() (guidance.data = learned)
#define GUIDE(command, state) decide(command, state, &guidance.data)
#else
ESC_MEMORY(guidance, 1024, struct {});
#define REMEMBER() ((void)0)
#define GUIDE(command, state) guide(command, state)
#endif

static void run_guidance(uint32_t restarts)
{
    (void)restarts;
    REMEMBER();
    for (;;) {
        struct state state;
        if (read_state(&state) && state.place_count != 0) {
            struct command command;
            GUIDE(&command, &state);
            write_record(COMMAND, (uint32_t *)&board.data.command, (const uint32_t *)&command, WORDS(command));
        }
        END_ROUND(guidance, GUIDANCE, 40000);
    }
}

ESC_MEMORY(attitude, 1024, struct {});

static void run_attitude(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        struct command command;
        if (!read_record(COMMAND, (const uint32_t *)&board.data.command, (uint32_t *)&command, WORDS(command)))
            command = (struct command){GRAVITY, 0}; /* upright, and no faster */
        struct sensors sensors = outside.bus.sensors;
        struct actuators actuators;
        steer(&actuators, &command, &sensors);
        outside.bus.actuators = actuators;
        END_ROUND(attitude, ATTITUDE, 5000);
    }
}

/* Less urgent than flying, but it takes long and is more urgent than telemetry. This is what made the difference on Mars
 * Pathfinder: while it runs, telemetry cannot give back the lock on the state, unless it inherits the estimator's priority. */
ESC_MEMORY(science, 1024, struct { uint32_t rock[64]; });

static void run_science(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        uint32_t *rock = science.data.rock, map = board.data.map;
        for (uint32_t i = 0; i < 64; i++)
            rock[i] = i * i + map;
        for (uint32_t pass = 0; pass < 160; pass++)
            for (uint32_t i = 0; i < 64; i++)
                map = (map << 3 | map >> 29) + (rock[i] ^= rock[(i + pass) & 63] >> 3);
        board.data.map = map;
        END_ROUND(science, SCIENCE, 100000);
    }
}

ESC_MEMORY(telemetry, 1024, struct { uint32_t packet[16]; });

static void run_telemetry(uint32_t restarts)
{
    (void)restarts;
    for (;;) {
        /* Holds the lock for far longer than it should, as such tasks do. */
        if (enter(STATE)) {
            for (uint32_t i = 0; i < 16; i++)
                telemetry.data.packet[i] = sum_of((const uint32_t *)&board.data.state, WORDS(board.data.state)) + i;
            sys_unlock(STATE);
        }
        END_ROUND(telemetry, TELEMETRY, 100000);
    }
}

/* Everything a task may touch. Nobody but the world reaches the craft itself. */
#define MEMORY(name) .entry = run_##name, .memory = ESC_REGION(name), .stack = sizeof name.stack
#define BOARD {(uintptr_t)&board, sizeof board}
#define BUS {(uintptr_t)&outside.bus, 128}
#define INSTRUMENTS {(uintptr_t)&outside.instruments, 128}
#define LANDER(name) MEMORY(name), .shared = BOARD, .device = BUS, .locks = ESC_BIT(STATE) | ESC_BIT(COMMAND), .notify = ESC_BIT(FAULT)

/* Not the world, or a flipped bit in the number of a task could stop time */
#define LOOKED_AFTER (ESC_BIT(ATTITUDE) | ESC_BIT(ESTIMATOR) | ESC_BIT(GUIDANCE) | ESC_BIT(SCIENCE) | ESC_BIT(TELEMETRY))

void answer(void); /* outside.c */

const struct esc_config esc_config = {
    .task = {
        [WORLD] = {MEMORY(world), .shared = {(uintptr_t)&outside, sizeof outside}, .device = {VIRT_CLINT, 8}, .priority = 15},
        [SUPERVISOR] = {MEMORY(supervisor), .shared = BOARD, .device = INSTRUMENTS,
                        .semaphores = ESC_BIT(FAULT), .manages = LOOKED_AFTER, .restarts = 255, .priority = 14},
        [ATTITUDE] = {LANDER(attitude), .priority = 10},
        [ESTIMATOR] = {LANDER(estimator), .priority = 9},
        [GUIDANCE] = {LANDER(guidance), .priority = 8},
        [SCIENCE] = {LANDER(science), .priority = 4},
        [TELEMETRY] = {LANDER(telemetry), .priority = 2},
    },
    .semaphore = {[FAULT] = {.limit = 1}},
    .software_interrupt = answer,
};
