/* Whether an untextured Im2D draw blends. RenderWare's Sky driver keeps one word for it: rwRENDERSTATEVERTEXALPHAENABLE writes it, and so does every
 * mesh it draws (rtanim.c, rpworld.c: on unless the material's alpha is 255; the second pass of a material effect sets it on). The game's quads
 * that set no state of their own take what the last mesh left: the fade over a person's shadow map blends only after a model that ends in a
 * translucent mesh. A texture with alpha blends whatever the word says. */
#ifndef P4GL_QUADBLEND_H
#define P4GL_QUADBLEND_H

static inline int p4gl_mesh_leaves_blend(unsigned materialAlpha, int secondPass) { return materialAlpha != 255u || secondPass; }

static inline int p4gl_quad_blends(int textured, int left) { return textured || left; }

#endif
