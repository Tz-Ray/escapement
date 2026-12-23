/* The kernel's side of the comparison. It takes the place of port/riscv/clock.c, so time comes from the script.
 *
 * The port reads the clock at the beginning of every trap and sets the alarm at the end, when all its work on the kernel's
 * structure is done. In this image every trap is one event. So setting the alarm is the moment to report the state and to
 * see what comes next. Nothing else in the port is different from any other image.
 */

#include "../../port/riscv/clock.h"

#include "../../port/riscv/port.h"
#include "interrupt.h"
#include "outside.h"

static struct script *const script = (struct script *)SCRIPT_AT;
static uint64_t now;
static bool begun;

static void put_hex(uint32_t n, int digits)
{
    while (digits--)
        virt_put("0123456789abcdef"[n >> 4 * digits & 15]);
}

static void report(void)
{
    put_hex(digest(DIGEST_START, &esc_state, sizeof esc_state), 8);
    virt_put(' ');
    put_hex(script->answers, 8);
    virt_put('\n');
    if (script->show == 0 || script->next != script->show)
        return;
    for (uint32_t i = 0; i < sizeof esc_state; i++)
        put_hex(((const unsigned char *)&esc_state)[i], 2);
    virt_put('\n');
}

uint64_t clock_read(void)
{
    return now;
}

void clock_alarm(uint64_t when)
{
    (void)when;
    no_interrupt();
    if (begun) {
        script->next++;
    } else {
        begun = true;
        script->answers = DIGEST_START;
        for (uint32_t s = 0; s < ESC_SEMAPHORES; s++)
            esc_semaphore_init(&esc_state, s, 0, script->limit);
        for (uint32_t q = 0; q < ESC_QUEUES; q++)
            esc_queue_init(&esc_state, q, script->length);
    }
    report();
    if (script->next == script->events)
        virt_exit(0);
    uint32_t kind = script->event[script->next].kind;
    if (kind == TICK)
        now += CLOCK_COUNTS_PER_TICK; /* seen when the interrupt comes */
    if (esc_state.running != ESC_NONE)
        return; /* that task goes on with the script */
    if (kind < GIVE)
        esc_panic("the script wants a call, but no task runs");
    interrupt_for(kind);
}

void outside(void)
{
    struct script_event e = script->event[script->next];
    enum esc_result result = ESC_INVALID;
    switch (e.kind) {
    case GIVE: result = esc_give(&esc_state, e.object); break;
    case START: result = esc_begin(e.object, e.value); break;
    case STOP: result = esc_stop(&esc_state, e.object); break;
    default: break;
    }
    script->answers = answered(script->answers, 255, result, 0);
}
