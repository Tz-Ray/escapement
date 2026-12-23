/* How the lander is flown. Each function is one step of one task. All they remember is in the structures given. */
#ifndef CONTROL_H
#define CONTROL_H

#include "craft.h"

struct state { /* where the craft is thought to be */
    fix x, y, vx, vy;
    uint32_t place_count; /* of the sensors; 0: nothing is known */
    uint32_t time;        /* when, in microseconds */
};

struct command { /* from guidance to attitude */
    fix thrust, tilt;
};

/* 100 times a second. The accelerometers say how the speed changes, camera and radar keep the sum of that from drifting. */
void estimate(struct state *state, const struct sensors *sensors, uint32_t now);

/* 25 times a second */
void guide(struct command *command, const struct state *state);

/* 200 times a second */
void steer(struct actuators *actuators, const struct command *command, const struct sensors *sensors);

#endif
