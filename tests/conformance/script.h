/* What the image and the program on the host have in common: the script, and how to sum up a state in a line.
 *
 * As text, a script has one event per line, "event object value timeout", as the explorer writes them. The host turns that
 * into the structure below, which QEMU puts into memory before the image starts.
 */
#ifndef SCRIPT_H
#define SCRIPT_H

#include <stddef.h>
#include <stdint.h>

/* In the order of Kind in check/spec.hpp. Those from GIVE on come from outside: an interrupt causes them. */
enum { LOCK, UNLOCK, TAKE, SEND, RECEIVE, SLEEP, YIELD, SET_PRIORITY, EXIT, GIVE, TICK, START, STOP };

struct script_event {
    uint8_t kind, object, value, timeout; /* 255: for ever */
};

#define SCRIPT_EVENTS 16000

struct script {
    uint32_t events;        /* how many there are */
    uint32_t limit, length; /* of all semaphores and all queues */
    uint32_t show;          /* after so many events, print the whole structure */
    uint32_t next;          /* the event that comes next; the image counts here */
    uint32_t answers;       /* digest of all results that tasks and interrupts have got so far */
    struct script_event event[SCRIPT_EVENTS];
};

#define SCRIPT_AT 0x87000000u
#define SCRIPT_SIZE 0x10000u

/* FNV-1a */
static inline uint32_t digest(uint32_t before, const void *data, size_t size)
{
    const unsigned char *byte = (const unsigned char *)data;
    for (size_t i = 0; i < size; i++)
        before = (before ^ byte[i]) * 16777619u;
    return before;
}

#define DIGEST_START 2166136261u

/* Someone got an answer: a task, or 255 for an interrupt. */
static inline uint32_t answered(uint32_t answers, uint32_t who, uint32_t result, uint32_t message)
{
    uint32_t all[3] = {who, result, message};
    return digest(answers, all, sizeof all);
}

#endif
