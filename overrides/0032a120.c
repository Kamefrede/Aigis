/* mdlEffectSamplePackedColor: a particle's colour at a frame of its life, from the colour keys, and its alpha from the opacity keys.
 *
 * Retail mixes the two colours with VU0 vector instructions, which cost a helper's loads, clamps and stores each here (include/p4pc/vu0.h). This does the
 * same float operations in the same order on the three lanes that are kept: the packed word's alpha is masked off. A particle at the very end of a
 * segment of no length gives a blend of 0 / 0, which the helpers turn into black. tools/p3/tests/effect_color_test.c compares both. */
static inline u32 effectKeyColorChannel(u32 start, u32 end, f32 startWeight, f32 endWeight)
{
    const f32 normalization = 0.003921569f;
    const f32 mixed = (f32)(s32)(start & 0xFF) * normalization * startWeight + (f32)(s32)(end & 0xFF) * normalization * endWeight;

    return (u32)(s32)(mixed * 255.0f) & 0xFF;
}

static inline u32 effectKeyColorMix(u32 start, u32 end, f32 blend)
{
    const f32 startWeight = 1.0f - blend;

    if (blend != blend) {
        return 0;
    }
    return effectKeyColorChannel(start, end, startWeight, blend) | effectKeyColorChannel(start >> 8, end >> 8, startWeight, blend) << 8 |
           effectKeyColorChannel(start >> 16, end >> 16, startWeight, blend) << 16;
}

s32 mdlEffectSamplePackedColor(const EffectPackedColorKeys *colors, const EffectPackedOpacityKeys *opacityKeys, s32 frame, s32 duration)
{
    u32 mixedColor;
    f32 blend;
    f32 durationFloat;
    f32 scaledAlpha;
    f32 alphaFloat;
    f32 opacity;
    s32 baseAlpha;
    s32 alpha;
    s32 endColor;
    s32 startColor;
    u8 mode;
    f32 segmentSpan;
    s32 endFrame;
    s32 startFrame;

    if (duration == 0) {
        return (s32)((colors->startColor & 0xFFFFFFU) |
                     (opacityKeys->alpha << 24));
    }
    durationFloat = (f32)duration;
    mode = colors->mode;
    switch (mode) {
    case 0:
        startColor = (s32)colors->startColor;
        endColor = (s32)colors->endColor;
        blend = (f32)frame / durationFloat;
        break;
    case EFF_COLOR_START_MIDDLE_END:
        endFrame = (s32)(colors->firstFraction * durationFloat);
        if (frame < endFrame) {
            startColor = (s32)colors->startColor;
            endColor = (s32)colors->firstMiddleColor;
            blend = (f32)frame / (f32)endFrame;
        } else {
            startColor = (s32)colors->firstMiddleColor;
            endColor = (s32)colors->endColor;
            segmentSpan = (f32)(duration - endFrame);
            blend = (f32)(frame - endFrame) / segmentSpan;
        }
        break;
    case 2:
        startFrame = (s32)(colors->firstFraction * durationFloat);
        if (frame < startFrame) {
            startColor = (s32)colors->startColor;
            endColor = (s32)colors->firstMiddleColor;
            blend = (f32)frame / (f32)startFrame;
        } else {
            endFrame = (s32)(colors->secondFraction * durationFloat);
            if (frame < endFrame) {
                startColor = (s32)colors->firstMiddleColor;
                endColor = (s32)colors->secondMiddleColor;
                segmentSpan = (f32)(endFrame - startFrame);
                blend = (f32)(frame - startFrame) / segmentSpan;
            } else {
                startColor = (s32)colors->secondMiddleColor;
                endColor = (s32)colors->endColor;
                segmentSpan = (f32)(duration - endFrame);
                blend = (f32)(frame - endFrame) / segmentSpan;
            }
        }
        break;
    default:
        startColor = (s32)colors->startColor;
        endColor = (s32)colors->endColor;
        blend = 0.0f;
        break;
    }
    opacity = 1.0f; /* Full alpha between the two independently configured ramps. */
    mixedColor = effectKeyColorMix((u32)startColor, (u32)endColor, blend);
    {
        s32 fadeIn = (s32)(opacityKeys->fadeInFraction * durationFloat);
        s32 fadeOut = (s32)(opacityKeys->fadeOutFraction * durationFloat);
        opacity = mdlEffectColorOpacity(frame, duration, fadeIn, fadeOut, opacity);
    }
    baseAlpha = (s32)opacityKeys->alpha;
    alphaFloat = (f32)(u32)baseAlpha;
    scaledAlpha = alphaFloat * opacity;
    alpha = (s32)(u32)scaledAlpha;
    return (s32)(mixedColor | ((u32)alpha << 24));
}
