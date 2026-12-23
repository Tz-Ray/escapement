#include "escapement.h"

/* Rings of tasks. A task is in at most one of them: the ready list of its priority, or the queue of what it waits for. */

static void ring_append(struct esc_kernel *k, uint8_t *head, uint8_t t)
{
    if (*head == ESC_NONE) {
        k->task[t].next = k->task[t].previous = t;
        *head = t;
        return;
    }
    uint8_t first = *head, last = k->task[first].previous;
    k->task[t].next = first;
    k->task[t].previous = last;
    k->task[last].next = t;
    k->task[first].previous = t;
}

static void ring_remove(struct esc_kernel *k, uint8_t *head, uint8_t t)
{
    uint8_t next = k->task[t].next, previous = k->task[t].previous;
    if (next == t) {
        *head = ESC_NONE;
    } else {
        k->task[previous].next = next;
        k->task[next].previous = previous;
        if (*head == t)
            *head = next;
    }
    k->task[t].next = k->task[t].previous = ESC_NONE;
}

/* Behind everyone at least as urgent. */
static void ring_insert_sorted(struct esc_kernel *k, uint8_t *head, uint8_t t)
{
    uint8_t first = *head, at = first;
    if (first != ESC_NONE) {
        do {
            if (k->task[at].priority < k->task[t].priority) {
                /* In front of `at` is the same as at the end of a ring that begins with `at`. */
                uint8_t begin = at;
                ring_append(k, &begin, t);
                if (at == first)
                    *head = t;
                return;
            }
            at = k->task[at].next;
        } while (at != first);
    }
    ring_append(k, head, t);
}

/* The ready list */

static void ready_insert(struct esc_kernel *k, uint8_t t, bool in_front)
{
    uint8_t p = k->task[t].priority;
    ring_append(k, &k->ready_list[p], t);
    if (in_front)
        k->ready_list[p] = t;
    k->ready |= UINT32_C(1) << p;
}

static void ready_remove(struct esc_kernel *k, uint8_t t)
{
    uint8_t p = k->task[t].priority;
    ring_remove(k, &k->ready_list[p], t);
    if (k->ready_list[p] == ESC_NONE)
        k->ready &= ~(UINT32_C(1) << p);
}

/* A preempted task stays at the front of its list, so it is the first of its priority to run again. */
static void reschedule(struct esc_kernel *k)
{
    k->running = k->ready ? k->ready_list[31 - __builtin_clz(k->ready)] : ESC_NONE;
}

/* Timers: a list in the order in which they end, each with the time that remains after the one before it. */

static void timer_start(struct esc_kernel *k, uint8_t t, uint32_t ticks)
{
    uint8_t before = ESC_NONE, after = k->timers;
    while (after != ESC_NONE && k->task[after].delay <= ticks) {
        ticks -= k->task[after].delay;
        before = after;
        after = k->task[after].later;
    }
    struct esc_task *task = &k->task[t];
    task->timed = true;
    task->delay = ticks;
    task->earlier = before;
    task->later = after;
    if (before == ESC_NONE)
        k->timers = t;
    else
        k->task[before].later = t;
    if (after != ESC_NONE) {
        k->task[after].earlier = t;
        k->task[after].delay -= ticks;
    }
}

static void timer_stop(struct esc_kernel *k, uint8_t t)
{
    struct esc_task *task = &k->task[t];
    if (!task->timed)
        return;
    if (task->earlier == ESC_NONE)
        k->timers = task->later;
    else
        k->task[task->earlier].later = task->later;
    if (task->later != ESC_NONE) {
        k->task[task->later].earlier = task->earlier;
        k->task[task->later].delay += task->delay;
    }
    task->timed = false;
    task->delay = 0;
    task->earlier = task->later = ESC_NONE;
}

/* Waiting */

/* The queue a waiting task is in, or a null pointer if it only sleeps. */
static uint8_t *queue_of(struct esc_kernel *k, uint8_t t)
{
    uint8_t object = k->task[t].object;
    switch (k->task[t].state) {
    case ESC_LOCKING: return &k->lock[object].waiters;
    case ESC_TAKING: return &k->semaphore[object].waiters;
    case ESC_SENDING: return &k->queue[object].senders;
    case ESC_RECEIVING: return &k->queue[object].receivers;
    default: return 0;
    }
}

static void wait(struct esc_kernel *k, uint8_t t, enum esc_state state, uint8_t object, uint32_t timeout)
{
    ready_remove(k, t);
    k->task[t].state = (uint8_t)state;
    k->task[t].object = object;
    uint8_t *queue = queue_of(k, t);
    if (queue)
        ring_insert_sorted(k, queue, t);
    if (timeout != ESC_FOREVER)
        timer_start(k, t, timeout);
}

