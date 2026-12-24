#include "brain.h"

#define ONE FIX(1)

void decide(struct command *command, const struct state *state, const struct brain *brain)
{
    fix height = within(state->y, 0, FIX(4000));
    const fix senses[SENSES + 1] = {
        within(state->x, FIX(-64), FIX(64)) / 32,
        within(state->vx, FIX(-256), FIX(256)) / 8,
        root(height) / 8,
        within(state->vy, FIX(-256), FIX(256)) / 16,
        within(height, 0, FIX(16)) / 8,
        ONE,
    };
    fix neuron[NEURONS + 1];
    for (int n = 0; n < NEURONS; n++) {
        int32_t sum = 0; /* at most 6 * 127 * 32 * 2^16 */
        for (int s = 0; s <= SENSES; s++)
            sum += brain->inner[n][s] * senses[s];
        neuron[n] = within(sum / 32, -ONE, ONE);
    }
    neuron[NEURONS] = ONE;
    fix act[ACTS];
    for (int a = 0; a < ACTS; a++) {
        int32_t sum = 0;
        for (int n = 0; n <= NEURONS; n++)
            sum += brain->outer[a][n] * neuron[n];
        act[a] = sum / 32;
    }
    command->thrust = within(GRAVITY + 4 * act[0], THRUST_LEAST, THRUST_MOST);
    command->tilt = within(act[1] / 2, FIX(-0.45), FIX(0.45));
}
