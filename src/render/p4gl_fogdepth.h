/* The depth a vertex is fogged by, as both renderers' vertex programs work it out from its clip position. RenderWare's Sky driver sets one
 * linear fog for every camera, from its fog plane to its far plane (FUN_004eec20), and the distance is the camera depth. In a perspective
 * camera that is the clip w. In a parallel one (the field's shadow cameras) w is 1 everywhere, and the depth is linear in the clip z. */
#ifndef P4GL_FOGDEPTH_H
#define P4GL_FOGDEPTH_H

/* fog: the start, the end and the share of z such that a vertex has the factor (end - (w + z * share)) / (end - start). The constant part of a
 * parallel camera's depth is taken from both planes, so that a perspective camera keeps its planes and its w to the bit. */
static inline void p4gl_fog_planes(int parallel, float nearPlane, float farPlane, float start, float end, float fog[3])
{
    const float beyondW = parallel ? (farPlane + nearPlane) / 2.0f - 1.0f : 0.0f;
    fog[0] = start - beyondW;
    fog[1] = end - beyondW;
    fog[2] = parallel ? (farPlane - nearPlane) / 2.0f : 0.0f;
}

#endif
