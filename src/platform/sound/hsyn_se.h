/* The sound effect voice of the IOP hardware synthesizer (MODHSYN.IRX, the Setb path used by the SE banks).
 *
 * A note is more than a sample at a rate: every 4167 us (240 Hz) the module runs two envelope/LFO units on each
 * voice (unit A moves the pitch up to the tone's two pitch ranges, unit B scales the volume), an optional pitch
 * ramp from the sequence's controls, the pitch and the volume mixing, and writes the SPU2's pitch and left and
 * right voice volume registers. This file is that computation for the voice, in integers like the module's: the
 * port feeds the registers to a mixer voice. See docs/audio.md ("The SE voice"). */
#ifndef P4PC_HSYN_SE_H
#define P4PC_HSYN_SE_H

#include <stdint.h>

#define P4SE_TICK_US 4167 /* the module's tick (sksound's default period) */
#define P4SE_TONE_BYTES 50

typedef struct {
    uint8_t state, flag;
    uint16_t delay, cnt;
    int32_t env, envstep;
    int16_t out;
    uint8_t wave;
    uint32_t phase, step;
} P4SeUnit;

typedef struct {
    uint8_t tone[P4SE_TONE_BYTES]; /* the tone record, as in the bank (VAG index at +0) */
    uint8_t note, vel;
    uint8_t pan_arg;     /* the note's pan byte, 0x40 centre */
    int32_t last_pitch;  /* the unit/ramp/bend sum last turned into a pitch */
    uint32_t ratio;      /* the VAG's rate over 48 kHz, 16.16 */
    int16_t lim_up, lim_dn;
    int8_t amp_up, amp_dn;
    uint16_t vol_base;
    uint8_t pan_l, pan_r;
    uint8_t phase;       /* 0: the voice's phase is inverted (negated volumes) */
    uint16_t sent_l, sent_r;
    P4SeUnit a, b;
    struct {
        uint8_t state;
        uint16_t val, base, delta;
        int32_t step, total, counter;
    } ramp;
    /* the registers */
    uint16_t pitch; /* SPU2 pitch, 0x1000 = 48 kHz */
    uint16_t vol_l, vol_r; /* 0..0x3fff, 0x4000 would be full scale */
    int unsupported;       /* a tone field the voice does not model is set */
} P4SeVoice;

/* Key on: the voice's registers as the module writes them in the tick that starts the note.
 * rate is the VAG's sample rate in Hz. Returns 0, or -1 when the tone uses a field the model does not cover. */
int p4se_start(P4SeVoice *v, const uint8_t *tone, int note, int vel, int pan_arg, uint32_t rate);
/* One 240 Hz tick of the voice. */
void p4se_tick(P4SeVoice *v);
/* Key off (the module's note off): the units go to their release. */
void p4se_release(P4SeVoice *v);
/* A pitch ramp of the sequence (control 0x0e up, 0x0f down): value is in 1/100 semitone, time_ms the duration. */
void p4se_ramp(P4SeVoice *v, int up, uint32_t time_ms, uint32_t value);

/* The module's random generator is global (random start phases, the sample and hold wave): this restores its start value. */
void p4se_reset_random(void);
#endif
