#ifndef SUPER_FES_BROS_H
#define SUPER_FES_BROS_H

#include <fes.h>

#define OK(call)                                                                                   \
    do {                                                                                           \
        if ((call) < 0) fes_log_str("FAIL " #call);                                                \
    } while (0)

/* 16x16 cells. Four consecutive tiles per cell, in reading order. */
enum {
    AIR = 64,
    TURF = 68,
    ROCK = 72,
    BRICK = 76,
    SPENT = 80,
    PIPE = 84,
    RIM = 88,
    POLE = 92,
    FLAG = 96,
    CLOUD = 100,
    SHRUB = 104,
    SPARK = 108,
    WALL = 112,
    RIDGE = 116,
    SLOPE = 120,
    VALLEY = 124,
    COIN = 128,
    BOX = 132,
    LAVA = 136,
    GIFT = 140,
    LOGO = 128
};
enum {
    RUN = 0,
    STRIDE = 4,
    LEAP = 8,
    WINGS = 12,
    CRAB = 16,
    CLAW = 20,
    CAP = 24,
    FIRE = 28,
    LIFT = 32,
    STAR = 34
};
enum { MEADOW, CAVERN, KEEP, FANFARE };
enum { JUMP, CHIME, BREAK, RISE, GROW, STOMP, HURT, MISS, LIFE, VICTORY, EFFECTS };

void load_art(void);
void theme(int stage);
void animate(int tick);
void load_sound(void);
void effect(int id);

#endif
