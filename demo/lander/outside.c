/* What happens to the lander from outside, with the kernel's rights: radiation, a watchdog, and reports for the reader.
 *
 * Radiation flips one bit at a time, anywhere in the memory of the tasks, on the board they share, or in the registers of a
 * task that is not running at that moment. It does not reach the kernel's own memory, which stands for memory that corrects
 * its errors, and not the world.
 *
 * Output, all numbers whole, positions and so on with 16 bits after the point:
 *   R,ms,x,y,vx,vy,tilt,thrust,turn,hits,faults of 6 tasks,times stuck of 6 tasks
 *   E,outcome,ms,x,vx,vy,tilt,hits,faults,times stuck,records not believed,restarts by the watchdog
 *   T,rounds and longest response in microseconds, for each of the 7 tasks
 */
#include "flight.h"

#include "../../port/riscv/port.h"
#include "../../port/riscv/virt.h"

static uint32_t dice, hits, last_alive, watchdog;

static void put_number(int32_t n)
{
    char text[11];
    int length = 0;
    uint32_t rest = n < 0 ? -(uint32_t)n : (uint32_t)n;
    do
        text[length++] = (char)('0' + rest % 10);
    while ((rest /= 10) != 0);
    virt_put(',');
    if (n < 0)
        virt_put('-');
    while (length > 0)
        virt_put(text[--length]);
}

static uint32_t below(uint32_t limit)
{
    return (uint32_t)((uint64_t)random_bits(&dice) * limit >> 32);
}

static void hit(void)
{
    enum { VICTIMS = TASKS - 1 }; /* all but the world */
    uint32_t bytes = sizeof board + VICTIMS * sizeof esc_context[0];
    for (int t = WORLD + 1; t < TASKS; t++)
        bytes += (uint32_t)esc_config.task[t].memory.size;
    uint32_t at = below(bytes);
    unsigned char *victim;
    if (at < sizeof board) {
        victim = board.all + at;
    } else if ((at -= sizeof board) < VICTIMS * sizeof esc_context[0]) {
        victim = (unsigned char *)&esc_context[WORLD + 1] + at;
    } else {
        at -= VICTIMS * sizeof esc_context[0];
        int t = WORLD + 1;
        for (; at >= esc_config.task[t].memory.size; t++)
            at -= (uint32_t)esc_config.task[t].memory.size;
        victim = (unsigned char *)esc_config.task[t].memory.base + at;
    }
    *victim ^= (unsigned char)(1u << below(8));
    hits++;
}

/* Every computer that flies has one: a circuit that starts the supervisor again if it does not hear from it. */
static void watch(void)
{
    const struct instruments *i = &outside.instruments;
    if (i->alive == last_alive && (i->order.options & RESTARTS)) {
        watchdog++;
        esc_stop(&esc_state, SUPERVISOR);
        esc_begin(SUPERVISOR, esc_config.task[SUPERVISOR].priority);
    }
    last_alive = i->alive;
}

static fix rounded(int64_t x)
{
    return (fix)(x >> 16);
}

static void report(void)
{
    const struct instruments *i = &outside.instruments;
    const struct craft *c = &outside.craft;
    virt_put('R');
    const int32_t numbers[] = {(int32_t)c->steps, rounded(c->x), rounded(c->y), rounded(c->vx), rounded(c->vy), rounded(c->tilt), c->thrust, c->turn, (int32_t)hits};
    for (unsigned n = 0; n < sizeof numbers / sizeof *numbers; n++)
        put_number(numbers[n]);
    for (int t = SUPERVISOR; t < TASKS; t++)
        put_number((int32_t)i->faults[t]);
    for (int t = SUPERVISOR; t < TASKS; t++)
        put_number((int32_t)i->stuck[t]);
    virt_put('\n');
}

static void end(void)
{
    const struct instruments *i = &outside.instruments;
    const struct craft *c = &outside.craft;
    uint32_t faults = 0, stuck = 0;
    for (int t = SUPERVISOR; t < TASKS; t++) {
        faults += i->faults[t];
        stuck += i->stuck[t];
    }
    virt_put('E');
    const int32_t numbers[] = {(int32_t)c->outcome, (int32_t)c->steps, rounded(c->x), rounded(c->vx), rounded(c->vy), rounded(c->tilt),
                               (int32_t)hits, (int32_t)faults, (int32_t)stuck, (int32_t)outside.bus.doubts, (int32_t)watchdog};
    for (unsigned n = 0; n < sizeof numbers / sizeof *numbers; n++)
        put_number(numbers[n]);
    virt_put('\n');
    virt_put('T');
    for (int t = WORLD; t < TASKS; t++) {
        const struct timing *timing = t == SUPERVISOR ? &i->watch : &outside.bus.timing[t];
        put_number((int32_t)timing->rounds);
        put_number((int32_t)timing->longest);
    }
    virt_put('\n');
    virt_exit(0);
}

void answer(void);
void answer(void)
{
    *(volatile uint32_t *)VIRT_CLINT = 0;
    struct instruments *i = &outside.instruments;
    uint32_t request = i->request;
    if (request & BEGIN) {
        i->order = *(const struct order *)ORDER_AT;
        dice = i->order.seed * UINT32_C(3266489917) | 1;
    }
    if (request & WATCH)
        watch();
    if (request & HIT)
        hit();
    if (request & REPORT)
        report();
    if (request & END)
        end();
    i->request = 0;
}
