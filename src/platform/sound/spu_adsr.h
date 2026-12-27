/* The envelope generator of an SPU2 voice: a level of 15 bits that moves by the rates in the registers ADSR1 and ADSR2, one spu_adsr_tick for each
 * sample at 48 kHz. Integers only, so every host hears the same.
 *
 * A rate is a shift (5 bits, the decay's 4) and a step (2 bits). A rate above shift 11 waits 2^(shift - 11) samples between two steps, a faster one takes
 * larger steps. An exponential rise goes at a quarter of its speed above 0x6000, an exponential fall takes the level's own part of its step. */
#ifndef P4PC_SPU_ADSR_H
#define P4PC_SPU_ADSR_H

#include <stdint.h>

#define SPU_ADSR_FULL 0x7fff

enum { SPU_ADSR_OFF = 0, SPU_ADSR_ATTACK, SPU_ADSR_DECAY, SPU_ADSR_SUSTAIN, SPU_ADSR_RELEASE };

typedef struct SpuAdsr {
    uint16_t adsr1, adsr2;
    uint8_t phase;
    uint8_t exponential;
    int32_t level;
    int32_t step;     /* what a step adds: below 0 in a fall */
    uint32_t counter; /* a step is due at 0x8000 */
    uint32_t speed;   /* what a sample adds to the counter */
} SpuAdsr;

static inline void spu_adsr_enter(SpuAdsr *e, int phase)
{
    int shift = 0, step = 0, exponential = 0, never = 0;

    switch (phase) {
    case SPU_ADSR_ATTACK:
        shift = e->adsr1 >> 10 & 0x1f;
        step = 7 - (e->adsr1 >> 8 & 3);
        exponential = e->adsr1 >> 15;
        never = (e->adsr1 >> 8 & 0x7f) == 0x7f;
        break;
    case SPU_ADSR_DECAY:
        shift = e->adsr1 >> 4 & 0xf;
        step = -8;
        exponential = 1;
        break;
    case SPU_ADSR_SUSTAIN:
        shift = e->adsr2 >> 8 & 0x1f;
        step = e->adsr2 & 0x4000 ? -8 + (e->adsr2 >> 6 & 3) : 7 - (e->adsr2 >> 6 & 3);
        exponential = e->adsr2 >> 15;
        never = (e->adsr2 >> 6 & 0x7f) == 0x7f;
        break;
    case SPU_ADSR_RELEASE:
        shift = e->adsr2 & 0x1f;
        step = -8;
        exponential = e->adsr2 >> 5 & 1;
        never = shift == 0x1f;
        break;
    default:
        break;
    }
    e->phase = (uint8_t)phase;
    e->exponential = (uint8_t)exponential;
    e->step = shift < 11 ? step * (1 << (11 - shift)) : step;
    e->speed = 0x8000u >> (shift > 11 ? shift - 11 : 0);
    if (never) {
        e->speed = 0;
    } else if (e->speed == 0) {
        e->speed = 1;
    }
    e->counter = 0;
}

static inline void spu_adsr_key_on(SpuAdsr *e, uint16_t adsr1, uint16_t adsr2)
{
    e->adsr1 = adsr1;
    e->adsr2 = adsr2;
    e->level = 0;
    spu_adsr_enter(e, SPU_ADSR_ATTACK);
}

static inline void spu_adsr_key_off(SpuAdsr *e)
{
    if (e->phase != SPU_ADSR_OFF) {
        spu_adsr_enter(e, SPU_ADSR_RELEASE);
    }
}

/* One sample. The phase becomes SPU_ADSR_OFF when a fall ends in silence. */
static inline void spu_adsr_tick(SpuAdsr *e)
{
    const int slow_rise = e->exponential && e->step > 0 && e->level > 0x6000;
    int32_t step = e->step;

    e->counter += slow_rise && e->speed > 3 ? e->speed >> 2 : e->speed;
    if (e->counter < 0x8000u) {
        return;
    }
    e->counter = 0;
    if (e->exponential && step < 0) {
        step = (step * e->level) >> 15;
    }
    e->level += step;
    if (e->level > SPU_ADSR_FULL) {
        e->level = SPU_ADSR_FULL;
    } else if (e->level < 0) {
        e->level = 0;
    }
    if (e->phase == SPU_ADSR_ATTACK) {
        if (e->level == SPU_ADSR_FULL) {
            spu_adsr_enter(e, SPU_ADSR_DECAY);
        }
    } else if (e->phase == SPU_ADSR_DECAY) {
        if (e->level <= ((e->adsr1 & 0xf) + 1) << 11) {
            spu_adsr_enter(e, SPU_ADSR_SUSTAIN);
        }
    } else if (e->level == 0) {
        e->phase = SPU_ADSR_OFF;
    }
}

#endif
