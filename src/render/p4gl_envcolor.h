/* The vertex colour of the RpMatFX environment-map pass (draw_env_pass, p4gl_atomic.c), in units of the GS's 0x80 = 1.0: the effect's coefficient times the colour
 * the material's first pass is drawn with. Retail's PS2 pipe (the bike's rigid mesh and Erebus' skinned one alike: env material setup 0x0046CD90) converts the
 * material colour for VU address 0x3FC with the factor 0x3B011B50 (about 1/508) per step of the byte for a textured material and 1/255 for an untextured one
 * (0x0046D0B4..0x0046D0E0, the call to 0x0049CAB0), so the GS vertex colour is coefficient x material x 0.50235 with a texture and coefficient x material without.
 * PCSX2 GS dumps: the motorbike in the Tartarus entrance (coefficient 0.2) draws its untextured bababa parts with 252525 and textured white ones with 191919; Erebus'
 * model in a retail battle draws material f4f4ef as 7a7a78 and, in the env pass (coefficient 0.8), as 626260; in its planar shadow, where the material is black, the
 * env pass is drawn black (00000050) and adds nothing. Those parts are lit to full white. In general the first pass's colour is the material's times the lit vertex
 * colour, prelit plus lights, up to 1: the rooms of Adamah, material e6e6e6 and coefficient 0.8, draw a wall in 282c48 and its map in 202339, and 737373 with 5c5c5c
 * where the light is full. So the shaders multiply this colour by the lit vertex colour. */
#ifndef P4PC_RENDER_P4GL_ENVCOLOR_H
#define P4PC_RENDER_P4GL_ENVCOLOR_H

#include <stdint.h>

static inline void p4gl_env_vertex_color(const uint8_t rgba[4], int textured, float coefficient, float out[3])
{
    const float gsPerStep = textured ? 255.0f * 0.00197001174f : 1.0f; /* 0x3B011B50, 1/255: GS vertex colour per step of the material byte */
    int i;

    for (i = 0; i < 3; i++) {
        out[i] = (float)rgba[i] * gsPerStep * coefficient / 128.0f;
    }
}

#endif
