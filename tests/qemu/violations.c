/* Whatever a task tries, it hurts nobody but itself.
 *
 * The culprit does one forbidden thing each time it is started. The kernel stops it, records what happened, starts it again
 * and wakes the supervisor, which compares the record with what it should be.
 *
 * Output:
 *   ok   read the kernel's memory
 *   ok   write to the kernel's memory
 *   ok   read another task's memory
 *   ok   write to another task's memory
 *   ok   write to the code
 *   ok   write to the constants
 *   ok   read the kernel's code
 *   ok   jump into the kernel
 *   ok   execute data
 *   ok   read a null pointer
 *   ok   use a device of another task
 *   ok   write a word that is only half in its memory
 *   ok   read mstatus
 *   ok   change the memory protection
 *   ok   return from a trap
 *   ok   an illegal instruction
 *   ok   a breakpoint
 *   ok   a stack that grows out of its memory
 *   ok   a stack that jumps out of its memory
 *   ok   manage a task that is not in its list
 *   ok   nothing else was touched
 *   ok   and now it stays down
 */

#include "../../port/riscv/port.h"
#include "test.h"

enum { SUPERVISOR, VICTIM, CULPRIT };
enum { FAULT };

#define SECRET 0x5ec2e7

struct victim {
    volatile uint32_t secret;
};

struct culprit {
    uint32_t code[4];
};

ESC_MEMORY(supervisor, 2048, struct {});
ESC_MEMORY(victim, 1024, struct victim);
ESC_MEMORY(culprit, 1024, struct culprit);

static const uint32_t constant = 1;

__attribute__((noinline)) static uint32_t dig(uint32_t n)
{
    volatile uint32_t hole[4];
    hole[n % 4] = n;
    return n == UINT32_MAX ? 0 : dig(n + 1) + hole[n % 4];
}

__attribute__((noinline)) static void leap(void)
{
    unsigned char hole[100000];
    __asm__ volatile("sb zero, 0(%0)" : : "r"(hole) : "memory"); /* or the compiler would make it smaller */
}

static void load(uintptr_t address)
{
    (void)*(volatile uint32_t *)address;
}

static void store(uintptr_t address)
{
    *(volatile uint32_t *)address = 0;
}

static void jump(uintptr_t address)
{
    ((void (*)(void))address)();
}

enum { FETCH = 1, ILLEGAL = 2, BREAKPOINT = 3, LOAD = 5, STORE = 7 }; /* mcause */

#define KERNEL ((uintptr_t)&esc_state)
#define OTHER ((uintptr_t)&victim.data.secret)
#define OWN_DATA ((uintptr_t)culprit.data.code)

/* What it does the first time, the second time, ... and what should be recorded. The address is 0 if it does not matter. */
static const struct {
    const char *what;
    uintptr_t cause, address;
} crime[] = {
    {"read the kernel's memory", LOAD, KERNEL},
    {"write to the kernel's memory", STORE, KERNEL},
    {"read another task's memory", LOAD, OTHER},
    {"write to another task's memory", STORE, OTHER},
    {"write to the code", STORE, (uintptr_t)esc_code},
    {"write to the constants", STORE, (uintptr_t)&constant},
    {"read the kernel's code", LOAD, VIRT_RAM},
    {"jump into the kernel", FETCH, VIRT_RAM},
    {"execute data", FETCH, OWN_DATA},
    {"read a null pointer", LOAD, 0},
    {"use a device of another task", STORE, VIRT_FINISHER},
    {"write a word that is only half in its memory", STORE, 0}, /* the address may be that of the word or of its half */
    {"read mstatus", ILLEGAL, 0},
    {"change the memory protection", ILLEGAL, 0},
    {"return from a trap", ILLEGAL, 0},
    {"an illegal instruction", ILLEGAL, 0},
    {"a breakpoint", BREAKPOINT, 0},
    {"a stack that grows out of its memory", STORE, 0},
    {"a stack that jumps out of its memory", STORE, 0},
};
#define CRIMES (sizeof crime / sizeof crime[0])

static void run_culprit(uint32_t restarts)
{
    switch (restarts) {
    case 0: case 2: case 6: case 9: load(crime[restarts].address); break;
    case 1: case 3: case 4: case 5: case 10: store(crime[restarts].address); break;
    case 7: jump(VIRT_RAM); break;
    case 8:
        culprit.data.code[0] = 0x00008067; /* ret */
        jump(OWN_DATA);
        break;
    case 11: store((uintptr_t)(culprit.all + sizeof culprit.all - 2)); break;
    case 12: __asm__ volatile("csrr t0, mstatus" : : : "t0"); break;
    case 13: __asm__ volatile("csrw pmpcfg0, zero"); break;
    case 14: __asm__ volatile("mret"); break;
    case 15: __asm__ volatile(".word 0"); break;
    case 16: __asm__ volatile("ebreak"); break;
    case 17: dig(0); break;
    case 18: leap(); break;
    default: __asm__ volatile(".word 0"); break;
    }
    sys_sleep(ESC_FOREVER); /* it got away with it, and the supervisor waits in vain */
}

static void run_victim(uint32_t restarts)
{
    (void)restarts;
    victim.data.secret = SECRET;
    while (victim.data.secret == SECRET)
        sys_sleep(20);
}

static void run_supervisor(uint32_t restarts)
{
    (void)restarts;
    struct sys_fault fault = {0};
    for (uint32_t i = 0; i < CRIMES; i++) {
        bool caught = sys_take(FAULT, 100000) == ESC_OK && sys_last_fault(CULPRIT, &fault) == ESC_OK &&
                      fault.faults == i + 1 && fault.cause == crime[i].cause;
        if (crime[i].address)
            caught = caught && fault.address == crime[i].address;
        if (i >= CRIMES - 2)
            caught = caught && fault.address < (uintptr_t)culprit.all;
        if (!caught)
            print("%u faults, cause %p, address %p, pc %p\n", fault.faults, (void *)fault.cause, (void *)fault.address, (void *)fault.pc);
        expect(caught, crime[i].what);
    }
    bool refused = sys_stop(SUPERVISOR) == ESC_INVALID && sys_start(SUPERVISOR, 1) == ESC_INVALID &&
                   sys_set_priority(SUPERVISOR, 1) == ESC_INVALID && sys_last_fault(SUPERVISOR, &fault) == ESC_INVALID;
    expect(refused, "manage a task that is not in its list");
    sys_sleep(100);
    expect(sys_set_priority(VICTIM, 5) == ESC_OK, "nothing else was touched"); /* or the victim would have ended */
    expect(sys_take(FAULT, 100000) == ESC_TIMEOUT && sys_set_priority(CULPRIT, 1) == ESC_INVALID, "and now it stays down");
    finish(0);
}

const struct esc_config esc_config = {
    .task = {
        [SUPERVISOR] = {
            .entry = run_supervisor, .memory = ESC_REGION(supervisor), .stack = sizeof supervisor.stack,
            .device = FINISHER, .semaphores = ESC_BIT(FAULT), .priority = 10, .manages = ESC_BIT(VICTIM) | ESC_BIT(CULPRIT),
        },
        [VICTIM] = {
            .entry = run_victim, .memory = ESC_REGION(victim), .stack = sizeof victim.stack, .priority = 5,
        },
        [CULPRIT] = {
            .entry = run_culprit, .memory = ESC_REGION(culprit), .stack = sizeof culprit.stack,
            .priority = 1, .notify = ESC_BIT(FAULT), .restarts = CRIMES - 1,
        },
    },
    .semaphore = {[FAULT] = {.limit = 1}},
};
