/* The sound effect voice (src/platform/sound/hsyn_se.c) against MODHSYN.IRX: the pitch and volume registers of a made-up tone that
 * runs both units, over a note of 60 ticks with its release at tick 41. The expected numbers are what the module's own code (0x59f0,
 * 0x9a4c, 0x4a24, 0x4c80, 0x9fb0) writes for the same tone in an R3000 interpreter.
 *
 * Every tone of the disc has 60 in bytes 0x2c and 0x2d. They must not be reported as missing from the model, nor change a register,
 * while the depths 0x2a and 0x2b are 0. A depth or a volume curve (2) must be reported.
 *
 * Build and run (from the repository root):
 *   clang -O1 -Isrc/platform/sound tools/p3/tests/hsyn_se_test.c src/platform/sound/hsyn_se.c src/platform/sound/spu_pitch.c -lm \
 *     -o hsyn_se_test && ./hsyn_se_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#include <string.h>

#include "hsyn_se.h"

#define NOTE 60
#define VELOCITY 90
#define PAN_CENTRE 0x40
#define VAG_RATE 22050
#define RELEASE_TICK 41
#define LAST_TICK 60

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "hsyn_se_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

typedef struct {
    int tick;
    uint16_t pitch, vol_l, vol_r;
} Registers;

static const Registers module_registers[] = {
    {0, 2257, 9000, 6679},   {1, 2257, 9000, 6679},   {3, 2310, 13218, 9810},  {8, 2437, 13218, 9810},
    {12, 2257, 11812, 8766}, {20, 2345, 13218, 9810}, {40, 2345, 13218, 9810}, {41, 2368, 13218, 9810},
    {44, 2292, 9000, 6679},  {50, 2257, 9000, 6679},  {60, 2257, 9000, 6679},
};

static void put16(uint8_t *p, int v)
{
    p[0] = (uint8_t)(v & 0xff);
    p[1] = (uint8_t)(v >> 8 & 0xff);
}

static void make_tone(uint8_t tone[P4SE_TONE_BYTES])
{
    memset(tone, 0, P4SE_TONE_BYTES);
    tone[3] = 100;  /* volume */
    tone[4] = 0x30; /* pan */
    tone[5] = 3;    /* semitones */
    tone[6] = 20;   /* 1/128 semitones */
    tone[0xc] = 1;  /* the pan folds */
    tone[0xd] = 3;  /* dry, both sides */
    tone[0x12] = 3; /* unit A: triangle */
    tone[0x13] = 4; /* unit B: square */
    put16(tone + 0x18, 100); /* periods, ms */
    put16(tone + 0x1a, 50);
    put16(tone + 0x1c, 256); /* pitch range */
    put16(tone + 0x1e, -128);
    tone[0x20] = 40; /* volume range */
    tone[0x21] = (uint8_t)-60;
    put16(tone + 0x24, 10); /* delay of B, ms */
    put16(tone + 0x26, 20); /* attack of A, ms */
    tone[0x2c] = 60;
    tone[0x2d] = 60;
    tone[0x30] = 0xff;
    tone[0x31] = 0x33;
}

static int start(P4SeVoice *v, const uint8_t *tone)
{
    p4se_reset_random();
    return p4se_start(v, tone, NOTE, VELOCITY, PAN_CENTRE, VAG_RATE);
}

static void check_registers(const uint8_t *tone)
{
    P4SeVoice v;
    size_t next = 0;
    int tick;

    CHECK(start(&v, tone) == 0);
    for (tick = 0; tick <= LAST_TICK; tick++) {
        if (tick == RELEASE_TICK) {
            p4se_release(&v);
        }
        if (tick > 0) {
            p4se_tick(&v);
        }
        if (module_registers[next].tick == tick) {
            const Registers *want = &module_registers[next++];

            if (v.pitch != want->pitch || v.vol_l != want->vol_l || v.vol_r != want->vol_r) {
                fprintf(stderr, "hsyn_se_test: FAIL tick %d: %u %u %u, the module writes %u %u %u\n", tick, (unsigned)v.pitch,
                        (unsigned)v.vol_l, (unsigned)v.vol_r, (unsigned)want->pitch, (unsigned)want->vol_l, (unsigned)want->vol_r);
                fails++;
            }
        }
    }
    CHECK(next == sizeof module_registers / sizeof module_registers[0]);
}

static void check_reported(int byte)
{
    uint8_t tone[P4SE_TONE_BYTES];
    P4SeVoice v;

    make_tone(tone);
    tone[byte] = 1;
    if (start(&v, tone) != -1) {
        fprintf(stderr, "hsyn_se_test: FAIL byte 0x%x is set and not reported\n", (unsigned)byte);
        fails++;
    }
}

int main(void)
{
    uint8_t tone[P4SE_TONE_BYTES];
    int byte;

    make_tone(tone);
    check_registers(tone);
    for (byte = 0x2c; byte <= 0x2f; byte++) {
        tone[byte] = 0;
    }
    check_registers(tone);
    check_reported(2);
    check_reported(0x2a);
    check_reported(0x2b);
    if (fails == 0) {
        printf("hsyn_se_test: ok\n");
    }
    return fails != 0;
}
