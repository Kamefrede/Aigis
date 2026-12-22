/* A spell's flashes (overrides/0033a5b0.c FlashRadialEmitFans, overrides/0033b2a0.c FlashEvolvingRadialEmitFans) against the versions the decompilation's VU0 instructions become, one helper call
 * each (copied below, its instruction macros written as the calls they expand to): random effects of 0 to 40 fans, being born, alive, at their end and
 * dead, with zero, negative and large parameters. Every byte of the particles, vertices and colours, the locks and the random draws must be equal.
 * A file of recorded calls of the second (struct Record, after the 12 sines and 12 cosines) named on the command line is replayed as well.
 *
 * Build and run (from the repository root):
 *   clang -O1 -ffp-contract=off -fno-strict-aliasing -DP4PC_NATIVE_FLOAT -Iinclude tools/p3/tests/flash_fans_test.c src/vu0.c -o flash_fans_test -lm && ./flash_fans_test
 * Exit 0 = passes, 1 = a check failed. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/vu0.h"

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef float f32;

typedef struct FlashEffect { u32 frame; u8 *state; u8 *parameters; } FlashEffect;
typedef struct FlashVertex { f32 x, y, z; } FlashVertex;
typedef struct MorphTarget { FlashVertex *verts; } MorphTarget;
typedef struct RpGeometry { MorphTarget *morphTarget; u32 *preLitLum; u32 lockedSinceLastInst; } RpGeometry;
typedef struct Atomic { RpGeometry *geometry; } Atomic;
typedef struct EffGeometryBlock { Atomic *atomic; u32 kind; } EffGeometryBlock;
typedef struct FlashEvolvingRadialParticle {
    s32 age;
    f32 verticalVelocity, angularVelocity, angle;
    f32 firstRadius, secondRadius, baseRadius, radiusStep, width;
    u8 pad_0024[8];
} FlashEvolvingRadialParticle;
typedef struct FlashEvolvingRadialState { FlashEvolvingRadialParticle *particles; EffGeometryBlock *geometryOwner; } FlashEvolvingRadialState;
typedef struct FlashEvolvingRadialConfig {
    u8 prefix[0x34];
    u32 lastFrame;
    s32 count;
    u8 unused003c[8];
    f32 fadeIn, fadeOut;
    s32 life, births;
    u8 recycle, burst;
    u8 pad_0056[2];
    u32 innerColor, outerColor;
    f32 width, unused64, sizeRandomness;
    f32 radius, radiusRandomness;
    f32 startRadius, startRadiusRandomness, endRadius, endRadiusRandomness;
    f32 angularVelocity, angularRandomness, sharedAcceleration;
    f32 verticalVelocity, verticalRandomness, gravity;
} FlashEvolvingRadialConfig;
typedef struct FlashRadialParticle { s32 age; f32 velocity, angle, firstRadius, secondRadius, baseRadius, width; } FlashRadialParticle;
typedef struct FlashRadialState { FlashRadialParticle *particles; EffGeometryBlock *geometryOwner; } FlashRadialState;
typedef struct FlashRadialConfig {
    u8 prefix[0x34];
    u32 lastFrame;
    s32 count;
    u8 unused003c[8];
    f32 fadeIn, fadeOut;
    s32 life, births;
    u8 recycle, burst;
    u8 pad_0056[2];
    u32 innerColor, outerColor;
    f32 width, unused64, sizeRandomness;
    f32 radius, radiusRandomness, baseRadius, baseRandomness, velocity, velocityRandomness, acceleration;
    u8 reverse;
    u8 pad_0089[3];
} FlashRadialConfig;
typedef union EffectVuVector { f32 lane[4]; } EffectVuVector;

enum { MAX_FANS = 512, MDL_EFFECT_LOCK_VERTICES = 2, MDL_EFFECT_LOCK_PRELIGHT = 8, EFF_GEOMETRY_KIND_MARK_MESH_DIRTY = 4, EFF_GEOMETRY_LOCK_MESH = 1 };

typedef struct Record {
    u32 frame;
    FlashEvolvingRadialConfig config;
    FlashEvolvingRadialParticle particles[MAX_FANS];
} Record;

static u32 gEffectCircleSinBits[12], gEffectCircleCosBits[12];
static f32 gEffectCircleRadians = 6.2831855f;
static const EffectVuVector gEffectVuOnes = {{1.0f, 1.0f, 1.0f, 1.0f}};
static EffectVuVector gEffectVuResult;
static u32 randomState, draws, locks;

static u32 next(void)
{
    randomState = randomState * 1664525u + 1013904223u;
    draws++;
    return randomState >> 8;
}
static f32 effMiscRandFloat(int unused) { (void)unused; return (f32)(next() & 0xFFFF) / 65536.0f; }
static u32 effMiscRand(int unused) { (void)unused; return next(); }
static void RpGeometryLock(RpGeometry *geometry, u32 flags) { (void)geometry; locks = locks * 31 + flags; }
static void RpGeometryUnlock(RpGeometry *geometry) { (void)geometry; locks = locks * 31 + 1; }

#include "../../../overrides/0033a5b0.c"
#include "../../../overrides/0033b2a0.c"

static void scale(int reg, f32 value) { p4_vu0_set_xf(2, value); p4_vu0_mul(reg, P4_VU_XYZW, reg, 2, P4_VU_BC_X); }

static void unpack(EffectVuVector *out, u32 word)
{
    P4Mmi128 lanes = p4_vu0_word_bytes_to_lanes(word);

    p4_vu0_qmtc2(10, &lanes);
    p4_vu0_itof(10, P4_VU_XYZW, 10);
    scale(10, 0.003921569f);
    p4_vu0_sqc2(out, 10);
}

/* the centre is in vf12 */
static void helperRimAndColors(FlashVertex *vertices, u32 *colors, const EffectVuVector *first, const EffectVuVector *second, const EffectVuVector *width,
                               const EffectVuVector *innerColor, const EffectVuVector *outerColor, s32 age, s32 life, s32 fadeIn, s32 fadeOut)
{
    f32 fade;
    s32 vertex;

    p4_vu0_sqc2(&gEffectVuResult, 12);
    memcpy(&vertices[0], &gEffectVuResult, sizeof *vertices);
    for (vertex = 0; vertex < 12; vertex++) {
        f32 sine, cosine;

        memcpy(&sine, &gEffectCircleSinBits[vertex], 4);
        memcpy(&cosine, &gEffectCircleCosBits[vertex], 4);
        p4_vu0_lqc2(10, vertex < 6 ? first : second);
        scale(10, sine);
        p4_vu0_add(10, P4_VU_XYZW, 10, 12, P4_VU_NOBC);
        p4_vu0_lqc2(11, width);
        scale(11, cosine);
        p4_vu0_add(10, P4_VU_XYZW, 10, 11, P4_VU_NOBC);
        p4_vu0_sqc2(&gEffectVuResult, 10);
        memcpy(&vertices[vertex + 1], &gEffectVuResult, sizeof *vertices);
    }
    if (age < fadeIn) {
        fade = (f32)age / (f32)fadeIn;
    } else if (age > fadeOut) {
        fade = (f32)(life - age) / (f32)(life - fadeOut);
    } else {
        fade = 1.0f;
    }
    p4_vu0_lqc2(11, &gEffectVuOnes);
    scale(11, fade);
    p4_vu0_lqc2(10, outerColor);
    p4_vu0_mul(10, P4_VU_XYZW, 10, 11, P4_VU_NOBC);
    colors[1] = p4_vu0_pack_vf10_255();
    for (vertex = 2; vertex <= 12; vertex++) {
        colors[vertex] = colors[1];
    }
    p4_vu0_lqc2(10, innerColor);
    p4_vu0_mul(10, P4_VU_XYZW, 10, 11, P4_VU_NOBC);
    colors[0] = p4_vu0_pack_vf10_255() | ((u32)(255.0f * fade) << 24);
}

