/* The SE voice of MODHSYN.IRX: units, ramp, pitch and volume registers. See hsyn_se.h and docs/audio.md.
 *
 * Every function follows a routine of the retail module (offsets in the comments are text addresses of
 * MODHSYN.IRX): the unit (setup 0xa068, step 0x9a4c, release 0x9fb0, start 0x9c24, the waves at 0x9910..0x9a18), the ramp
 * (0xaf78, 0xaed0), the pitch sum and Note2Pitch call (0x4a24), the volume (0x4c80) and the pan law (0x5134). The
 * module's integer arithmetic is kept, including its truncations. */
#include "hsyn_se.h"

#include <math.h>
#include <string.h>

#include "spu_pitch.h"

#define RATE_UNITS ((uint32_t)(((((uint64_t)P4SE_TICK_US << 8) * 0x10624dd3u) >> 32) >> 6)) /* 1066: the module's tick in 1/256 ms */

#define RAND_SEED0 47114711u
static uint32_t rand_seed = RAND_SEED0; /* the module's generator (0xa3b0), seeded from its data */
static int16_t sine_tab[200];
static int sine_ready;

static int16_t module_rand(void)
{
    rand_seed = rand_seed * 0x41c64e6du + 0x3039u;
    return (int16_t)((int32_t)rand_seed >> 16);
}

static void sine_init(void)
{
    int i;

    if (sine_ready) {
        return;
    }
    for (i = 0; i < 200; i++) {
        sine_tab[i] = (int16_t)(int)(32767.0 * sin(2.0 * 3.14159265358979323846 * (double)i / 200.0));
    }
    sine_ready = 1;
}

void p4se_reset_random(void)
{
    rand_seed = RAND_SEED0;
}

/* ---- units ---- */

static int16_t wave(const P4SeUnit *u, int wrapped)
{
    int32_t v;
    uint32_t ph = u->phase;

    switch (u->wave) {
    case 1: /* 0x9910 */
        return (int16_t)(((int32_t)((ph - 0x8000u) << 15)) >> 16);
    case 2: /* 0x9928 */
        return (int16_t)(((int32_t)((0xffffu - ph - 0x8000u) << 15)) >> 16);
    case 3: /* 0x9948: triangle */
        v = (int32_t)ph;
        if (v > 0xbfff) {
            v -= 0x10000;
        } else if (v > 0x4000) {
            v = 0x8000 - v;
        }
        return (int16_t)v;
    case 4: /* 0x9984: square */
        return ph > 0x7fff ? 0x4000 : -0x4000;
    case 5: /* 0x9a18: sample and hold */
        return wrapped ? (int16_t)(module_rand() >> 2) : u->out;
    case 6: { /* 0x99a4: the module's 200 point sine table */
        uint32_t prod = ph * 200u;
        uint32_t idx = prod >> 16, nxt = idx + 1u;
        int32_t a, b, d;

        if (idx >= 200u) {
            return 0; /* a phase outside 0..0xffff (the module would read past its table) */
        }
        if (nxt >= 200u) {
            nxt = 0;
        }
        a = sine_tab[idx];
        b = sine_tab[nxt];
        d = (int32_t)(((int64_t)(b - a) * (int64_t)(prod & 0xffffu)) >> 16);
        v = a + d;
        return (int16_t)((v + (int32_t)((uint32_t)v >> 31)) >> 1);
    }
    default:
        return 0;
    }
}

static void unit_kick(P4SeUnit *u) /* 0x9c24 */
{
    if (u->delay != 0) {
        u->state = 1;
        u->cnt = u->delay;
    } else if (u->envstep != 0) {
        u->state = 2;
        u->env = 0;
    } else {
        u->state = 3;
    }
}

