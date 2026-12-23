/* Flies the lander on the host, without a kernel, to see whether the control is any good.
 *
 *     host [flights [first seed]]      -v for one line per flight
 */
#include "control.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    int verbose = argc > 1 && strcmp(argv[1], "-v") == 0;
    int flights = argc > 1 + verbose ? atoi(argv[1 + verbose]) : 1000, first = argc > 2 + verbose ? atoi(argv[2 + verbose]) : 1;
    double worst = 0;
    for (fix a = FIX(-20); a < FIX(20); a += 47)
        worst = fmax(worst, fabs(sine(a) / 65536.0 - sin(a / 65536.0)));
    for (double a = 0; a < 30000; a += 0.37)
        if (fabs(root((fix)(a * 65536)) / 65536.0 - sqrt((fix)(a * 65536) / 65536.0)) > 2e-5)
            return printf("the root of %f is wrong\n", a), 1;
    printf("sine is off by at most %.6f\n", worst);
    if (worst > 0.0002)
        return 1;
    int landed = 0;
    double longest = 0, fastest = 0;
    for (int seed = first; seed < first + flights; seed++) {
        struct craft craft;
        struct sensors sensors = {0};
        struct actuators actuators = {0};
        struct state state = {0};
        struct command command = {.thrust = GRAVITY};
        craft_begin(&craft, (uint32_t)seed);
        while (craft.outcome == FLYING) {
            craft_step(&craft, &actuators, &sensors);
            if (craft.steps % 5 == 0)
                steer(&actuators, &command, &sensors);
            if (craft.steps % 10 == 0)
                estimate(&state, &sensors, craft.steps * STEP_US);
            if (craft.steps % 40 == 0 && state.place_count != 0)
                guide(&command, &state);
        }
        double down = -(double)craft.vy / 4294967296.0;
        landed += craft.outcome == LANDED;
        longest = fmax(longest, craft.steps / 1000.0);
        fastest = fmax(fastest, down);
        if (verbose || (craft.outcome != LANDED && seed - first - landed < 10))
            printf("%5d: %s after %.1f s at x = %.1f m, %.2f m/s down, %.2f m/s sideways, tilted by %.3f\n", seed,
                   (const char *[]){"flying", "landed", "crashed", "lost"}[craft.outcome], craft.steps / 1000.0, (double)craft.x / 4294967296.0,
                   down, (double)craft.vx / 4294967296.0, (double)craft.tilt / 4294967296.0);
    }
    printf("%d of %d landed; the longest flight took %.1f s, the hardest landing was at %.2f m/s\n", landed, flights, longest, fastest);
    return landed != flights;
}
