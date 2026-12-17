/* The exact GS ADD/SUB of an Im2D draw, computed in the fragment shader (p4gl_im2d.c). The ZF part of Izanagi's p4gl_gsblend.h (27613fb0cb / 871eafa7bd,
 * queue 001309); the rest of that header (the OVER / Ad / FIX bodies, the framebuffer fetch macros) belongs to the TV world's exact blend, not taken here.
 *
 * The GS computes Cd + ((Cs * A) >> 7) for ADD (ALPHA_1 0x48: A = source alpha, 0x68: A = FIX) and Cd - ((Cs * A + 127) >> 7) for SUB (0x42, 0x62: the arithmetic shift floors the
 * negative product), with A in 0..128 (128 is 1.0), clamped to 0..255. The product does not depend on the destination, and since Cd is in [0, 255]
 *   min(255, Cd + X) == min(255, Cd + min(255, X))  and  max(0, Cd - X) == max(0, Cd - min(255, X)),
 * so the fragment shader writes t = min(255, X) as (t + 0.25) / 255 (a quarter step above its step: a truncating and a rounding conversion both give t) and the fixed-function blend
 * GL_ONE, GL_ONE (GL_FUNC_ADD, or GL_FUNC_REVERSE_SUBTRACT for SUB) does the rest: no frame buffer read, no copy, no extra pass. Izanagi's exhaustive check over all 16,777,216
 * (Cs, A, Cd) triples: 0 mismatches for ADD and SUB on a round-to-nearest target, ADD exact and SUB not on a truncating one (llvmpipe).
 *
 * String macros, so that a program's source can be joined at compile time (the game objects do not call the C library to build it). */
#ifndef P4GL_GSBLEND_H
#define P4GL_GSBLEND_H

/* The end of the Im2D fragment shaders (the statement the program rewrite looks for). */
#define P4GL_GSBLEND_FETCH_TRUNC "#ifdef P4_ROUND_BIAS\n    c.rgb = p4GsTruncate(c.rgb);\n#endif\n    fragColor = c;\n"

/* Zero-fetch exact ADD/SUB pre-multiply (uGsZf: 1=ADD(As 0x48), 2=SUB(As 0x42), 3=ADD(FIX 0x68), 4=SUB(FIX 0x62)). Keeps c.a intact for the frame buffer's alpha write. */
#define P4GL_GSBLEND_ZF_STMT \
    "    if (uGsZf != 0) {\n" \
    "        ivec3 cs = clamp(ivec3(floor(c.rgb * 255.0 + 1.0 / 512.0)), ivec3(0), ivec3(255));\n" \
    "        int w = (uGsZf >= 3) ? uGsFix : clamp(int(floor(p4GsAlpha(c.a))), 0, 128);\n" \
    "        ivec3 t = (uGsZf == 2 || uGsZf == 4) ? ((cs * w + 127) >> 7) : ((cs * w) >> 7);\n" \
    "        fragColor = vec4((vec3(min(t, ivec3(255))) + 0.25) / 255.0, c.a);\n" \
    "    } else {\n" \
    "#ifdef P4_ROUND_BIAS\n" \
    "        c.rgb = p4GsTruncate(c.rgb);\n" \
    "#endif\n" \
    "        fragColor = c;\n" \
    "    }\n"

/* The PTank blend's cheap bias form (p4gl_im3d.c kIm3DBiasFragmentSource; the startup probe probe_ptank_bias in p4gl_gl.c runs this same text): the GL blend (SRC_ALPHA,
 * ONE_MINUS_SRC_ALPHA) rounds each layer to nearest where the GS floors it, and rounding the real sum x = Cd + (Cs - Cd) * a minus half a step is floor(x), so the colour is lowered by half a
 * step over a (64 / As steps, As the 0..128 fragment alpha). Exact only on a context whose blend does round the sum with enough precision; probe_ptank_bias measures that. */
#define P4GL_PTANK_BIAS_STMT \
    "    {\n" \
    "        vec3 cs = clamp(floor(c.rgb * 255.0 + 1.0 / 512.0), 0.0, 255.0);\n" \
    "        float w = floor(c.a * 128.0 + 0.5);\n" \
    "        if (w >= 1.0 && w <= 16.0) {\n" \
    "            cs = max(cs - 64.0 / w, 0.0);\n" \
    "        }\n" \
    "        c.rgb = cs / 255.0;\n" \
    "    }\n"

#endif
