/* Escapement: a small preemptive kernel for one processor.
 *
 * This is the part that decides: which task runs, who holds what, who waits for whom. It knows nothing about registers,
 * stacks, clocks or memory protection; that is in port/. Each function is one event. The port calls it with interrupts off,
 * from the trap the event caused, and then resumes k->running. So every event happens as a whole, and the model checker in
 * check/ can go through them all with this same source.
 *
 * Everything is in one structure without pointers, so a state can be copied, compared and stored.
 */
#ifndef ESCAPEMENT_H
#define ESCAPEMENT_H

#include <stdbool.h>
#include <stdint.h>

#ifndef ESC_TASKS
#define ESC_TASKS 16
#endif
#ifndef ESC_LOCKS
#define ESC_LOCKS 16
#endif
#ifndef ESC_SEMAPHORES
#define ESC_SEMAPHORES 16
#endif
#ifndef ESC_QUEUES
#define ESC_QUEUES 8
#endif
#ifndef ESC_QUEUE_LENGTH
#define ESC_QUEUE_LENGTH 8
#endif

/* 0 to 31; a higher number is more urgent. */
#ifndef ESC_PRIORITIES
#define ESC_PRIORITIES 32
#endif

/* No task, no lock. */
#define ESC_NONE 255

/* As a timeout: do not wait at all, or for as long as it takes. */
#define ESC_NOW 0u
#define ESC_FOREVER UINT32_MAX

enum esc_result {
    ESC_OK,
    ESC_WAIT,       /* the caller waits now; esc_collect() has the result once it runs again */
    ESC_TIMEOUT,    /* the time is over, or the call would have to wait but may not */
    ESC_OWNER_DIED, /* the lock is yours, but its last owner was stopped while holding it: check what it protects */
    ESC_DEADLOCK,   /* waiting would never end: the owner waits, perhaps through others, for the caller */
    ESC_NOT_OWNER,
    ESC_FULL, /* the semaphore is at its limit */
    ESC_INVALID,
};

enum esc_state {
    ESC_DORMANT, /* not started, or stopped */
    ESC_READY,   /* the running task is ready too */
    ESC_SLEEPING,
    ESC_LOCKING,
    ESC_TAKING,
    ESC_SENDING,
    ESC_RECEIVING,
};

struct esc_task {
    uint32_t delay;   /* ticks until its timer ends, counted from the end of the timer before it */
    uint32_t message; /* what it sends or has received */
    uint8_t state;
    uint8_t base;           /* its own priority */
    uint8_t priority;       /* the one that counts: at least base, and that of everyone who waits for a lock it holds */
    uint8_t object;         /* what it waits for */
    uint8_t next, previous; /* neighbours in the ready list or a wait queue, in a ring */
    uint8_t later, earlier; /* neighbours in the list of timers */
    uint8_t held;           /* first of the locks it holds */
    uint8_t result;         /* of the call it waited in */
    bool timed, woken;      /* has a timer; has a result to collect */
};

struct esc_lock {
    uint8_t owner;
    uint8_t waiters; /* most urgent first, in the order they came if equal; so are all wait queues */
    uint8_t next;    /* next lock of the same owner */
    bool orphan;     /* an owner died with it, and nobody has released it since */
};

struct esc_semaphore {
    uint32_t count, limit;
    uint8_t waiters;
};

struct esc_queue {
    uint32_t message[ESC_QUEUE_LENGTH];
    uint8_t first, count, length;
    uint8_t senders, receivers;
};

struct esc_kernel {
    struct esc_task task[ESC_TASKS];
    struct esc_lock lock[ESC_LOCKS];
    struct esc_semaphore semaphore[ESC_SEMAPHORES];
    struct esc_queue queue[ESC_QUEUES];
    uint32_t ready; /* bit p is set if a task of priority p is ready */
    uint8_t ready_list[ESC_PRIORITIES];
    uint8_t timers;  /* the task whose timer ends first */
    uint8_t running; /* ESC_NONE if there is nothing to do */
};

void esc_init(struct esc_kernel *k);
/* Before the first task starts. */
enum esc_result esc_semaphore_init(struct esc_kernel *k, uint32_t semaphore, uint32_t count, uint32_t limit);
enum esc_result esc_queue_init(struct esc_kernel *k, uint32_t queue, uint32_t length);

/* From any task, or from an interrupt. */
enum esc_result esc_start(struct esc_kernel *k, uint32_t task, uint32_t priority);
enum esc_result esc_stop(struct esc_kernel *k, uint32_t task);
enum esc_result esc_set_priority(struct esc_kernel *k, uint32_t task, uint32_t priority);
enum esc_result esc_give(struct esc_kernel *k, uint32_t semaphore);
/* Lets time pass. Ticks is at most esc_until_timer(), or timers end late. */
void esc_advance(struct esc_kernel *k, uint32_t ticks);

/* From the running task only. */
enum esc_result esc_lock(struct esc_kernel *k, uint32_t lock, uint32_t timeout);
enum esc_result esc_unlock(struct esc_kernel *k, uint32_t lock);
enum esc_result esc_take(struct esc_kernel *k, uint32_t semaphore, uint32_t timeout);
enum esc_result esc_send(struct esc_kernel *k, uint32_t queue, uint32_t message, uint32_t timeout);
enum esc_result esc_receive(struct esc_kernel *k, uint32_t queue, uint32_t *message, uint32_t timeout);
enum esc_result esc_sleep(struct esc_kernel *k, uint32_t ticks);
void esc_yield(struct esc_kernel *k);

/* If the running task has just come back from waiting: hands over the result, once. */
bool esc_collect(struct esc_kernel *k, enum esc_result *result, uint32_t *message);
/* Ticks until the next timer ends, ESC_FOREVER if there is none. */
uint32_t esc_until_timer(const struct esc_kernel *k);

#endif
