/* The clock and its alarm. They have a file of their own because tests/conformance/ replaces them. */
#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

/* 10 MHz, and a tick is a microsecond. */
#define CLOCK_COUNTS_PER_TICK 10u

/* Read once in every trap, before anything else happens. */
uint64_t clock_read(void);

/* Causes a timer interrupt when the clock gets there, at once if it has already. Set at the end of every trap, after the
 * kernel has done everything else it does for it. */
void clock_alarm(uint64_t when);

#endif