static void helperFan(const FlashEvolvingRadialConfig *config, FlashEvolvingRadialParticle *particle, FlashVertex *vertices, u32 *colors,
                      const EffectVuVector *innerColor, const EffectVuVector *outerColor, s32 fadeIn, s32 fadeOut)
{
    const s32 age = particle->age, life = config->life;
    const f32 time = (f32)age;
    const f32 offset = 0.5f * (config->sharedAcceleration * time);
    EffectVuVector first = {{0, 0, 0, 1}}, second = {{0, 0, 0, 1}}, direction = {{0, 0, 0, 0}}, width;
    f32 phase, height, falling, fallen, distance, x, z;

    phase = time * (particle->angularVelocity + offset);
    phase += particle->angle;
    height = time * (particle->verticalVelocity + offset);
    falling = config->gravity * time;
    fallen = time * falling;
    height = height - 0.5f * fallen;
    distance = 0.0f + particle->baseRadius + particle->radiusStep * time;
    first.lane[1] = particle->firstRadius;
    second.lane[1] = particle->secondRadius;
    p4_vu0_lqc2(10, &gEffectVuOnes);
    scale(10, particle->width);
    p4_vu0_sqc2(&width, 10);
    direction.lane[0] = cosf(phase);
    direction.lane[2] = sinf(phase);
    p4_vu0_lqc2(10, &direction);
    p4_vu0_move(12, P4_VU_XYZW, 10);
    scale(10, distance);
    p4_vu0_set_xf(2, height);
    p4_vu0_add(10, P4_VU_Y, 0, 2, P4_VU_BC_X);
    p4_vu0_move(2, P4_VU_XYZW, 10);
    p4_vu0_move(10, P4_VU_XYZW, 12);
    p4_vu0_move(12, P4_VU_XYZW, 2);
    x = p4pc_vu0.vf[10].f[0];
    z = p4pc_vu0.vf[10].f[2];
    p4pc_vu0.vf[10].f[0] = z;
    p4pc_vu0.vf[10].f[2] = -x;
    p4_vu0_lqc2(11, &width);
    p4_vu0_mul(10, P4_VU_XYZW, 10, 11, P4_VU_NOBC);
    p4_vu0_sqc2(&width, 10);
    helperRimAndColors(vertices, colors, &first, &second, &width, innerColor, outerColor, age, life, fadeIn, fadeOut);
    particle->age = age + 1;
}

