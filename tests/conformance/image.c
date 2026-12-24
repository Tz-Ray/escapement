/* The machine's side of the comparison: tasks that do what the script says.
 *
 * All tasks run the same loop. Whoever runs looks up the next event. If it is a call, the task makes it, in user mode, with
 * an ecall, through the same port as any application. If it is an event from outside, it causes the interrupt for it and
 * waits until it has happened. script_clock.c does the kernel's side.
 */

#include "../../user/config.h"
#include "../../user/task.h"
#include "interrupt.h"
#include "outside.h"

_Static_assert(sizeof(struct script) <= SCRIPT_SIZE, "the script is too long for its region");

static volatile struct script *const script = (volatile struct script *)SCRIPT_AT;

static void act(uint32_t me)
{
    for (;;) {
        uint32_t next = script->next;
        uint32_t kind = script->event[next].kind, object = script->event[next].object, value = script->event[next].value;
        uint32_t timeout = script->event[next].timeout == 255 ? ESC_FOREVER : script->event[next].timeout;
        struct sys_reply reply = {0, 0};
        switch (kind) {
        case LOCK: reply = sys_call(ESC_CALL_LOCK, object, timeout, 0); break;
        case UNLOCK: reply = sys_call(ESC_CALL_UNLOCK, object, 0, 0); break;
        case TAKE: reply = sys_call(ESC_CALL_TAKE, object, timeout, 0); break;
        case SEND: reply = sys_call(ESC_CALL_SEND, object, value, timeout); break;
        case RECEIVE: reply = sys_call(ESC_CALL_RECEIVE, object, timeout, 0); break;
        case SLEEP: reply = sys_call(ESC_CALL_SLEEP, timeout, 0, 0); break;
        case YIELD: reply = sys_call(ESC_CALL_YIELD, 0, 0, 0); break;
        case SET_PRIORITY: reply = sys_call(ESC_CALL_SET_PRIORITY, object, value, 0); break;
        case EXIT: sys_exit();
        default:
            interrupt_for(kind);
            while (script->next == next)
                ;
            continue;
        }
        script->answers = answered(script->answers, me, (uint32_t)reply.result, (uint32_t)reply.message);
    }
}

#define ACTOR(n)                                                                                                      \
    ESC_MEMORY(memory_##n, 512, struct {});                                                                           \
    static void act_##n(uint32_t restarts)                                                                            \
    {                                                                                                                 \
        (void)restarts;                                                                                               \
        act(n);                                                                                                       \
    }

#define TASK(n)                                                                                                       \
    {                                                                                                                 \
        .entry = act_##n, .memory = ESC_REGION(memory_##n), .stack = sizeof memory_##n.stack,                         \
        .shared = {SCRIPT_AT, SCRIPT_SIZE}, .device = {VIRT_CLINT, 0x8000},                                           \
        .locks = UINT32_MAX, .semaphores = UINT32_MAX, .queues = UINT32_MAX, .manages = UINT32_MAX, .dormant = true         \
    }

ACTOR(0)
ACTOR(1)
ACTOR(2)
ACTOR(3)
ACTOR(4)
ACTOR(5)

const struct esc_config esc_config = {
    .task = {TASK(0), TASK(1), TASK(2), TASK(3), TASK(4), TASK(5)},
    .software_interrupt = outside,
};