/* 0xa068: unit A (b == 0) or B (b == 1) of the tone. */
static void unit_setup(P4SeUnit *u, const uint8_t *T, int b)
{
    static const uint8_t ok[7] = {0, 1, 1, 1, 1, 1, 1};
    uint32_t flags = b ? (T[0x31] & 0x70u) : (T[0x31] & 7u);
    uint32_t id = T[b ? 0x13 : 0x12];
    uint32_t delay_arg = (uint32_t)(T[b ? 0x24 : 0x22] | T[(b ? 0x24 : 0x22) + 1] << 8);
    uint32_t env_arg = (uint32_t)(T[b ? 0x28 : 0x26] | T[(b ? 0x28 : 0x26) + 1] << 8);
    uint32_t per_arg = (uint32_t)(T[b ? 0x1a : 0x18] | T[(b ? 0x1a : 0x18) + 1] << 8);
    uint32_t rate = RATE_UNITS, a0, ticks;
    int32_t ph;

    memset(u, 0, sizeof *u);
    if ((flags & 0x77u) == 0 || id >= 7u || !ok[id] || id == 0 || (id & 0x80u)) {
        return;
    }
    u->wave = (uint8_t)id;
    u->delay = (uint16_t)(((delay_arg << 8) + rate / 2) / rate);
    a0 = ((env_arg << 8) + rate / 2) / rate;
    if (a0 != 0) {
        a0 = 0x10000u / a0;
        if (a0 == 0) {
            a0 = 1;
        }
    }
    u->envstep = (int32_t)a0;
    {
        int32_t rnd = (int32_t)((uint32_t)T[b ? 0x17 : 0x16] << 8);
        int64_t prod = (int64_t)(int32_t)rnd * (int64_t)module_rand();

        if ((int32_t)prod < 0) {
            prod += 0xffff;
        }
        ph = (int32_t)(prod >> 16) + (int32_t)((uint32_t)T[b ? 0x15 : 0x14] << 8);
    }
    if (ph < 0) {
        ph += 0x10000; /* 0xa31c: a negative start phase wraps up, one above 0xffff wraps down */
    } else if (ph > 0xffff) {
        ph -= 0x10000;
    }
    u->phase = (uint32_t)ph;
    ticks = ((per_arg << 8) + rate / 2) / rate;
    u->step = ticks != 0 ? 0x10000u / ticks : 0;
    if (flags & 0x66u) {
        u->flag = 1;
    }
    if (flags & 0x55u) {
        unit_kick(u);
    }
}

/* 0x9a4c: one tick of a unit (no modulation unit: the sequence controls that drive it do not occur on the disc). */
static void unit_tick(P4SeUnit *u)
{
    int32_t a0 = 0;
    int wrapped = 0;
    uint8_t s = u->state;

    if (s == 0 || s >= 6) {
        u->out = 0;
        return;
    }
    if (s >= 2) {
        uint32_t ph = u->phase + u->step;

        if (ph > 0xffffu) {
            ph -= 0x10000u;
            wrapped = 1;
        }
        u->phase = ph;
        a0 = wave(u, wrapped);
    }
    switch (s) {
    case 1: /* 0x9b04: delay */
        if (--u->cnt == 0) {
            if (u->envstep != 0) {
                u->state = 2;
                u->env = 0;
            } else {
                u->state = 3;
            }
        }
        break;
    case 2: { /* 0x9b40: attack ramp */
        int32_t p = (int32_t)((int16_t)a0 * (int64_t)u->env);
        int32_t nv;

        if (p < 0) {
            p += 0xffff;
        }
        a0 = (int16_t)(p >> 16);
        nv = u->env + u->envstep;
        u->env = nv;
        if (nv > 0xffff) {
            u->state = 3;
        }
        break;
    }
    case 3:
        break;
    case 4: /* 0x9b84: release hold */
        if ((uint16_t)(--u->cnt) == 0) {
            if (u->envstep != 0) {
                u->env = 0x10000;
                u->state = 5;
            } else {
                u->state = 6;
            }
        }
        break;
    case 5: { /* 0x9bc8: release ramp */
        int32_t p = (int32_t)((int16_t)a0 * (int64_t)u->env);
        int32_t nv;

        if (p < 0) {
            p += 0xffff;
        }
        a0 = (int16_t)(p >> 16);
        nv = u->env - u->envstep;
        u->env = nv;
        if (nv <= 0) {
            u->state = 6;
        }
        break;
    }
    default:
        break;
    }
    u->out = (int16_t)a0;
}

static void unit_release(P4SeUnit *u) /* 0x9fb0 */
{
    if (!u->flag) {
        return;
    }
    switch (u->state) {
    case 0:
        unit_kick(u);
        break;
    case 1:
        u->state = 6;
        break;
    case 2:
    case 3:
        if (u->delay != 0) {
            u->state = 4;
            u->cnt = u->delay;
        } else if (u->envstep != 0) {
            u->state = 5;
            u->env = 0x10000;
        } else {
            u->state = 6;
        }
        break;
    default:
        u->state = 6;
        break;
    }
}

/* ---- ramp (0xaf78 setup, 0xaed0 tick) ---- */