/* Takes a task out of the ready list or whatever it waits for. */
static void leave(struct esc_kernel *k, uint8_t t)
{
    if (k->task[t].state == ESC_READY) {
        ready_remove(k, t);
    } else {
        uint8_t *queue = queue_of(k, t);
        if (queue)
            ring_remove(k, queue, t);
        timer_stop(k, t);
    }
    k->task[t].object = ESC_NONE;
}

static void wake(struct esc_kernel *k, uint8_t t, enum esc_result result)
{
    leave(k, t);
    k->task[t].state = ESC_READY;
    k->task[t].result = (uint8_t)result;
    k->task[t].woken = true;
    ready_insert(k, t, false);
}

/* Priority inheritance */

/* What a task's priority should be, from scratch. Wait queues are sorted, so the first of each is enough. */
static uint8_t deserved(const struct esc_kernel *k, uint8_t t)
{
    uint8_t p = k->task[t].base;
    for (uint8_t l = k->task[t].held; l != ESC_NONE; l = k->lock[l].next) {
        uint8_t first = k->lock[l].waiters;
        if (first != ESC_NONE && k->task[first].priority > p)
            p = k->task[first].priority;
    }
    return p;
}

/* The only place that changes a priority. Whatever is sorted by it is put in order again. */
static void change_priority(struct esc_kernel *k, uint8_t t, uint8_t p, bool in_front)
{
    if (k->task[t].state == ESC_READY) {
        ready_remove(k, t);
        k->task[t].priority = p;
        ready_insert(k, t, in_front);
        return;
    }
    uint8_t *queue = queue_of(k, t);
    if (queue)
        ring_remove(k, queue, t);
    k->task[t].priority = p;
    if (queue)
        ring_insert_sorted(k, queue, t);
}

/* Call this for a task after anything it inherits from has changed. If its priority changes and it waits for a lock itself,
 * so may that of the lock's owner, and so on. Nobody waits in a circle, so this ends. A task whose priority changes by
 * inheritance goes to the front of its new ready list: it has not had its turn. */
static void settle(struct esc_kernel *k, uint8_t t)
{
    while (t != ESC_NONE) {
        uint8_t p = deserved(k, t);
        if (p == k->task[t].priority)
            return;
        change_priority(k, t, p, true);
        t = k->task[t].state == ESC_LOCKING ? k->lock[k->task[t].object].owner : ESC_NONE;
    }
}

/* Locks */

static void own(struct esc_kernel *k, uint8_t t, uint8_t l)
{
    k->lock[l].owner = t;
    k->lock[l].next = k->task[t].held;
    k->task[t].held = l;
}

static enum esc_result owned(const struct esc_kernel *k, uint8_t l)
{
    return k->lock[l].orphan ? ESC_OWNER_DIED : ESC_OK;
}

/* Takes a lock from its owner and gives it to the first waiter. The owner's priority is for the caller to settle. The new
 * owner's needs nothing: nobody behind it in the queue is more urgent. */
static void pass_on(struct esc_kernel *k, uint8_t l)
{
    uint8_t *link = &k->task[k->lock[l].owner].held;
    while (*link != l)
        link = &k->lock[*link].next;
    *link = k->lock[l].next;
    k->lock[l].next = k->lock[l].owner = ESC_NONE;

    uint8_t heir = k->lock[l].waiters;
    if (heir != ESC_NONE) {
        wake(k, heir, owned(k, l));
        own(k, heir, l);
    }
}

enum esc_result esc_lock(struct esc_kernel *k, uint32_t lock, uint32_t timeout)
{
    uint8_t me = k->running;
    if (me == ESC_NONE || lock >= ESC_LOCKS)
        return ESC_INVALID;
    uint8_t l = (uint8_t)lock, owner = k->lock[l].owner;
    if (owner == ESC_NONE) {
        own(k, me, l);
        return owned(k, l);
    }
    for (uint8_t t = owner;; t = k->lock[k->task[t].object].owner) {
        if (t == me)
            return ESC_DEADLOCK;
        if (k->task[t].state != ESC_LOCKING)
            break;
    }
    if (timeout == ESC_NOW)
        return ESC_TIMEOUT;
    wait(k, me, ESC_LOCKING, l, timeout);
    settle(k, owner);
    reschedule(k);
    return ESC_WAIT;
}

enum esc_result esc_unlock(struct esc_kernel *k, uint32_t lock)
{
    uint8_t me = k->running;
    if (me == ESC_NONE || lock >= ESC_LOCKS)
        return ESC_INVALID;
    if (k->lock[lock].owner != me)
        return ESC_NOT_OWNER;
    k->lock[lock].orphan = false;
    pass_on(k, (uint8_t)lock);
    settle(k, me);
    reschedule(k);
    return ESC_OK;
}