static void helperEmitFans(FlashEffect *effect)
{
    FlashEvolvingRadialConfig *config = (FlashEvolvingRadialConfig *)effect->parameters;
    FlashEvolvingRadialState *state = (FlashEvolvingRadialState *)effect->state;
    FlashEvolvingRadialParticle *particle = state->particles;
    RpGeometry *geometry = state->geometryOwner->atomic->geometry;
    FlashVertex *vertices = geometry->morphTarget->verts;
    u32 *colors = geometry->preLitLum;
    const s32 life = config->life;
    EffectVuVector innerColor, outerColor;
    s32 fadeIn, fadeOut, firstFrame, births, index, vertex;

    if ((config->lastFrame < effect->frame && config->lastFrame != 0) || life == 0) {
        return;
    }
    fadeIn = (s32)(config->fadeIn * (f32)life);
    fadeOut = (s32)(config->fadeOut * (f32)life);
    firstFrame = config->burst != 0 && effect->frame == 0;
    births = firstFrame ? config->count : config->births;
    RpGeometryLock(geometry, MDL_EFFECT_LOCK_VERTICES | MDL_EFFECT_LOCK_PRELIGHT);
    unpack(&innerColor, config->innerColor & 0x00ffffff);
    unpack(&outerColor, config->outerColor & 0x00ffffff);
    for (index = 0; index < config->count; index++, particle++, vertices += 13, colors += 13) {
        const s32 age = particle->age;

        if (age == -2) {
            continue;
        }
        if (age == -1) {
            if (births != 0) {
                f32 factor, endpoint, spread, rest;

                particle->angle = gEffectCircleRadians * effMiscRandFloat(0);
                spread = config->radiusRandomness;
                rest = 1.0f - spread;
                factor = 0.0f + rest + spread * effMiscRandFloat(0);
                particle->firstRadius = config->radius * factor;
                factor = 0.0f + rest + spread * effMiscRandFloat(0);
                particle->secondRadius = config->radius * factor;
                spread = config->startRadiusRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                rest = config->startRadius * factor;
                spread = config->endRadiusRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                endpoint = config->endRadius * factor;
                particle->baseRadius = rest;
                particle->radiusStep = (endpoint - rest) / (f32)life;
                spread = config->verticalRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                particle->verticalVelocity = config->verticalVelocity * factor;
                spread = config->angularRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                particle->angularVelocity = config->angularVelocity * factor;
                spread = config->sizeRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                particle->width = config->width * factor;
                particle->age = firstFrame ? (s32)(effMiscRand(0) % (u32)life) : 0;
                births--;
            }
            continue;
        }
        if (age >= life) {
            for (vertex = 0; vertex < 13; vertex++) {
                vertices[vertex] = (FlashVertex){0.0f, 0.0f, 0.0f};
                colors[vertex] = 0;
            }
            particle->age = config->recycle ? -1 : -2;
        } else {
            helperFan(config, particle, vertices, colors, &innerColor, &outerColor, fadeIn, fadeOut);
        }
    }
    RpGeometryUnlock(geometry);
    if (state->geometryOwner->kind & EFF_GEOMETRY_KIND_MARK_MESH_DIRTY) {
        geometry->lockedSinceLastInst |= EFF_GEOMETRY_LOCK_MESH;
    }
}

