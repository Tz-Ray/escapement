/* What the files of the port share, and what a handler of software interrupts can use. */
#ifndef PORT_H
#define PORT_H

#include "../../kernel/escapement.h"

extern struct esc_kernel esc_state;

/* The registers of each task while it does not run. x0 is always 0, so its place holds the pc. */
extern struct esc_context {
    uintptr_t x[32];
} esc_context[ESC_TASKS];

/* esc_start(), with a fresh context to start in. */
enum esc_result esc_begin(uint32_t task, uint32_t priority);

_Noreturn void esc_panic(const char *why);

/* From user/begin.S */
extern const char esc_task_begin[];

/* From link.ld: the code and constants that tasks may read, and the end of everything that no task may be given. */
extern const char esc_code[], esc_constants[], esc_constants_end[], esc_memory[];

#endif