/* Semaphores */

enum esc_result esc_semaphore_init(struct esc_kernel *k, uint32_t semaphore, uint32_t count, uint32_t limit)
{
    if (semaphore >= ESC_SEMAPHORES || count > limit)
        return ESC_INVALID;
    k->semaphore[semaphore].count = count;
    k->semaphore[semaphore].limit = limit;
    return ESC_OK;
}

enum esc_result esc_take(struct esc_kernel *k, uint32_t semaphore, uint32_t timeout)
{
    uint8_t me = k->running;
    if (me == ESC_NONE || semaphore >= ESC_SEMAPHORES)
        return ESC_INVALID;
    if (k->semaphore[semaphore].count > 0) {
        k->semaphore[semaphore].count--;
        return ESC_OK;
    }
    if (timeout == ESC_NOW)
        return ESC_TIMEOUT;
    wait(k, me, ESC_TAKING, (uint8_t)semaphore, timeout);
    reschedule(k);
    return ESC_WAIT;
}

enum esc_result esc_give(struct esc_kernel *k, uint32_t semaphore)
{
    if (semaphore >= ESC_SEMAPHORES)
        return ESC_INVALID;
    struct esc_semaphore *s = &k->semaphore[semaphore];
    if (s->waiters != ESC_NONE) {
        wake(k, s->waiters, ESC_OK);
        reschedule(k);
        return ESC_OK;
    }
    if (s->count == s->limit)
        return ESC_FULL;
    s->count++;
    return ESC_OK;
}

/* Queues of messages. Someone who waits is served directly, so nobody waits while there is room or a message. */

enum esc_result esc_queue_init(struct esc_kernel *k, uint32_t queue, uint32_t length)
{
    if (queue >= ESC_QUEUES || length > ESC_QUEUE_LENGTH)
        return ESC_INVALID;
    k->queue[queue].length = (uint8_t)length;
    return ESC_OK;
}

static void put(struct esc_queue *q, uint32_t message)
{
    uint32_t at = q->first + q->count;
    q->message[at >= q->length ? at - q->length : at] = message;
    q->count++;
}

enum esc_result esc_send(struct esc_kernel *k, uint32_t queue, uint32_t message, uint32_t timeout)
{
    uint8_t me = k->running;
    if (me == ESC_NONE || queue >= ESC_QUEUES)
        return ESC_INVALID;
    struct esc_queue *q = &k->queue[queue];
    if (q->receivers != ESC_NONE) {
        k->task[q->receivers].message = message;
        wake(k, q->receivers, ESC_OK);
        reschedule(k);
        return ESC_OK;
    }
    if (q->count < q->length) {
        put(q, message);
        return ESC_OK;
    }
    if (timeout == ESC_NOW)
        return ESC_TIMEOUT;
    k->task[me].message = message;
    wait(k, me, ESC_SENDING, (uint8_t)queue, timeout);
    reschedule(k);
    return ESC_WAIT;
}

enum esc_result esc_receive(struct esc_kernel *k, uint32_t queue, uint32_t *message, uint32_t timeout)
{
    uint8_t me = k->running;
    if (me == ESC_NONE || queue >= ESC_QUEUES)
        return ESC_INVALID;
    struct esc_queue *q = &k->queue[queue];
    uint8_t sender = q->senders;
    if (q->count > 0) {
        *message = q->message[q->first];
        q->message[q->first] = 0;
        q->first = q->first + 1 == q->length ? 0 : q->first + 1;
        q->count--;
        if (sender != ESC_NONE)
            put(q, k->task[sender].message);
    } else if (sender != ESC_NONE) { /* a queue of length 0 hands messages from task to task */
        *message = k->task[sender].message;
    } else {
        if (timeout == ESC_NOW)
            return ESC_TIMEOUT;
        wait(k, me, ESC_RECEIVING, (uint8_t)queue, timeout);
        reschedule(k);
        return ESC_WAIT;
    }
    if (sender != ESC_NONE) {
        k->task[sender].message = 0;
        wake(k, sender, ESC_OK);
        reschedule(k);
    }
    return ESC_OK;
}

/* Tasks */

