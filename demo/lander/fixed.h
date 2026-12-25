/* Arithmetic without a floating-point unit. A `fix` has 16 bits after the point: metres, m/s, m/s^2, radians. */
#ifndef FIXED_H
#define FIXED_H

#include <stdint.h>

typedef int32_t fix;

#define FIX(x) ((fix)((x) * 65536.0 + ((x) < 0 ? -0.5 : 0.5))) /* for constants only: worked out by the compiler */

static inline fix times(fix a, fix b)
{
    return (fix)((int64_t)a * b >> 16);
}

static inline fix within(fix x, fix least, fix most)
{
    return x < least ? least : x > most ? most : x;
}

static inline fix absolute(fix x)
{
    return x < 0 ? -x : x;
}

/* Off by less than 0.0002. Any angle will do. */
static inline fix sine(fix angle)
{
    /* As a share of a full turn, 32 bits long, so that whole turns drop out by themselves. */
    uint32_t turn = (uint32_t)((int64_t)angle * 683565276 >> 16);
    int32_t quarter = (int32_t)turn;                /* -1/2 to 1/2 turn */
    if (quarter > INT32_C(0x40000000))              /* sin(pi - x) = sin(x) */
        quarter = (int32_t)(UINT32_C(0x80000000) - turn);
    else if (quarter < -INT32_C(0x40000000))
        quarter = (int32_t)(UINT32_C(0x80000000) - turn);
    fix z = quarter >> 14;                          /* 1 is a quarter of a turn */
    fix square = times(z, z);
    return times(z, FIX(1.5706268) - times(square, FIX(0.6432292) - times(square, FIX(0.0727102))));
}

static inline fix cosine(fix angle)
{
    return sine(angle + FIX(1.5707963));
}

/* Rounded down. 0 for negative numbers. */
static inline fix root(fix x)
{
    if (x <= 0)
        return 0;
    uint64_t rest = (uint64_t)x << 16, result = 0;
    for (uint64_t bit = UINT64_C(1) << 46; bit != 0; bit >>= 2) {
        if (rest >= result + bit) {
            rest -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
    }
    return (fix)result;
}

/* xorshift32. The state must not be 0. */
static inline uint32_t random_bits(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *state = x;
}

/* Bell-shaped: the sum of four even ones. Its standard deviation is half of `deviation`. */
static inline fix noise(uint32_t *state, fix deviation)
{
    int32_t sum = 0;
    for (int i = 0; i < 4; i++)
        sum += (int32_t)(random_bits(state) >> 16) - 32768; /* deviation of one: 65536 / sqrt(12) */
    return times(sum, times(deviation, FIX(0.8660254)));
}

#endif
