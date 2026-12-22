/* FlashRadialEmitFans: a spell's flash. Every live particle is a fan of 12 triangles: a centre `distance` out along its angle, and a rim of 12 points
 * around it, `width` wide along the tangent and firstRadius (first half) or secondRadius (second half) long outwards.
 *
 * Retail computes each point with VU0 vector instructions, which cost a helper call each here (include/p4pc/vu0.h). This does the same float operations in
 * the same order, lane by lane, with no operation on the unused w lane. The products with zero stay: they choose the sign of a zero coordinate. What the
 * helpers add is left out, as no operand of a fan comes near it: infinities clamped to FLT_MAX, NaN and denormal results made +0. Retail's fans never use
 * the accumulator. tools/p3/tests/flash_fans_test.c compares both fans with the helper versions.
 *
 * The helpers also serve overrides/0033b2a0.c, further down the same unit. */
static inline f32 flashFanVary(f32 value, f32 spread)
{
    return value * (0.0f + (1.0f - spread) + spread * effMiscRandFloat(0));
}

static inline u32 flashFanColor(const f32 color[3], f32 fade)
{
    const u32 red = (u32)(s32)(color[0] * fade * 255.0f) & 0xFF;
    const u32 green = (u32)(s32)(color[1] * fade * 255.0f) & 0xFF;
    const u32 blue = (u32)(s32)(color[2] * fade * 255.0f) & 0xFF;

    return red | green << 8 | blue << 16;
}

static inline void flashFanUnpackColor(f32 color[3], u32 packed)
{
    const f32 normalization = 0.003921569f;

    color[0] = (f32)(s32)(packed & 0xFF) * normalization;
    color[1] = (f32)(s32)(packed >> 8 & 0xFF) * normalization;
    color[2] = (f32)(s32)(packed >> 16 & 0xFF) * normalization;
}

/* Rim points first to first + 5: the centre, a spoke times the point's sine and the width times its cosine. */
static inline void flashFanHalfRim(FlashVertex *vertices, s32 first, FlashVertex spoke, FlashVertex center, FlashVertex width)
{
    const f32 *sines = (const f32 *)gEffectCircleSinBits;
    const f32 *cosines = (const f32 *)gEffectCircleCosBits;
    s32 point;

    for (point = first; point < first + 6; point++) {
        vertices[point + 1].x = spoke.x * sines[point] + center.x + width.x * cosines[point];
        vertices[point + 1].y = spoke.y * sines[point] + center.y + width.y * cosines[point];
        vertices[point + 1].z = spoke.z * sines[point] + center.z + width.z * cosines[point];
    }
}

static inline void flashFanPaint(u32 *colors, const f32 innerColor[3], const f32 outerColor[3], s32 age, s32 life, s32 fadeIn, s32 fadeOut)
{
    f32 fade = 1.0f;
    u32 outer;
    s32 vertex;

    if (age < fadeIn) {
        fade = (f32)age / (f32)fadeIn;
    } else if (age > fadeOut) {
        fade = (f32)(life - age) / (f32)(life - fadeOut);
    }
    outer = flashFanColor(outerColor, fade);
    for (vertex = 1; vertex <= 12; vertex++) {
        colors[vertex] = outer;
    }
    colors[0] = flashFanColor(innerColor, fade) | (u32)(255.0f * fade) << 24;
}

static inline void flashFanHide(FlashVertex *vertices, u32 *colors)
{
    s32 vertex;

    for (vertex = 0; vertex < 13; vertex++) {
        vertices[vertex].x = 0.0f;
        vertices[vertex].y = 0.0f;
        vertices[vertex].z = 0.0f;
        colors[vertex] = 0;
    }
}

