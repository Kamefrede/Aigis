/* FlashEvolvingRadialEmitFans: a spell's flash. As FlashRadialEmitFans (overrides/0033a5b0.c, which comes first in the unit and has the helpers and what
 * is left out of the VU0's arithmetic), but its spokes stand upright, and its fans also turn and rise as they age. */
void FlashEvolvingRadialEmitFans(FlashEffect *effect)
{
    const FlashEvolvingRadialConfig *config = (FlashEvolvingRadialConfig *)effect->parameters;
    const u32 lastFrame = config->lastFrame;
    const u32 frame = effect->frame;
    const s32 count = config->count;
    const s32 life = config->life;
    FlashEvolvingRadialState *state;
    FlashEvolvingRadialParticle *particle;
    EffGeometryBlock *geometryBlock;
    RpGeometry *geometry;
    FlashVertex *vertices;
    u32 *colors;
    f32 innerColor[3];
    f32 outerColor[3];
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
    state = (FlashEvolvingRadialState *)effect->state;
    particle = state->particles;
    geometryBlock = state->geometryOwner;
    fadeIn = (s32)(config->fadeIn * (f32)life);
    fadeOut = (s32)(config->fadeOut * (f32)life);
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
                f32 endRadius;

                particle->angle = gEffectCircleRadians * effMiscRandFloat(0);
                particle->firstRadius = flashFanVary(config->radius, config->radiusRandomness);
                particle->secondRadius = flashFanVary(config->radius, config->radiusRandomness);
                particle->baseRadius = flashFanVary(config->startRadius, config->startRadiusRandomness);
                endRadius = flashFanVary(config->endRadius, config->endRadiusRandomness);
                particle->radiusStep = (endRadius - particle->baseRadius) / (f32)life;
                particle->verticalVelocity = flashFanVary(config->verticalVelocity, config->verticalRandomness);
                particle->angularVelocity = flashFanVary(config->angularVelocity, config->angularRandomness);
                particle->width = flashFanVary(config->width, config->sizeRandomness);
                particle->age = burst ? effMiscRand(0) % (u32)life : 0;
                births--;
            }
            continue;
        }
        if (age >= life) {
            flashFanHide(vertices, colors);
            particle->age = config->recycle ? -1 : -2;
            continue;
        }
        {
            const f32 time = (f32)age;
            const f32 drift = 0.5f * (config->sharedAcceleration * time);
            const f32 angle = time * (particle->angularVelocity + drift) + particle->angle;
            const f32 fallen = time * (config->gravity * time);
            const f32 height = time * (particle->verticalVelocity + drift) - 0.5f * fallen;
            const f32 distance = 0.0f + particle->baseRadius + particle->radiusStep * time;
            const f32 cosine = cosf(angle);
            const f32 sine = sinf(angle);
            const FlashVertex center = {cosine * distance, 0.0f + height, sine * distance};
            const FlashVertex width = {sine * particle->width, 0.0f * particle->width, -cosine * particle->width};
            const FlashVertex firstSpoke = {0.0f, particle->firstRadius, 0.0f};
            const FlashVertex secondSpoke = {0.0f, particle->secondRadius, 0.0f};

            vertices[0] = center;
            flashFanHalfRim(vertices, 0, firstSpoke, center, width);
            flashFanHalfRim(vertices, 6, secondSpoke, center, width);
            flashFanPaint(colors, innerColor, outerColor, age, life, fadeIn, fadeOut);
            particle->age = age + 1;
        }
    }
    geometry = geometryBlock->atomic->geometry;
    RpGeometryUnlock(geometry);
    if (geometryBlock->kind & EFF_GEOMETRY_KIND_MARK_MESH_DIRTY) {
        geometry->lockedSinceLastInst |= EFF_GEOMETRY_LOCK_MESH;
    }
}