void p4se_ramp(P4SeVoice *v, int up, uint32_t time_ms, uint32_t value)
{
    uint32_t rate = RATE_UNITS;
    int32_t ticks = (int32_t)((time_ms << 8) / rate);
    int32_t t0 = (int32_t)((((value & 0xffffu) << 7)) / 100u);
    int32_t step;

    ticks -= 1;
    if (ticks <= 0) {
        ticks = 1;
    }
    step = (int32_t)(((uint32_t)t0 & 0xffffu) << 8) / ticks;
    if (!up) {
        step = -step;
        t0 = -t0;
    }
    v->ramp.step = step;
    v->ramp.counter = 1;
    v->ramp.state = 1;
    v->ramp.delta = (uint16_t)t0;
    v->ramp.total = ticks;
    v->ramp.base = v->ramp.val;
}

static void ramp_tick(P4SeVoice *v)
{
    if (v->ramp.state != 1) {
        return;
    }
    if ((uint32_t)v->ramp.counter < (uint32_t)v->ramp.total) {
        v->ramp.val = (uint16_t)(v->ramp.base + (uint32_t)(((uint32_t)(v->ramp.step * v->ramp.counter)) >> 8));
        v->ramp.counter++;
    } else {
        v->ramp.state = 2;
        v->ramp.val = (uint16_t)(v->ramp.base + v->ramp.delta);
        v->ramp.counter++;
    }
}

/* ---- registers ---- */

static int32_t clamp16(int32_t x)
{
    return x > 0x7fff ? 0x7fff : (x < -0x8000 ? -0x8000 : x);
}

static int32_t clamp8(int32_t x)
{
    return x > 127 ? 127 : (x < -128 ? -128 : x);
}

static void pitch_update(P4SeVoice *v) /* 0x4a24 */
{
    int32_t out = v->a.out, s0, p, f;
    int32_t tone_pitch = (int32_t)(int8_t)v->tone[5] * 128 + (int32_t)(int8_t)v->tone[6];
    uint32_t pitch;

    s0 = out >= 0 ? v->lim_up : v->lim_dn;
    p = s0 * out;
    if (p < 0) {
        p += 0x3fff;
    }
    s0 = p >> 14;
    if (v->ramp.state != 0) {
        s0 += (int16_t)v->ramp.val;
    }
    if (s0 == v->last_pitch) {
        return;
    }
    v->last_pitch = s0;
    f = tone_pitch + s0;
    pitch = p4spu_pitch_for_offset(f);
    pitch = (uint32_t)(((uint64_t)(pitch & 0xffffu) * v->ratio) >> 16);
    v->pitch = pitch >= 0x4000u ? 0x3fff : (uint16_t)pitch;
}

static uint8_t pan_gain(int32_t t) /* 0x5254 / 0x529c: t * 128 / 63 as the module's multiply-by-reciprocal */
{
    int64_t prod = (int64_t)t * (int64_t)(int32_t)0x82082083u;
    int32_t hi = (int32_t)(prod >> 32);

    return (uint8_t)(((hi + t) >> 5) - (t >> 31));
}

static void pan_set(P4SeVoice *v) /* 0x5134 */
{
    int32_t a1 = (int32_t)v->pan_arg - 0x40;
    int32_t a2, x, a3 = 1;

    v->pan_l = 0x80;
    v->pan_r = 0x80;
    v->phase = 1;
    if (a1 >= 0x40) {
        a1 = 0x3f;
    } else if (a1 < -0xbf) {
        a1 = -0xbf;
    }
    a2 = (int32_t)(int8_t)v->tone[4];
    if (v->tone[0xc] & 1) {
        /* the tone's pan and the note's pan are folded into 0..0x80; each fold across an end flips the voice's phase */
        if (a2 < 0) {
            a2 = -a2;
            a3 = 0;
        }
        a2 += a1;
        if (a2 < 0) {
            a3 ^= 1;
            a2 = -a2;
        } else if (a2 >= 0x80) {
            a3 ^= 1;
            a2 = 0x100 - a2;
        }
        a2 = a2 - 0x40 + 0x40; /* + the voice's pan offset 0x58 (0x40) */
        if (a2 < 0) {
            a3 ^= 1;
            a2 = -a2;
        } else if (a2 >= 0x80) {
            a3 ^= 1;
            a2 = 0x100 - a2;
        }
        v->phase = (uint8_t)a3;
        x = a2 - 0x40;
    } else {
        x = a1 + a2 - 0x40;
    }
    if (x > 0) {
        v->pan_l = x >= 0x3f ? 0 : pan_gain((0x3f - x) << 7);
    } else if (x < 0) {
        v->pan_r = x < -0x3e ? 0 : pan_gain((x + 0x3f) << 7);
    }
}