void FlashRadialEmitFans(FlashEffect *effect)
{
    const FlashRadialConfig *config = (FlashRadialConfig *)effect->parameters;
    const u32 lastFrame = config->lastFrame;
    const u32 frame = effect->frame;
    const s32 count = config->count;
    const s32 life = config->life;
    FlashRadialState *state;
    FlashRadialParticle *particle;
    EffGeometryBlock *geometryBlock;
    RpGeometry *geometry;
    FlashVertex *vertices;
    u32 *colors;
    f32 innerColor[3];
    f32 outerColor[3];
    s32 firstAge;
    s32 lastAge;
    s32 ageStep;
    s32 fadeIn;
    s32 fadeOut;
    s32 burst;
    s32 births;
    s32 index;

    if (lastFrame < frame && lastFrame != 0) {
        return;
    }
    if (life == 0) {
        return;
    }
    state = (FlashRadialState *)effect->state;
    particle = state->particles;
    geometryBlock = state->geometryOwner;
    if (config->reverse) {
        firstAge = life;
        lastAge = 0;
        ageStep = -1;
        fadeIn = (s32)((1.0f - config->fadeOut) * (f32)life);
        fadeOut = (s32)((1.0f - config->fadeIn) * (f32)life);
    } else {
        firstAge = 0;
        lastAge = life;
        ageStep = 1;
        fadeIn = (s32)(config->fadeIn * (f32)life);
        fadeOut = (s32)(config->fadeOut * (f32)life);
    }
    burst = config->burst != 0 && frame == 0;
    births = burst ? count : config->births;
    RpGeometryLock(geometryBlock->atomic->geometry, (MDL_EFFECT_LOCK_VERTICES | MDL_EFFECT_LOCK_PRELIGHT));
    vertices = (FlashVertex *)geometryBlock->atomic->geometry->morphTarget->verts;
    colors = (u32 *)geometryBlock->atomic->geometry->preLitLum;
    flashFanUnpackColor(innerColor, config->innerColor);
    flashFanUnpackColor(outerColor, config->outerColor);
    for (index = 0; index < count; index++, particle++, vertices += 13, colors += 13) {
        const s32 age = particle->age;

        if (age == -2) {
            continue;
        }
        if (age == -1) {
            if (births != 0) {
                particle->angle = gEffectCircleRadians * effMiscRandFloat(0);
                particle->firstRadius = flashFanVary(config->radius, config->radiusRandomness);
                particle->secondRadius = flashFanVary(config->radius, config->radiusRandomness);
                particle->baseRadius = flashFanVary(config->baseRadius, config->baseRandomness);
                particle->velocity = flashFanVary(config->velocity, config->velocityRandomness);
                particle->width = flashFanVary(config->width, config->sizeRandomness);
                particle->age = burst ? effMiscRand(0) % (u32)life : firstAge;
                births--;
            }
            continue;
        }
        if (age == lastAge) {
            flashFanHide(vertices, colors);
            particle->age = config->recycle ? -1 : -2;
            continue;
        }
        {
            const f32 acceleration = config->acceleration;
            const f32 cosine = cosf(particle->angle);
            const f32 sine = sinf(particle->angle);
            f32 time = (f32)age;
            f32 distance;
            FlashVertex center;
            const FlashVertex width = {sine * particle->width, 0.0f * particle->width, -cosine * particle->width};
            const FlashVertex firstSpoke = {cosine * particle->firstRadius, 0.0f * particle->firstRadius, sine * particle->firstRadius};
            const FlashVertex secondSpoke = {cosine * particle->secondRadius, 0.0f * particle->secondRadius, sine * particle->secondRadius};

            if (acceleration < 0.0f) {
                const f32 stopTime = 0.5f * (-particle->velocity / (0.5f * acceleration));

                if (!(time <= stopTime)) {
                    time = stopTime;
                }
            }
            distance = time * (0.0f + particle->velocity + 0.5f * (acceleration * time)) + particle->baseRadius;
            center.x = cosine * distance;
            center.y = 0.0f * distance;
            center.z = sine * distance;
            vertices[0] = center;
            flashFanHalfRim(vertices, 0, firstSpoke, center, width);
            flashFanHalfRim(vertices, 6, secondSpoke, center, width);
            flashFanPaint(colors, innerColor, outerColor, age, life, fadeIn, fadeOut);
            particle->age = age + ageStep;
        }
    }
    geometry = geometryBlock->atomic->geometry;
    RpGeometryUnlock(geometry);
    if (geometryBlock->kind & EFF_GEOMETRY_KIND_MARK_MESH_DIRTY) {
        geometry->lockedSinceLastInst |= EFF_GEOMETRY_LOCK_MESH;
    }
}
