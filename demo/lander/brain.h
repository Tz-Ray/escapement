/* A small neural network that decides how to fly, in place of guide() in control.c. It learned that in
 * https://github.com/Tz-Ray/greenhorn, where brain.c comes from too. */
#ifndef BRAIN_H
#define BRAIN_H

#include "control.h"

enum { SENSES = 5, ACTS = 2 };
#define NEURONS 8

/* All that it has learned, in 32nds. The last number of each row is what a neuron does without any input. */
struct brain {
    int8_t inner[NEURONS][SENSES + 1];
    int8_t outer[ACTS][NEURONS + 1];
};

void decide(struct command *command, const struct state *state, const struct brain *brain);

extern const struct brain learned; /* pilot.c */

#endif