static void helperRadialFan(const FlashRadialConfig *config, FlashRadialParticle *particle, FlashVertex *vertices, u32 *colors,
                      const EffectVuVector *innerColor, const EffectVuVector *outerColor, s32 fadeIn, s32 fadeOut, s32 ageStep)
{
    const s32 age = particle->age, life = config->life;
    const f32 acceleration = config->acceleration;
    EffectVuVector first, second, direction = {{0, 0, 0, 0}}, width;
    f32 time = (f32)age, distance, x, z;

    if (acceleration < 0.0f) {
        f32 maximumTime = 0.5f * (-particle->velocity / (0.5f * acceleration));
        if (!(time <= maximumTime)) {
            time = maximumTime;
        }
    }
    distance = time * (0.0f + particle->velocity + 0.5f * (acceleration * time));
    distance += particle->baseRadius;
    p4_vu0_lqc2(10, &gEffectVuOnes);
    scale(10, particle->width);
    p4_vu0_sqc2(&width, 10);
    direction.lane[0] = cosf(particle->angle);
    direction.lane[2] = sinf(particle->angle);
    p4_vu0_lqc2(10, &direction);
    p4_vu0_move(12, P4_VU_XYZW, 10);
    scale(10, particle->firstRadius);
    p4_vu0_move(11, P4_VU_XYZW, 12);
    p4_vu0_sqc2(&first, 10);
    scale(11, particle->secondRadius);
    p4_vu0_sqc2(&second, 11);
    p4_vu0_move(10, P4_VU_XYZW, 12);
    scale(10, distance);
    p4_vu0_move(2, P4_VU_XYZW, 10);
    p4_vu0_move(10, P4_VU_XYZW, 12);
    p4_vu0_move(12, P4_VU_XYZW, 2);
    x = p4pc_vu0.vf[10].f[0];
    z = p4pc_vu0.vf[10].f[2];
    p4pc_vu0.vf[10].f[0] = z;
    p4pc_vu0.vf[10].f[2] = -x;
    p4_vu0_lqc2(11, &width);
    p4_vu0_mul(10, P4_VU_XYZW, 10, 11, P4_VU_NOBC);
    p4_vu0_sqc2(&width, 10);
    helperRimAndColors(vertices, colors, &first, &second, &width, innerColor, outerColor, age, life, fadeIn, fadeOut);
    particle->age = age + ageStep;
}

