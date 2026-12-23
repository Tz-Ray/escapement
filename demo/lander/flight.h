/* What the parts of the demonstration share. */
#ifndef FLIGHT_H
#define FLIGHT_H

#include "../../user/config.h"
#include "control.h"

enum { WORLD, SUPERVISOR, ATTITUDE, ESTIMATOR, GUIDANCE, SCIENCE, TELEMETRY, TASKS };
enum { STATE, COMMAND };
enum { FAULT };

/* The wires between the computer and the craft: all of the outside that a task of the lander can reach */
struct bus {
    struct sensors sensors;
    struct actuators actuators;
    uint32_t options;

    /* Not wires, but instruments of the demonstration that every task can reach */
    uint32_t doubts; /* records that were not believed */
    struct timing {
        uint32_t rounds, longest; /* from the release to the end of a round, in microseconds */
    } timing[TASKS];
};

/* Written by the script that starts the machine */
struct order {
    uint32_t seed;
    uint32_t gap; /* mean time between two hits in microseconds; 0: no radiation */
    uint32_t options;
};
#define ORDER_AT UINT32_C(0x87000000)
enum {
    NO_REPORTS = 1,
    RESTARTS = 2, /* the supervisor starts tasks again that failed or got stuck */
    RENEWALS = 4, /* every task begins every round with clean memory and registers */
    SPREAD = 8,   /* for measuring what a task costs: releases are moved apart, so that tasks do not meet */
};

/* Instruments of the demonstration itself */
struct instruments {
    struct order order;
    uint32_t request;                     /* of the world to outside.c */
    uint32_t alive;                       /* the supervisor counts here, for the watchdog */
    uint32_t faults[TASKS], stuck[TASKS]; /* what the supervisor has seen, also of itself */
    struct timing watch;                  /* of the supervisor, which does not reach the bus */
};
enum { BEGIN = 1, WATCH = 2, HIT = 4, REPORT = 8, END = 16 };

/* No radiation out here. */
extern union outside {
    struct {
        _Alignas(128) struct bus bus;
        _Alignas(128) struct instruments instruments;
        _Alignas(256) struct craft craft;
    };
    unsigned char all[512];
} outside;

/* What the tasks tell each other, and all that lasts from one round to the next */
struct board {
    /* A record is written in turns to two places, each with a sum. One that was hit by radiation, or was half written when its
     * author died, is not believed, and the other one is still there. */
    struct state_record {
        uint32_t newest;
        struct {
            struct state state;
            uint32_t sum;
        } place[2];
    } state;
    struct command_record {
        uint32_t newest;
        struct {
            struct command command;
            uint32_t sum;
        } place[2];
    } command;
    struct {
        uint32_t beat; /* counts its rounds, so that the supervisor sees whether it is alive */
        uint32_t seen, still, faults;
    } task[TASKS];
    uint32_t watched; /* the last round of the supervisor */
    uint32_t map;     /* what science has found */
};
extern union board_memory {
    struct board data;
    unsigned char all[256];
} board;

#endif
