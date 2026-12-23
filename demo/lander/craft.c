#include "craft.h"

/* x * dt with dt = 1 ms, from 16 to 32 bits after the point */
static int64_t over_step(fix x)
{
    return (int64_t)x * 67109 >> 10;
}

static fix rounded(int64_t x)
{
    return (fix)(x >> 16);
}

static int64_t even(uint32_t *random, fix least, fix most)
{
    return ((int64_t)least << 16) + (int64_t)(random_bits(random) >> 16) * (most - least);
}

void craft_begin(struct craft *craft, uint32_t seed)
{
    uint32_t random = seed * UINT32_C(2654435769) ^ UINT32_C(0x5bd1e995);
    if (random == 0)
        random = 1;
    for (int i = 0; i < 8; i++)
        random_bits(&random);
    craft->x = even(&random, FIX(-150), FIX(150));
    craft->y = even(&random, FIX(1200), FIX(1500));
    craft->vx = even(&random, FIX(-15), FIX(15));
    craft->vy = even(&random, FIX(-65), FIX(-45));
    craft->tilt = even(&random, FIX(-0.3), FIX(0.3));
    craft->rate = 0;
    craft->thrust = 0;
    craft->turn = 0;
    craft->wind = 0;
    craft->random = random;
    craft->steps = 0;
    craft->outcome = FLYING;
}

void craft_step(struct craft *craft, const struct actuators *actuators, struct sensors *sensors)
{
    if (craft->outcome != FLYING)
        return;
    craft->steps++;
    /* The hardware does not do more than it can, whatever it is told. */
    fix thrust = within(actuators->thrust, THRUST_LEAST, THRUST_MOST);
    fix turn = within(actuators->turn, -TURN_MOST, TURN_MOST);
    craft->thrust += (thrust - craft->thrust) / 64; /* about 64 ms */
    craft->turn += (turn - craft->turn) / 16;
    if (craft->steps % 64 == 0) /* gusts come and go within some seconds */
        craft->wind += noise(&craft->random, FIX(0.06)) - craft->wind / 32;

    fix tilt = rounded(craft->tilt), s = sine(tilt), c = cosine(tilt);
    fix ax = times(craft->thrust, s) + craft->wind, ay = times(craft->thrust, c);
    craft->vx += over_step(ax);
    craft->vy += over_step(ay - GRAVITY);
    craft->x += over_step(rounded(craft->vx));
    craft->y += over_step(rounded(craft->vy));
    craft->rate += over_step(craft->turn + craft->wind / 8);
    craft->tilt += over_step(rounded(craft->rate));

    sensors->tilt = tilt + noise(&craft->random, FIX(0.004));
    sensors->rate = rounded(craft->rate) + noise(&craft->random, FIX(0.01));
    sensors->along = times(ax, c) - times(ay, s) + noise(&craft->random, FIX(0.05));
    sensors->up = times(ax, s) + times(ay, c) + noise(&craft->random, FIX(0.05));
    if (craft->steps % 50 == 0) {
        sensors->x = rounded(craft->x) + noise(&craft->random, FIX(0.8));
        sensors->height = rounded(craft->y) + noise(&craft->random, FIX(0.4));
        sensors->place_count++;
    }

    if (craft->y <= 0) {
        fix vx = rounded(craft->vx), vy = rounded(craft->vy);
        craft->outcome = absolute(vx) < FIX(1.5) && vy > FIX(-3) && absolute(tilt) < FIX(0.2) && absolute(rounded(craft->x)) < FIX(20) ? LANDED : CRASHED;
    } else if (craft->steps > 120000 || absolute(rounded(craft->x)) > FIX(3000) || rounded(craft->y) > FIX(3000)) {
        craft->outcome = LOST; /* two minutes is more fuel than it has */
    }
}