static void helperEmitRadialFans(FlashEffect *effect)
{
    FlashRadialConfig *config = (FlashRadialConfig *)effect->parameters;
    FlashRadialState *state = (FlashRadialState *)effect->state;
    FlashRadialParticle *particle = state->particles;
    RpGeometry *geometry = state->geometryOwner->atomic->geometry;
    FlashVertex *vertices = geometry->morphTarget->verts;
    u32 *colors = geometry->preLitLum;
    const s32 life = config->life;
    EffectVuVector innerColor, outerColor;
    s32 fadeIn, fadeOut, firstFrame, births, index, vertex;

    if ((config->lastFrame < effect->frame && config->lastFrame != 0) || life == 0) {
        return;
    }
    fadeIn = (s32)((config->reverse ? 1.0f - config->fadeOut : config->fadeIn) * (f32)life);
    fadeOut = (s32)((config->reverse ? 1.0f - config->fadeIn : config->fadeOut) * (f32)life);
    firstFrame = config->burst != 0 && effect->frame == 0;
    births = firstFrame ? config->count : config->births;
    RpGeometryLock(geometry, MDL_EFFECT_LOCK_VERTICES | MDL_EFFECT_LOCK_PRELIGHT);
    unpack(&innerColor, config->innerColor & 0x00ffffff);
    unpack(&outerColor, config->outerColor & 0x00ffffff);
    for (index = 0; index < config->count; index++, particle++, vertices += 13, colors += 13) {
        const s32 age = particle->age;

        if (age == -2) {
            continue;
        }
        if (age == -1) {
            if (births != 0) {
                f32 factor, spread, rest;

                particle->angle = gEffectCircleRadians * effMiscRandFloat(0);
                spread = config->radiusRandomness;
                rest = 1.0f - spread;
                factor = 0.0f + rest + spread * effMiscRandFloat(0);
                particle->firstRadius = config->radius * factor;
                factor = 0.0f + rest + spread * effMiscRandFloat(0);
                particle->secondRadius = config->radius * factor;
                spread = config->baseRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                particle->baseRadius = config->baseRadius * factor;
                spread = config->velocityRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                particle->velocity = config->velocity * factor;
                spread = config->sizeRandomness;
                factor = 0.0f + (1.0f - spread) + spread * effMiscRandFloat(0);
                particle->width = config->width * factor;
                particle->age = firstFrame ? (s32)(effMiscRand(0) % (u32)life) : config->reverse ? life : 0;
                births--;
            }
            continue;
        }
        if (age == (config->reverse ? 0 : life)) {
            for (vertex = 0; vertex < 13; vertex++) {
                vertices[vertex] = (FlashVertex){0.0f, 0.0f, 0.0f};
                colors[vertex] = 0;
            }
            particle->age = config->recycle ? -1 : -2;
        } else {
            helperRadialFan(config, particle, vertices, colors, &innerColor, &outerColor, fadeIn, fadeOut, config->reverse ? -1 : 1);
        }
    }
    RpGeometryUnlock(geometry);
    if (state->geometryOwner->kind & EFF_GEOMETRY_KIND_MARK_MESH_DIRTY) {
        geometry->lockedSinceLastInst |= EFF_GEOMETRY_LOCK_MESH;
    }
}

typedef struct Output {
    FlashEvolvingRadialParticle particles[MAX_FANS];
    FlashVertex vertices[MAX_FANS * 13];
    u32 colors[MAX_FANS * 13];
    u32 locked, locks, draws, random;
} Output;

static void run(void (*emit)(FlashEffect *), const Record *record, u32 kind, u32 seed, Output *out)
{
    MorphTarget morph = {out->vertices};
    RpGeometry geometry = {&morph, out->colors, 0};
    Atomic atomic = {&geometry};
    EffGeometryBlock block = {&atomic, kind};
    FlashEvolvingRadialState state = {out->particles, &block};
    FlashEffect effect = {record->frame, (u8 *)&state, (u8 *)&record->config};

    memset(out, 0xA5, sizeof *out);
    memcpy(out->particles, record->particles, sizeof out->particles);
    randomState = seed;
    draws = locks = 0;
    emit(&effect);
    out->locked = geometry.lockedSinceLastInst;
    out->locks = locks;
    out->draws = draws;
    out->random = randomState;
}

static unsigned long long liveFans, calls;

/* The same numbers as an effect of the other kind: its config has other names for the same places, its particles are shorter. */
static const Record *asRadial(const Record *record)
{
    static Record radial;
    FlashRadialParticle *particles = (FlashRadialParticle *)radial.particles;
    s32 i;

    radial = *record;
    for (i = 0; i < record->config.count; i++) {
        const FlashEvolvingRadialParticle *p = &record->particles[i];

        particles[i] = (FlashRadialParticle){p->age, p->verticalVelocity, p->angle, p->firstRadius, p->secondRadius, p->baseRadius, p->width};
    }
    return &radial;
}

static int differs(Record *record, u32 kind, u32 seed)
{
    static Output old, new;
    s32 i;

    run(helperEmitFans, record, kind, seed, &old);
    run(FlashEvolvingRadialEmitFans, record, kind, seed, &new);
    calls++;
    for (i = 0; i < record->config.count; i++) {
        liveFans += record->particles[i].age >= 0 && record->particles[i].age < record->config.life;
    }
    if (memcmp(&old, &new, sizeof old) == 0) {
        const Record *radial = asRadial(record);

        run(helperEmitRadialFans, radial, kind, seed, &old);
        run(FlashRadialEmitFans, radial, kind, seed, &new);
    }
    if (memcmp(&old, &new, sizeof old) == 0) {
        return 0;
    }
    for (i = 0; ((u8 *)&old)[i] == ((u8 *)&new)[i]; i++) {
    }
    fprintf(stderr, "flash_fans_test: FAIL call %llu: byte %d differs (%02x / %02x)\n", calls, i, ((u8 *)&old)[i], ((u8 *)&new)[i]);
    return 1;
}