static void vol_update(P4SeVoice *v) /* 0x4c80 */
{
    int64_t prod;
    int32_t m = 0x100 * 0x7f, hi, q, a0, v1, lfo, l, r;

    prod = (int64_t)m * (int64_t)(int32_t)0x81020409u;
    hi = (int32_t)(prod >> 32);
    q = (hi + m) >> 6;
    v1 = q * (int32_t)v->vol_base;
    if (v1 < 0) {
        v1 += 0xff;
    }
    a0 = v1 >> 8;
    lfo = v->b.out;
    lfo = lfo * (lfo >= 0 ? v->amp_up : v->amp_dn);
    if (lfo < 0) {
        lfo += 0x7f;
    }
    lfo = (lfo >> 7) + 0x4000;
    v1 = a0 * lfo;
    if (v1 < 0) {
        v1 += 0x3fff;
    }
    v1 >>= 14;
    if (v1 < 0) {
        v1 = 0;
    }
    l = (int32_t)((uint32_t)(v->pan_l * v1) >> 7);
    if (l >= 0x4000) {
        l = 0x3fff;
    }
    r = (int32_t)((uint32_t)(v->pan_r * v1) >> 7);
    if (r >= 0x4000) {
        r = 0x3fff;
    }
    if (v->phase == 0) {
        l = -l & 0x7fff; /* 0x4e28: an inverted voice writes the negated volume */
        r = -r & 0x7fff;
    }
    v->vol_l = (uint16_t)l;
    v->vol_r = (uint16_t)r;
}

int p4se_start(P4SeVoice *v, const uint8_t *tone, int note, int vel, int pan_arg, uint32_t rate)
{
    int32_t s3;

    sine_init();
    memset(v, 0, sizeof *v);
    memcpy(v->tone, tone, P4SE_TONE_BYTES);
    v->note = (uint8_t)note;
    v->vel = (uint8_t)vel;
    v->pan_arg = (uint8_t)pan_arg;
    v->last_pitch = 0x7fffffff;
    v->ratio = (uint32_t)((((uint64_t)(rate << 16) * 0x057619f1u) >> 32) >> 10);
    /* The velocity's part in the voice, which the model leaves out: 2 is the curve of the volume (0x9884), 0x2a and 0x2b
     * are the depths at which the velocity moves the ranges of unit A and unit B (0x4e94, their product with a curve).
     * All three are 0 in every tone of the disc. The curves' centres 0x2c and 0x2d (60 on the disc) and numbers 0x2e
     * and 0x2f count only under a depth. */
    if (tone[2] != 0 || tone[0x2a] != 0 || tone[0x2b] != 0) {
        v->unsupported = 1;
    }
    if (tone[0x14] || tone[0x15] || tone[0x16] || tone[0x17]) {
        v->unsupported |= 2; /* random start phase is modelled, but not exercised by the disc */
    }
    unit_setup(&v->a, tone, 0);
    unit_setup(&v->b, tone, 1);
    v->lim_up = (int16_t)clamp16((int16_t)(tone[0x1c] | tone[0x1d] << 8));
    v->lim_dn = (int16_t)clamp16((int16_t)(tone[0x1e] | tone[0x1f] << 8));
    v->amp_up = (int8_t)clamp8((int8_t)tone[0x20]);
    v->amp_dn = (int8_t)clamp8((int8_t)tone[0x21]);
    s3 = vel == 0 ? 1 : vel;
    v->vol_base = (uint16_t)((int32_t)tone[3] * s3);
    pan_set(v);
    /* the key on tick (0x5c0c): volume, then pitch, with the units' outputs still 0 */
    vol_update(v);
    pitch_update(v);
    v->sent_l = v->vol_l;
    v->sent_r = v->vol_r;
    return v->unsupported & 1 ? -1 : 0;
}

void p4se_tick(P4SeVoice *v)
{
    unit_tick(&v->a);
    ramp_tick(v);
    pitch_update(v);
    unit_tick(&v->b);
    vol_update(v);
}

void p4se_release(P4SeVoice *v)
{
    unit_release(&v->a);
    unit_release(&v->b);
}
