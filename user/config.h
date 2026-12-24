/* How an application is put together. There is one `const struct esc_config esc_config`, and nothing in it changes while the
 * machine runs. The kernel checks it at the start and refuses to run if a task would get access to the kernel's memory or to
 * another task's.
 */
#ifndef ESC_CONFIG_H
#define ESC_CONFIG_H

#include "../kernel/escapement.h"

#define ESC_BIT(n) (UINT32_C(1) << (n))

/* Declares the memory of a task: a power of two of at least 256 bytes, all zero whenever the task starts. The type given last
 * is that of its data, name.data. The stack is below it, so if it grows too long it leaves the memory, which is noticed, and
 * does not run into the data. */
#define ESC_MEMORY(name, bytes, ...)                                                             \
    static union {                                                                               \
        struct {                                                                                 \
            _Alignas(16) unsigned char stack[(bytes) - (sizeof(__VA_ARGS__) + 15) / 16 * 16];    \
            __VA_ARGS__ data;                                                                    \
        };                                                                                       \
        unsigned char all[bytes];                                                                \
    } name __attribute__((aligned(bytes), section(".bss.memory." #name)))

/* The same for memory that several tasks may be given. It is zero when the machine starts, and only then. */
#define ESC_SHARED(name, bytes, ...)                                                             \
    static union {                                                                               \
        __VA_ARGS__ data;                                                                        \
        unsigned char all[bytes];                                                                \
    } name __attribute__((aligned(bytes), section(".bss.shared." #name)))

struct esc_region {
    uintptr_t base, size; /* size is a power of two, at least 8, and base a multiple of it; or both are 0 */
};

#define ESC_REGION(name) {(uintptr_t)(name).all, sizeof(name)}

struct esc_task_config {
    void (*entry)(uint32_t restarts); /* how often the task was started again after a fault */
    struct esc_region memory;         /* ESC_REGION() of an ESC_MEMORY() */
    uint32_t stack;                   /* sizeof its .stack */
    struct esc_region shared, device; /* it may also read and write these */
    uint32_t locks, semaphores, queues; /* the ones it may use, as ESC_BIT(a) | ESC_BIT(b) */
    uint32_t manages;                   /* tasks it may start, stop, change the priority of and ask about faults */
    uint32_t notify;                    /* semaphores given whenever it faults */
    uint8_t priority;
    uint8_t restarts; /* after so many faults it stays down */
    bool dormant;     /* is not started with the machine */
};

struct esc_interrupt_config {
    uint8_t source;    /* number at the interrupt controller; 0 if not used */
    uint8_t semaphore; /* given at each interrupt */
    uint8_t task;      /* the only one that may enable it */
};

#ifndef ESC_INTERRUPTS
#define ESC_INTERRUPTS 4
#endif

struct esc_config {
    struct esc_task_config task[ESC_TASKS]; /* without an entry: not used */
    struct {
        uint32_t count, limit;
    } semaphore[ESC_SEMAPHORES];
    uint8_t queue_length[ESC_QUEUES];
    struct esc_interrupt_config interrupt[ESC_INTERRUPTS];
    /* If there is one, it handles software interrupts, in the kernel and with its rights, and clears them. For events that a
     * semaphore cannot express. */
    void (*software_interrupt)(void);
};

extern const struct esc_config esc_config;

#endif