static u32 pick(u32 n) { return (u32)rand() % n; }
static f32 unit(void) { return pick(5) == 0 ? (f32)pick(2) : (f32)pick(10001) / 10000.0f; }
static f32 amount(void)
{
    static const f32 sizes[] = {0.0f, -0.0f, 0.001f, 1.0f, 30.0f, 1000.0f, 1e6f};
    const f32 value = sizes[pick(7)] * (0.5f + unit());

    return pick(3) == 0 ? -value : value;
}

static void randomRecord(Record *record)
{
    FlashEvolvingRadialConfig *c = &record->config;
    s32 i;

    memset(record, 0, sizeof *record);
    record->frame = pick(4) == 0 ? 0 : pick(80);
    c->lastFrame = pick(3) == 0 ? pick(80) : 0;
    c->count = (s32)pick(41);
    c->life = pick(50) == 0 ? 0 : 1 + (s32)pick(60);
    c->births = (s32)pick(10);
    c->fadeIn = unit();
    c->fadeOut = unit();
    c->recycle = (u8)pick(2);
    c->burst = (u8)pick(2);
    c->innerColor = (u32)rand() * 2u + pick(2);
    c->outerColor = (u32)rand() * 2u + pick(2);
    c->width = amount();
    c->sizeRandomness = unit();
    c->radius = amount();
    c->radiusRandomness = unit();
    c->startRadius = amount();
    c->startRadiusRandomness = unit();
    c->endRadius = amount();
    c->endRadiusRandomness = unit();
    c->angularVelocity = amount() / 1000.0f;
    c->angularRandomness = unit();
    c->sharedAcceleration = amount() / 1000.0f;
    c->verticalVelocity = amount();
    c->verticalRandomness = unit();
    c->gravity = amount();
    for (i = 0; i < c->count; i++) {
        FlashEvolvingRadialParticle *p = &record->particles[i];

        p->age = (s32)pick((u32)c->life + 3) - 2;
        p->verticalVelocity = amount();
        p->angularVelocity = amount() / 1000.0f;
        p->angle = pick(5) == 0 ? 0.0f : 6.2831855f * unit();
        p->firstRadius = amount();
        p->secondRadius = amount();
        p->baseRadius = amount();
        p->radiusStep = amount();
        p->width = amount();
    }
}

int main(int argc, char **argv)
{
    static Record record;
    unsigned long long randomCalls;
    int i, failed = 0;

    for (i = 0; i < 12; i++) {
        const f32 sine = (f32)sin(i * 3.14159265358979323846 / 6.0), cosine = (f32)cos(i * 3.14159265358979323846 / 6.0);

        memcpy(&gEffectCircleSinBits[i], &sine, 4);
        memcpy(&gEffectCircleCosBits[i], &cosine, 4);
    }
    srand(1);
    for (i = 0; i < 20000 && failed < 8; i++) {
        randomRecord(&record);
        failed += differs(&record, pick(2) ? EFF_GEOMETRY_KIND_MARK_MESH_DIRTY : 0, (u32)rand());
    }
    randomCalls = calls;
    printf("flash_fans_test: %llu random calls, %llu live fans\n", randomCalls, liveFans);
    if (argc > 1) {
        FILE *file = fopen(argv[1], "rb");

        liveFans = 0;
        if (file == NULL || fread(gEffectCircleSinBits, 48, 1, file) != 1 || fread(gEffectCircleCosBits, 48, 1, file) != 1) {
            fprintf(stderr, "flash_fans_test: cannot read %s\n", argv[1]);
            return 1;
        }
        while (failed < 8 && fread(&record, sizeof record, 1, file) == 1) {
            failed += differs(&record, 0, (u32)calls);
        }
        fclose(file);
        printf("flash_fans_test: %llu recorded calls, %llu live fans\n", calls - randomCalls, liveFans);
    }
    if (failed == 0) {
        printf("flash_fans_test: every byte equal\n");
    }
    return failed != 0;
}
