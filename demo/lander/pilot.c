/* 8 neurons, seed 3, lesson 1350 of 1500, flips 0.01, thrift 1. Made by c/pilot.py of https://github.com/Tz-Ray/greenhorn. */
#include "brain.h"

_Static_assert(NEURONS == 8, "brain.h is for another size");

const struct brain learned = {
    .inner = {
        {93, 91, -38, -46, -3, 2},
        {-9, -2, 69, 62, 1, -4},
        {75, 82, -34, -77, -1, 1},
        {-42, -50, -29, -27, 0, 2},
        {-14, 1, 96, 76, -15, 2},
        {52, 30, 29, 81, 7, 0},
        {40, 49, -61, -57, 7, 4},
        {85, 70, 17, 47, 7, -2},
    },
    .outer = {
        {32, -55, 41, 15, -70, -30, 45, -5, 0},
        {-19, 6, -13, 8, 9, -5, -15, -12, 0},
    },
};
