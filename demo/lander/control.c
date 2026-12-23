#include "control.h"

/* How fast to fall at this height: as fast as a steady 1.6 m/s^2 of braking can still stop, and 1 m/s at the end. */
static fix falling(fix height)
{
    return within(root(times(within(height - FIX(2), 0, FIX(4000)), FIX(3.2))), 0, FIX(70)) + FIX(1);
}

void estimate(struct state *state, const struct sensors *sensors, uint32_t now)
{
    /* Usually 10 ms, but the task may have been away for a while. */
    uint32_t passed = now - state->time;
    fix dt = (fix)((uint64_t)(passed < 200000 ? passed : 200000) * 4295 >> 16);
    if (state->place_count == 0) { /* nothing known: begin where the sensors say, at the speed it should have there */
        if (sensors->place_count == 0)
            return;
        *state = (struct state){sensors->x, sensors->height, 0, -falling(sensors->height), sensors->place_count, now};
        return;
    }
    state->time = now;
    fix s = sine(sensors->tilt), c = cosine(sensors->tilt);
    state->vx += times(times(sensors->along, c) + times(sensors->up, s), dt);
    state->vy += times(times(sensors->up, c) - times(sensors->along, s) - GRAVITY, dt);
    state->x += times(state->vx, dt);
    state->y += times(state->vy, dt);
    if (sensors->place_count != state->place_count) {
        state->place_count = sensors->place_count;
        fix dx = sensors->x - state->x, dy = sensors->height - state->y;
        state->x += times(dx, FIX(0.15));
        state->y += times(dy, FIX(0.15));
        state->vx += times(dx, FIX(0.25));
        state->vy += times(dy, FIX(0.25));
    }
}

void guide(struct command *command, const struct state *state)
{
    fix height = within(state->y - FIX(2), 0, FIX(4000)), speed = falling(state->y);
    fix up = GRAVITY + (speed > FIX(2) ? FIX(1.6) : 0) + times(-speed - state->vy, FIX(0.8));

    /* Go to the site and stop there; the lower, the slower sideways and the more upright. */
    fix far = within(height / 3, FIX(8), FIX(90));
    fix sideways = times(-within(state->x, -far, far), FIX(0.12)) - times(state->vx, FIX(0.65));
    fix most = height > FIX(30) ? FIX(0.45) : height > FIX(8) ? FIX(0.25) : FIX(0.12);
    command->tilt = within(times(sideways, FIX(0.2)), -most, most); /* 0.2: about 1 / thrust */

    /* Tilted, the engine has to push more: 1 / cos(a) is about 1 + a^2 / 2. */
    up = within(up, THRUST_LEAST, THRUST_MOST);
    command->thrust = within(up + times(up, times(command->tilt, command->tilt)) / 2, THRUST_LEAST, THRUST_MOST);
}

void steer(struct actuators *actuators, const struct command *command, const struct sensors *sensors)
{
    actuators->thrust = within(command->thrust, THRUST_LEAST, THRUST_MOST);
    fix wrong = within(command->tilt, FIX(-0.5), FIX(0.5)) - sensors->tilt;
    actuators->turn = within(times(wrong, FIX(6)) - times(sensors->rate, FIX(4)), -TURN_MOST, TURN_MOST);
}