void esc_init(struct esc_kernel *k)
{
    unsigned char *byte = (unsigned char *)k; /* padding too, so that equal states have equal bytes */
    for (uint32_t i = 0; i < sizeof *k; i++)
        byte[i] = 0;
    for (int t = 0; t < ESC_TASKS; t++) {
        struct esc_task *task = &k->task[t];
        task->object = task->next = task->previous = task->later = task->earlier = task->held = ESC_NONE;
    }
    for (int l = 0; l < ESC_LOCKS; l++)
        k->lock[l].owner = k->lock[l].waiters = k->lock[l].next = ESC_NONE;
    for (int s = 0; s < ESC_SEMAPHORES; s++)
        k->semaphore[s].waiters = ESC_NONE;
    for (int q = 0; q < ESC_QUEUES; q++)
        k->queue[q].senders = k->queue[q].receivers = ESC_NONE;
    for (int p = 0; p < ESC_PRIORITIES; p++)
        k->ready_list[p] = ESC_NONE;
    k->timers = k->running = ESC_NONE;
}

enum esc_result esc_start(struct esc_kernel *k, uint32_t task, uint32_t priority)
{
    if (task >= ESC_TASKS || priority >= ESC_PRIORITIES || k->task[task].state != ESC_DORMANT)
        return ESC_INVALID;
    k->task[task].state = ESC_READY;
    k->task[task].base = k->task[task].priority = (uint8_t)priority;
    ready_insert(k, (uint8_t)task, false);
    reschedule(k);
    return ESC_OK;
}

/* Its locks go to those who wait for them, who are told. */
enum esc_result esc_stop(struct esc_kernel *k, uint32_t task)
{
    if (task >= ESC_TASKS || k->task[task].state == ESC_DORMANT)
        return ESC_INVALID;
    uint8_t t = (uint8_t)task;
    uint8_t owner = k->task[t].state == ESC_LOCKING ? k->lock[k->task[t].object].owner : ESC_NONE;
    leave(k, t);
    k->task[t].state = ESC_DORMANT;
    k->task[t].message = 0;
    k->task[t].result = 0;
    k->task[t].woken = false;
    settle(k, owner);
    while (k->task[t].held != ESC_NONE) {
        uint8_t l = k->task[t].held;
        k->lock[l].orphan = true;
        pass_on(k, l);
    }
    k->task[t].base = k->task[t].priority = 0;
    reschedule(k);
    return ESC_OK;
}

/* Takes effect at once, but never below what the task inherits. */
enum esc_result esc_set_priority(struct esc_kernel *k, uint32_t task, uint32_t priority)
{
    if (task >= ESC_TASKS || priority >= ESC_PRIORITIES || k->task[task].state == ESC_DORMANT)
        return ESC_INVALID;
    uint8_t t = (uint8_t)task;
    k->task[t].base = (uint8_t)priority;
    uint8_t p = deserved(k, t);
    if (p != k->task[t].priority) {
        change_priority(k, t, p, false);
        if (k->task[t].state == ESC_LOCKING)
            settle(k, k->lock[k->task[t].object].owner);
        reschedule(k);
    }
    return ESC_OK;
}

enum esc_result esc_sleep(struct esc_kernel *k, uint32_t ticks)
{
    uint8_t me = k->running;
    if (me == ESC_NONE)
        return ESC_INVALID;
    if (ticks == 0)
        return ESC_OK;
    wait(k, me, ESC_SLEEPING, ESC_NONE, ticks);
    reschedule(k);
    return ESC_WAIT;
}

/* Lets others of the same priority go first. */
void esc_yield(struct esc_kernel *k)
{
    uint8_t me = k->running;
    if (me == ESC_NONE)
        return;
    k->ready_list[k->task[me].priority] = k->task[me].next;
    reschedule(k);
}

bool esc_collect(struct esc_kernel *k, enum esc_result *result, uint32_t *message)
{
    if (k->running == ESC_NONE || !k->task[k->running].woken)
        return false;
    struct esc_task *me = &k->task[k->running];
    *result = (enum esc_result)me->result;
    *message = me->message;
    me->woken = false;
    me->result = 0;
    me->message = 0;
    return true;
}

/* Time */

uint32_t esc_until_timer(const struct esc_kernel *k)
{
    return k->timers == ESC_NONE ? ESC_FOREVER : k->task[k->timers].delay;
}

void esc_advance(struct esc_kernel *k, uint32_t ticks)
{
    while (k->timers != ESC_NONE && k->task[k->timers].delay <= ticks) {
        uint8_t t = k->timers;
        ticks -= k->task[t].delay;
        k->task[t].delay = 0;
        bool slept = k->task[t].state == ESC_SLEEPING;
        uint8_t owner = k->task[t].state == ESC_LOCKING ? k->lock[k->task[t].object].owner : ESC_NONE;
        k->task[t].message = 0;
        wake(k, t, slept ? ESC_OK : ESC_TIMEOUT);
        settle(k, owner);
    }
    if (k->timers != ESC_NONE)
        k->task[k->timers].delay -= ticks;
    reschedule(k);
}
