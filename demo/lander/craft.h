/* The craft and the world around it: a lander in a vertical plane above Mars, seen from the side. */
#ifndef CRAFT_H
#define CRAFT_H

#include "fixed.h"

#define GRAVITY FIX(3.71)
#define STEP_US 1000            /* one call of craft_step() */
#define THRUST_LEAST FIX(1.0)   /* the engine cannot be throttled down any further, m/s^2 */
#define THRUST_MOST FIX(9.0)
#define TURN_MOST FIX(1.5)      /* what the thrusters for the attitude can do, rad/s^2 */

/* What the computer sees and what it can move. */
struct sensors {
    fix tilt, rate;             /* radians from upright, positive to the right, and per second */
    fix along, up;              /* acceleration across and along the axis of the craft, without gravity */
    fix x, height;              /* place over the landing site, from camera and radar */
    uint32_t place_count;       /* goes up whenever x and height are new */
};

struct actuators {
    fix thrust, turn;
};

enum outcome { FLYING, LANDED, CRASHED, LOST };

struct craft {
    int64_t x, y, vx, vy, tilt, rate; /* 32 bits after the point, so that small steps are not rounded away */
    fix thrust, turn;                 /* follow the actuators with a delay */
    fix wind;
    uint32_t random, steps;
    enum outcome outcome;
};

void craft_begin(struct craft *craft, uint32_t seed);
void craft_step(struct craft *craft, const struct actuators *actuators, struct sensors *sensors);

#endif
