/* The PS2All atomic node on OpenGL 3.3 (replaces the sky2 DMA path; docs/renderer_port.md §8).
 * p4gl_atomic_draw draws one RpAtomic from its RpGeometry: positions, normals, texture
 * coordinates and prelit colours come from morph target 0 and texCoords[0], one index buffer
 * per material, cached per geometry (a world sector, the BSP leaf the game renders through
 * RwCameraForAllSectorsInFrustum, is drawn the same way from its own vertex arrays and mesh
 * header: the dream battle's floor). The transform is the frame LTM times the current camera
 * view, then a perspective projection from the camera's view window and near/far planes.
 * Lighting uses the scene's RenderWare lights, prelit and material colours, and the texture.
 * GS Gouraud colour is screen-affine while texture STQ remains perspective-correct. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "p4gl.h"
#include "p4rw_atomic.h"
#include "packet/p4pkt.h"
#include "p4gl_date_rect.h"
#include "p4gl_ring.h"
#include "p4gl_gl.h"
#include "p4gl_fogdepth.h"
#include "p4gl_envcolor.h"
#include "p4gl_envuv.h"
#include "p4gl_rigidlight.h"
#include "p4gl_trace.h"
#include "p4gl_passcull.h"
#include "p4gl_profile.h"
#include "p4gl_skin.h"
#include "p4viewcut.h"
#include "p4gl_texpack.h"
#include "p4pc/gmem.h"
#include "p4pc/platform.h"

#define P4_CAMERA_FAR 132          /* RwCamera.farPlane */
#define P4_CAMERA_FOGPLANE 136     /* RwCamera.fogPlane */

#define P4_ATOMIC_CACHE_SIZE 512

typedef struct P4AtomicVertex {
    float pos[3];
    float nrm[3];
    float uv[2];
    uint8_t rgba[4];
    float uv2[2]; /* the second UV set (RpGeometry/RpWorldSector texCoords[1]); the first when the geometry has one set */
} P4AtomicVertex;
_Static_assert(sizeof(P4AtomicVertex) == 44, "P4AtomicVertex layout");

typedef struct P4AtomicCacheEntry {
    int valid;
    int dead;       /* the heap freed the block of the vertices or of the triangles (cache_block_freed): never matched again, evicted in turn */
    uint32_t locked;
    const void *verts;
    const void *normals;
    const void *prelit;
    const void *uv;
    const void *uv2;
    const void *triangles;
    const void *meshHeader; /* its strips are the source of the indices. RenderWare frees it with the triangles, or under a lock, so `triangles` tells its death */
    int32_t numVertices;
    int32_t numTriangles;
    int32_t numMaterials;
    GLuint vbo;
    GLuint ibo;
    GLuint vao; /* the entry's vertex array: its two buffers and the five attribute pointers, bound by one call (0: P4PC_ATOMIC_VAO=0) */
    uint32_t *ranges; /* per material bucket (numMaterials + 1): first index, index count */
    uint8_t *alphaRange; /* per material bucket: the smallest and largest vertex alpha of its triangles (alpha-test pass culling) */
    P4AtomicVertex *cpuVerts; /* the vertices as the build made them (what fill_vertices gives), kept by the first draw of this entry across the camera plane so that the next ones copy them instead of filling them again */
    uint8_t skinAlphaLo, skinAlphaHi; /* the same over the whole mesh, of the last skinned upload */
    float bmin[3], bmax[3]; /* the bounds of the vertex positions (the plane test of draw_crosses_planes, the rectangle of a destination-alpha snapshot: p4gl_date_rect.h) */
    float skinMin[3], skinMax[3]; /* the bounds of the last skinned upload's world-space positions, when skinBounds (made only for a draw with the destination alpha test) */
    uint8_t skinBounds;
    uint8_t modelEdgeCount, modelBasis[2]; /* 0: unprepared; 255: invalid mask */
    uint8_t modelEdges[8][3]; /* vertex pair, crop kind */
    /* what a skinned upload does not recompute each frame: the vertices' texture coordinates and colours (pose-invariant) as uv (8 bytes) + rgba (4) + uv2 (8) per vertex, with the
     * source bytes they were made from (uv, uv2, then prelit) and the lit mode, so that a changed source (the game rewriting its prelit colours) is noticed and rebuilt */
    uint8_t *skinStatic, *skinSrc;
    uint8_t skinLit, skinHasUv, skinHasUv2, skinHasPrelit, skinStaticLo, skinStaticHi;
    uint16_t hashNext; /* the next entry of this entry's hash chain, as index + 1 (0: the end), see cache_lookup_or_build */
    struct P4GpuSkin *gpu; /* GPU skinning's buffers of this geometry (skin_gpu_prepare), NULL until it is skinned that way */
    uint8_t onRing; /* the entry's vertex array points its attributes into the streaming ring (skin_upload), not at `vbo` */
} P4AtomicCacheEntry;

/* A skinned vertex for the GPU: the bind-pose vertex as the shaders read it, its four bone indices and weights (skin_gpu_prepare). */
typedef struct P4SkinVertex {
    P4AtomicVertex v;
    uint8_t bone[4];
    float w[4];
} P4SkinVertex;
_Static_assert(sizeof(P4SkinVertex) == 64, "P4SkinVertex layout");

typedef struct P4GpuSkin {
    GLuint vbo, vao; /* the vertices above; the vertex array binds them with the entry's index buffer and seven attributes */
    uint8_t *src;    /* the guest bytes the buffer was made from, to notice a change: positions, normals (when hasNormals), weights, indices */
    int32_t numVertices;
    uint8_t hasNormals;
    int32_t boxUsable; /* the usable bone count `boxes` was made for (0: not made) */
    int paletteSlot; /* last successful palette lookup; only a hint, never proof of identity */
    P4SkinBoxes boxes;
} P4GpuSkin;

/* The per-draw values of both shaders, packed in one vec4 array so that a draw costs one glUniform4fv instead of about a dozen uniform calls (the GL driver pays
 * per call, and on the render thread per recorded call). The macros keep the shaders' code as it was; every value is the float it was before (integers
 * and flags travel as small exact floats). Layout (sD below): 0-3 mvp columns, 4-6 normal matrix columns, 7-9 world rotation columns + 7.w normalise the normal (a skin), 10 model uv xyz + lit mode,
 * 11 ambient + textured, 12 light 0 direction + border mode, 13 light 1 direction + lit, 14 light 0 colour + date, 15 light 1 colour + alpha function, 16 material colour,
 * 17 fog colour + fog on, 18 light direction + alpha reference, 19 fog start, fog end, alpha invert, second UV set on (the dual-texture pass), 20-22 the material's UV transform columns (RpMatFX) + 22.w the GL blend is on (the pass then writes the colour the blend
 * reads, not the frame buffer's), 23.x env map, 23.y the share of clip z in the fog depth (p4gl_fogdepth.h), 23.w skin bone count, 24.xyz env colour. */
#define P4_ATOMIC_PACKED_COUNT 25
#define P4_ATOMIC_STR_(x) #x
#define P4_ATOMIC_STR(x) P4_ATOMIC_STR_(x)
#define P4_ATOMIC_PACKED_UNIFORMS \
    "uniform vec4 uD[" P4_ATOMIC_STR(P4_ATOMIC_PACKED_COUNT) "];\n" \
    "/* normalize of a zero vector is NaN, and max(NaN, 0.0) is 0 on one GPU and NaN on another: a zero normal lights as zero everywhere */\n" \
    "vec3 p4Normalize(vec3 v) { return dot(v, v) > 0.0 ? normalize(v) : vec3(0.0); }\n" \
    "#define uMvp mat4(uD[0], uD[1], uD[2], uD[3])\n" \
    "#define uNrm mat3(uD[4].xyz, uD[5].xyz, uD[6].xyz)\n" \
    "#define uWorldRot mat3(uD[7].xyz, uD[8].xyz, uD[9].xyz)\n" \
    "#define uSkinned (uD[7].w != 0.0)\n" \
    "#define uModelUv uD[10].xyz\n" \
    "#define uLitMode int(uD[10].w)\n" \
    "#define uAmb uD[11].xyz\n" \
    "#define uTextured int(uD[11].w)\n" \
    "#define uDirAt0 uD[12].xyz\n" \
    "#define uBorder int(uD[12].w)\n" \
    "#define uDirAt1 uD[13].xyz\n" \
    "#define uLit int(uD[13].w)\n" \
    "#define uDirCol0 uD[14].xyz\n" \
    "#define uDate int(uD[14].w)\n" \
    "#define uDirCol1 uD[15].xyz\n" \
    "#define uAlphaFunc int(uD[15].w)\n" \
    "#define uMatColor uD[16]\n" \
    "#define uFogColor uD[17].xyz\n" \
    "#define uFogOn int(uD[17].w)\n" \
    "#define uLightDir uD[18].xyz\n" \
    "#define uAlphaRef uD[18].w\n" \
    "#define uFogStart uD[19].x\n" \
    "#define uFogEnd uD[19].y\n" \
    "#define uFogZ uD[23].y\n" \
    "#define uAlphaInvert int(uD[19].z)\n" \
    "#define uUseUv2 int(uD[19].w)\n" \
    "#define uUvM mat3(uD[20].xyz, uD[21].xyz, uD[22].xyz)\n" \
    "#define uBlended int(uD[22].w)\n" \
    "#define uEnvMap int(uD[23].x)\n" \
    "#define uEnvColor uD[24].xyz\n"

/* GPU skinning (skin_gpu_prepare): programs for a skinned draw get these pieces before the vertex body (the attributes, the bone palette block and the blend), the others
 * get none and the body's P4_SKIN_APPLY is empty. The blend is the expression of p4gl_skin_verts_scalar (p4gl_skin.h) term for term. aBone holds the four bone indices
 * as 0..255 (an unnormalised byte attribute), aWeight the four weights; uD[23].w is the usable bone count and uBone four rows per bone. The block is as large as its bucket
 * (N bones): GL wants the bound buffer at least as large as the block. */
#define P4_ATOMIC_SKIN_PIECE(N) \
    "layout(location = 5) in vec4 aBone;\n" \
    "layout(location = 6) in vec4 aWeight;\n" \
    "layout(std140) uniform P4Bones { vec4 uBone[4 * " P4_ATOMIC_STR(N) "]; };\n" \
    "void p4Skin(inout vec3 p, inout vec3 n, vec4 wv, vec4 bv, int usable) {\n" \
    "    vec3 acc = vec3(0.0);\n" \
    "    vec3 nb = vec3(0.0);\n" \
    "    float wsum = 0.0;\n" \
    "    for (int k = 0; k < 4; k++) {\n" \
    "        float w = wv[k];\n" \
    "        int b = int(bv[k] + 0.5);\n" \
    "        if (w == 0.0 || b >= usable) continue;\n" \
    "        vec3 r0 = uBone[4 * b].xyz;\n" \
    "        vec3 r1 = uBone[4 * b + 1].xyz;\n" \
    "        vec3 r2 = uBone[4 * b + 2].xyz;\n" \
    "        vec3 r3 = uBone[4 * b + 3].xyz;\n" \
    "        acc += w * (((p.x * r0 + p.y * r1) + p.z * r2) + r3);\n" \
    "        nb += w * ((n.x * r0 + n.y * r1) + n.z * r2);\n" \
    "        wsum += w;\n" \
    "    }\n" \
    "    if (wsum > 0.0) { p = acc / wsum; n = nb / wsum; }\n" \
    "}\n" \
    "#define P4_SKIN_APPLY p4Skin(iPos, iNrm, aWeight, aBone, int(uD[23].w + 0.5));\n"
#define P4_ATOMIC_SKIN_BUCKETS 4
static const int kSkinBucketBones[P4_ATOMIC_SKIN_BUCKETS] = {32, 64, 128, 256};
static const char *const kAtomicSkinPiece[P4_ATOMIC_SKIN_BUCKETS] = {P4_ATOMIC_SKIN_PIECE(32), P4_ATOMIC_SKIN_PIECE(64), P4_ATOMIC_SKIN_PIECE(128), P4_ATOMIC_SKIN_PIECE(256)};

static const char kAtomicVertexSource[] =
    "#ifndef P4_SKIN_APPLY\n"
    "#define P4_SKIN_APPLY\n"
    "#endif\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec3 aNrm;\n"
    "layout(location = 2) in vec2 aUv;\n"
    "layout(location = 3) in vec4 aCol;\n"
    "layout(location = 4) in vec2 aUv2;\n"
    P4_ATOMIC_PACKED_UNIFORMS
    "out vec3 vNrm;\n"
    "out vec2 vUv;\n"
    "out vec4 vCol;\n"
    "out float vFogZ;\n"
    "out float vFog;\n"
    "void main() {\n"
    "    vec3 iPos = aPos;\n"
    "    vec3 iNrm = aNrm;\n"
    "    P4_SKIN_APPLY\n"
    "    gl_Position = uMvp * vec4(iPos, 1.0);\n"
    "    vFogZ = gl_Position.w;\n"
    "    /* The retail vertex fog byte is linear in depth and clamped per vertex; the GS interpolates it affinely in screen space (like the colour below). */\n"
    "    vFog = clamp((uFogEnd - (gl_Position.w + gl_Position.z * uFogZ)) / max(uFogEnd - uFogStart, 1e-3), 0.0, 1.0) * gl_Position.w;\n"
    "    vNrm = uNrm * iNrm;\n"
    "    vUv = (uUvM * vec3(uUseUv2 != 0 ? aUv2 : aUv, 1.0)).xy;\n"
    "    if (uModelUv.x > 1.0) vUv = aUv * uModelUv.x + uModelUv.yz;\n"
    "    /* The RpMatFX environment-map pass looks its texture up by the world normal along p4rw_env_rows, which uNrm holds for it. */\n"
    "    if (uEnvMap != 0) vUv = vec2(" P4GL_ENV_UV_TEXT(P4GL_ENV_UV(vNrm.x, vNrm.y)) ");\n"
    "    vCol = aCol;\n"
    "    if (uLitMode != 0) {\n"
    "        /* RenderWare lighting of a lit geometry: the prelit colour plus the ambient light and the directional\n"
    "         * lights (surfaces facing against the light's at vector), each scaled by the material's ambient or\n"
    "         * diffuse coefficient (uAmb and uDirCol arrive scaled). */\n"
    "        vec3 n = uWorldRot * iNrm;\n"
    "        if (uSkinned) n = p4Normalize(n); /* p4gl_rigidlight.h */\n"
    "        vec3 l = uAmb + uDirCol0 * max(-dot(n, uDirAt0), 0.0) + uDirCol1 * max(-dot(n, uDirAt1), 0.0);\n"
    "        vCol.rgb = min(aCol.rgb + l, vec3(1.0));\n"
    "    }\n"
    "    /* GS Gouraud RGBA is affine in screen space; only STQ is perspective-correct.\n"
    "     * Multiplying by clip W then dividing by interpolated W works on GLES 3.0,\n"
    "     * which has no core noperspective qualifier. */\n"
    "    vCol *= gl_Position.w;\n"
    "}\n";

static const char kAtomicFragmentSource[] =
    "#ifdef A_RUNTIME\n"
    "#define A_DATE (uDate != 0)\n"
    "#define A_MODELUV (uModelUv.x > 1.0)\n"
    "#define A_TEX (uTextured != 0)\n"
    "#define A_BORDER (uBorder != 0)\n"
    "#define A_ALPHA (uAlphaFunc != 0)\n"
    "#define A_LIT (uLit != 0)\n"
    "#define A_FOG (uFogOn != 0)\n"
    "#endif\n"
    "in vec3 vNrm;\n"
    "in vec2 vUv;\n"
    "in vec4 vCol;\n"
    "in float vFogZ;\n"
    "in float vFog;\n"
    P4_ATOMIC_PACKED_UNIFORMS
    "uniform sampler2D uTex;\n"
    "uniform sampler2D uDest;\n"
    "bool alphaPasses(float a) {\n"
    "    float t = p4GsAlpha(a);\n"
    "    if (uAlphaFunc == 8) return false;\n"
    "    if (uAlphaFunc == 2) return t < uAlphaRef;\n"
    "    if (uAlphaFunc == 3) return t <= uAlphaRef;\n"
    "    if (uAlphaFunc == 4) return t == uAlphaRef;\n"
    "    if (uAlphaFunc == 5) return t >= uAlphaRef;\n"
    "    if (uAlphaFunc == 6) return t > uAlphaRef;\n"
    "    if (uAlphaFunc == 7) return t != uAlphaRef;\n"
    "    return true;\n"
    "}\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "    if (A_DATE) {\n"
    "        bool set = texelFetch(uDest, ivec2(gl_FragCoord.xy), 0).a >= (254.5 / 255.0);\n"
    "        if (set != (uDate == 2)) discard;\n"
    "    }\n"
    "    /* Expanded portrait masks may sample beyond their image, never tile it. */\n"
    "    if (A_MODELUV && (any(lessThan(vUv, vec2(0.0))) || any(greaterThan(vUv, vec2(1.0))))) discard;\n"
    "    vec4 c = (vCol / vFogZ) * uMatColor;\n"
    "    if (uEnvMap != 0) c = vec4((vCol.rgb / vFogZ) * uEnvColor, uMatColor.a); /* p4gl_envcolor.h */\n"
    "    /* The GS interpolates and holds the vertex colour in whole steps of 1/128 (0x80 is 1.0): the texture stage multiplies the texel by that integer and\n"
    "     * shifts, so the colour the shader got as a float loses the fraction before it meets the texel. */\n"
    "    c.rgb = floor(c.rgb * 128.0 + 1.0 / 64.0) / 128.0;\n"
    "    if (A_TEX) {\n"
    "        if (A_MODELUV) {\n"
    "            vec2 halfTexel = 0.5 / vec2(textureSize(uTex, 0));\n"
    "            vec2 muv = clamp(vUv, halfTexel, vec2(1.0) - halfTexel);\n"
    "            c *= (uBorder & 32) != 0 ? p4SampleBorder(uTex, muv, uBorder) : texture(uTex, muv);\n"
    "        } else c *= A_BORDER ? p4SampleBorder(uTex, vUv, uBorder) : texture(uTex, vUv);\n"
    "    }\n"
    "    if (A_ALPHA && alphaPasses(c.a) == (uAlphaInvert != 0)) {\n"
    "        discard;\n"
    "    }\n"
    "    c.a = p4GsAlphaOut(c.a);\n"
    "    if (A_LIT) {\n"
    "        float d = max(dot(p4Normalize(vNrm), uLightDir), 0.0);\n"
    "        c.rgb *= 0.35 + 0.65 * d;\n"
    "    }\n"
    "    ivec3 q = ivec3(0);\n"
    "    if (A_FOG) {\n"
    "        /* The GS's fog stage works on the 8-bit colour the texture stage left (truncated) and the 8-bit fog byte F: C = FOGCOL + ((C - FOGCOL) * F >> 8), the\n"
    "         * shift flooring. Nothing is exact even at F = 255 (every vertex inside the fog plane): one step and 1/256 of the colour are lost, which the retail\n"
    "         * frames show as the port being 2 to 3 of 255 brighter than them on every lit 3D surface. The result is written as a whole step and 1/128 so that a\n"
    "         * context that truncates the float colour keeps it. */\n"
    "        ivec3 c8 = ivec3(floor(clamp(c.rgb, 0.0, 1.0) * 255.0 + 1.0 / 512.0));\n"
    "        int f8 = int(floor(clamp(vFog / vFogZ, 0.0, 1.0) * 255.0 + 0.5));\n"
    "        ivec3 fc8 = ivec3(floor(uFogColor * 255.0 + 0.5));\n"
    "        q = fc8 + (((c8 - fc8) * f8) >> 8);\n"
    "        c.rgb = (vec3(q) + 1.0 / 128.0) / 255.0;\n"
    "    }\n"
    "    if (uBlended == 0) {\n"
    "        /* An opaque draw is the frame buffer's colour: the 8-bit step, written a quarter step above it, which truncating and rounding conversions both turn into the step. */\n"
    "        if (!A_FOG) q = clamp(ivec3(floor(c.rgb * 255.0 + 1.0 / 512.0)), ivec3(0), ivec3(255));\n"
    "        fragColor = vec4((vec3(q) + 0.25) / 255.0, c.a);\n"
    "        return;\n"
    "    }\n"
    "#ifdef P4_ROUND_BIAS\n"
    "    c.rgb = p4GsTruncate(c.rgb);\n"
    "#endif\n"
    "    fragColor = c;\n"
    "}\n";

/* Normalised direction towards the light, camera space. */
static const float kLightDir[3] = { -0.398f, 0.597f, -0.697f };

/* The viewer's stand-in headlight for meshes with normals, off by default: the PS2 pipeline lights from the game's
 * RpLights (none in the title: its silhouettes are vertex colour times material colour, flat), so a game-driven
 * scene must not get one. Only p4pc_viewer's single-RMD mode turns it on to make a bare model readable. */
static int sViewerLight = 0;

void p4gl_atomic_set_viewer_light(int on)
{
    sViewerLight = on != 0;
}

static P4AtomicCacheEntry sCache[P4_ATOMIC_CACHE_SIZE];
static uint32_t sCacheNext;
/* The lookup table of sCache: chains of entries by the hash of (verts, triangles, numVertices), heads as index + 1. The linear scan of all
 * 512 entries on every draw (about 230 draws a frame) was a few percent of a phone's game thread. The slot an entry is built into
 * (round robin) and so the eviction order are unchanged, so is the entry a lookup finds. */
#define P4_ATOMIC_HASH_SIZE 1024
static uint16_t sCacheHash[P4_ATOMIC_HASH_SIZE];
static int sReady;
static GLuint sVao;
static GLuint sClipVao, sClipVbo, sClipIbo; /* the buffers a draw across the camera plane is uploaded to (clip_prepare) */
/* The fragment shader is built per draw state (A_DATE, A_MODELUV, A_TEX, A_BORDER, A_ALPHA, A_LIT, A_FOG: each 0 or 1): the draws of a frame use a handful of the 128, and a
 * program without the branches of the others needs fewer registers and runs more fragments at once. Built the first time a draw needs one (the binary cache keeps it). */
typedef struct AtomicProgram {
    GLuint program;
    GLint locD; /* uD[0]: the packed per-draw values (P4_ATOMIC_PACKED_UNIFORMS) */
    int sentValid;
    float sent[P4_ATOMIC_PACKED_COUNT][4]; /* what the program holds: d_flush copies all of sD into it (it was [23] after the count grew to 24, and the extra vec4
                                              overwrote the next program's handle on every flush) */
} AtomicProgram;
#define P4_ATOMIC_DEFINES 7 /* the draw-state bits of variant_key, one #define each (A_DATE ... A_FOG) */
#define P4_ATOMIC_VARIANTS (1 << P4_ATOMIC_DEFINES) /* the draw states (variant_key) */
/* [bucket * (P4_ATOMIC_VARIANTS + 1) + key]: bucket 0 the plain vertex shader, 1.. the GPU skinning shader of that palette size (kSkinBucketBones); key P4_ATOMIC_VARIANTS: the one program that
 * branches at run time (P4PC_ATOMIC_VARIANTS=0) */
static AtomicProgram sPrograms[(P4_ATOMIC_VARIANTS + 1) * (1 + P4_ATOMIC_SKIN_BUCKETS)];
static int sSkinBucket; /* the skinning bucket the draw in progress uses (0: its vertices are in the buffer as the shaders read them) */
static int sProgramKey = -1; /* the variant in use */
static int sVariants = -1;    /* P4PC_ATOMIC_VARIANTS=0 builds one program with every branch (the shader before) */
static GLuint sProgram;
static float sD[P4_ATOMIC_PACKED_COUNT][4]; /* what the draw wants */
_Static_assert(sizeof sD == sizeof ((AtomicProgram *)0)->sent, "AtomicProgram.sent holds every packed vec4 of sD");
static int sModelUvActive;
static float sModelAnchor[4][2];
static unsigned sModelAnchorValid;


/* The bits of the draw state that the fragment shader is built for. They are read as the shader reads them (int() of a float truncates). */
static int variant_key(const float d[P4_ATOMIC_PACKED_COUNT][4])
{
    return ((int)d[14][3] != 0) | (d[10][0] > 1.0f ? 2 : 0) | ((int)d[11][3] != 0 ? 4 : 0) | ((int)d[12][3] != 0 ? 8 : 0) | ((int)d[15][3] != 0 ? 16 : 0) |
           ((int)d[13][3] != 0 ? 32 : 0) | ((int)d[17][3] != 0 ? 64 : 0);
}

static int program_select(int index);
static void skin_gpu_program_failed(void);

/* Sends the packed per-draw values when they differ from what the program holds (one call; the draw's own order of setting them does not matter). */
static int d_differs(const float d[P4_ATOMIC_PACKED_COUNT][4], const AtomicProgram *prog)
{
    for (size_t i = 0; i < sizeof sD / sizeof(uint64_t); i++) {
        uint64_t a, b;

        memcpy(&a, (const uint8_t *)d + i * sizeof a, sizeof a);
        memcpy(&b, (const uint8_t *)prog->sent + i * sizeof b, sizeof b);
        if (a != b) {
            return 1; /* bit patterns, so -0 and +0 differ as they would to the shader */
        }
    }
    return 0;
}

static void d_flush(void)
{
    AtomicProgram *prog;
    int key;

    if (sVariants < 0) {
        sVariants = p4gl_gl_feature("P4PC_ATOMIC_VARIANTS");
    }
    key = (sVariants ? variant_key(sD) : P4_ATOMIC_VARIANTS) + sSkinBucket * (P4_ATOMIC_VARIANTS + 1);
    if (key != sProgramKey && !program_select(key)) {
        if (sSkinBucket != 0) {
            skin_gpu_program_failed();
        }
        return;
    }
    prog = &sPrograms[sProgramKey];
    if (!prog->sentValid || d_differs(sD, prog)) {
        p4gl_glUniform4fv(prog->locD, P4_ATOMIC_PACKED_COUNT, &sD[0][0]);
        memcpy(prog->sent, sD, sizeof sD);
        prog->sentValid = 1;
    }
}

void p4gl_atomic_model_scope_begin(void)
{
    sModelAnchorValid = 0;
}

/* Builds (once) and uses the program of a draw state (variant_key). The defines go to the compiler as separate pieces of source: no text is joined here. */
static int program_select(int index)
{
    const int bucket = index / (P4_ATOMIC_VARIANTS + 1);
    const int key = index % (P4_ATOMIC_VARIANTS + 1);
    static const char *const kDefine[P4_ATOMIC_DEFINES][2] = {
        {"#define A_DATE false\n", "#define A_DATE true\n"}, {"#define A_MODELUV false\n", "#define A_MODELUV true\n"}, {"#define A_TEX false\n", "#define A_TEX true\n"},
        {"#define A_BORDER false\n", "#define A_BORDER true\n"}, {"#define A_ALPHA false\n", "#define A_ALPHA true\n"}, {"#define A_LIT false\n", "#define A_LIT true\n"},
        {"#define A_FOG false\n", "#define A_FOG true\n"}};
    AtomicProgram *prog = &sPrograms[index];

    if (prog->program == 0) {
        const char *pieces[P4_ATOMIC_DEFINES];
        static const char *const kNames[] = {"uD[0]", "uTex", "uDest"};
        GLint loc[3];

        for (int i = 0; i < P4_ATOMIC_DEFINES; i++) {
            pieces[i] = kDefine[i][(key >> i) & 1];
        }
        if (key == P4_ATOMIC_VARIANTS) {
            pieces[0] = "#define A_RUNTIME 1\n";
        }
        prog->program = p4gl_gl_build_program_vdefs(kAtomicVertexSource, kAtomicFragmentSource, bucket != 0 ? "atomic skin" : "atomic", bucket != 0 ? &kAtomicSkinPiece[bucket - 1] : NULL,
                                                    bucket != 0, pieces, key == P4_ATOMIC_VARIANTS ? 1 : P4_ATOMIC_DEFINES);
        if (prog->program == 0) {
            return 0;
        }
        p4gl_gl_uniform_locations(prog->program, 3, kNames, loc);
        prog->locD = loc[0];
        prog->sentValid = 0; /* a new program holds zeros */
        p4gl_glUseProgram(prog->program);
        p4gl_glUniform1i(loc[1], 0);
        p4gl_glUniform1i(loc[2], 1);
    }
    sProgramKey = index;
    sProgram = prog->program;
    p4gl_glUseProgram(sProgram);
    return 1;
}

static int ensure_ready(void)
{
    if (sReady) {
        return 1;
    }
    if (sVariants < 0) {
        sVariants = p4gl_gl_feature("P4PC_ATOMIC_VARIANTS");
    }
    sD[20][0] = 1.0f; sD[20][1] = 0.0f; sD[20][2] = 0.0f; sD[20][3] = 0.0f;
    sD[21][0] = 0.0f; sD[21][1] = 1.0f; sD[21][2] = 0.0f; sD[21][3] = 0.0f;
    sD[22][0] = 0.0f; sD[22][1] = 0.0f; sD[22][2] = 1.0f; sD[22][3] = 0.0f;
    if (!program_select(sVariants ? 0 : P4_ATOMIC_VARIANTS)) {
        return 0;
    }

    p4gl_glGenVertexArrays(1, &sVao);
    p4gl_glBindVertexArray(sVao);
    p4gl_glEnableVertexAttribArray(0);
    p4gl_glEnableVertexAttribArray(1);
    p4gl_glEnableVertexAttribArray(2);
    p4gl_glEnableVertexAttribArray(3);
    p4gl_glEnableVertexAttribArray(4);

    sReady = 1;
    return 1;
}

/* Vertex arrays of freed entries wait here for the next entry to build into (glDeleteVertexArrays is not in the GL table); every use rebinds both
 * buffers and the four pointers, so nothing of the previous entry survives. */
static GLuint sVaoPool[P4_ATOMIC_CACHE_SIZE];
static unsigned sVaoPoolCount;
/* The same for the vertex arrays of GPU skinning (seven attributes enabled: kept apart from the entries' five, whose programs have no attribute 5 or 6) and the bone palette's buffer. */
static GLuint sGVaoPool[P4_ATOMIC_CACHE_SIZE];
static unsigned sGVaoPoolCount;
/* The bone palettes of the last draws, one uniform buffer each: a model is drawn again and again in a frame (its passes, its shadow and outline draws: 57 to 80 destination-alpha draws of a
 * bathhouse battle) with the very bone matrices, so a draw whose first `usable` matrices equal those a buffer was filled with binds that buffer and uploads nothing. The least recently used
 * buffer is refilled otherwise. The block of every skinning program is binding 0 (the default of a linked program). */
#define P4_PALETTE_SLOTS 8
static struct {
    GLuint buffer;
    uint8_t *bytes; /* what the buffer holds: the matrices of the draw that filled it, a whole block */
    uint32_t size;  /* the bytes of the buffer */
    uint32_t stamp;
} sPalette[P4_PALETTE_SLOTS];
static uint32_t sPaletteClock;
static int sPaletteBound = -1;
/* The same palettes when the streaming ring takes them (p4gl_ring.h): each distinct palette of a frame is copied into the ring once, 256-byte aligned (the uniform buffer offset alignment
 * never exceeds that), and bound as a range of the ring; what it holds is good for the frame it was put in (p4gl_ring_generation). */
static struct {
    uint8_t *bytes;
    uint32_t size, stamp;
    size_t offset;
    unsigned long long generation;
} sRingPalette[P4_PALETTE_SLOTS];
static size_t sRingPaletteBound = P4GL_RING_NONE;
static uint32_t sRingPaletteBoundSize;
static int sVaoOn = -1;
static int sDateRect = -1; /* P4PC_DATE_RECT: a destination-alpha snapshot copies only the rectangle the draw can reach (p4gl_date_rect.h); 0 copies the whole target */

/* The five attribute pointers of the array buffer bound now, the first vertex at byte `base` of it (0 for an entry's own buffer; an offset into the streaming ring, p4gl_ring.h). */
static void entry_attribs_at(size_t base)
{
    p4gl_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(P4AtomicVertex),
                               (const void *)(base + offsetof(P4AtomicVertex, pos)));
    p4gl_glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(P4AtomicVertex),
                               (const void *)(base + offsetof(P4AtomicVertex, nrm)));
    p4gl_glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(P4AtomicVertex),
                               (const void *)(base + offsetof(P4AtomicVertex, uv)));
    p4gl_glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(P4AtomicVertex),
                               (const void *)(base + offsetof(P4AtomicVertex, rgba)));
    p4gl_glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, sizeof(P4AtomicVertex),
                               (const void *)(base + offsetof(P4AtomicVertex, uv2)));
}

static void entry_attribs(void)
{
    entry_attribs_at(0);
}

/* The byte offset in the index buffer of the draw in hand (the streaming ring holds a clipped copy's indices at an offset of its own; every other draw reads from 0). */
static size_t sIndexBase;

static uint32_t cache_hash(const void *verts, const void *triangles, int32_t numVertices)
{
    uint64_t h = (uint64_t)(uintptr_t)verts * 0x9E3779B97F4A7C15ull;

    h ^= (uint64_t)(uintptr_t)triangles * 0xC2B2AE3D27D4EB4Full;
    h ^= (uint64_t)(uint32_t)numVertices * 0x165667B19E3779F9ull;
    return (uint32_t)(h >> 40) & (P4_ATOMIC_HASH_SIZE - 1u);
}

/* An entry lives as long as its arrays. Retail's instance data belongs to its geometry or sector and is freed with it (RpGeometryDestroy, the world's destroy); these
 * buffers are found by address, so without this the next geometry the allocator put at a dead one's addresses, with the same counts and the same lockedSinceLastInst
 * (0 on a new geometry), was drawn with the dead one's vertices: the camp menu's backdrop rectangles after a quick page change (Orpheus#4).
 * The heap tells every freed block; sCachePages (entries with an array in a 4 KB page, pages hashed) sends nearly every free away without a walk. The walk only
 * sets `dead`: a free may come from another thread than the one that owns the GL objects. */
#define P4_ATOMIC_PAGES 8192u
static uint16_t sCachePages[P4_ATOMIC_PAGES];
#define P4_ATOMIC_PAGE(p) (((uintptr_t)(p) >> 12) & (P4_ATOMIC_PAGES - 1u))

static void cache_block_freed(const void *block, size_t size)
{
    const uintptr_t lo = (uintptr_t)block, last = (lo + size - 1u) >> 12;
    uintptr_t page = lo >> 12;
    int i;

    while (sCachePages[page & (P4_ATOMIC_PAGES - 1u)] == 0) {
        if (page++ == last) {
            return;
        }
    }
    for (i = 0; i < P4_ATOMIC_CACHE_SIZE; i++) {
        P4AtomicCacheEntry *e = &sCache[i];

        if (e->valid && ((uintptr_t)e->verts - lo < size || (uintptr_t)e->triangles - lo < size)) {
            e->dead = 1;
        }
    }
}

static inline __attribute__((always_inline)) void cache_unlink(const P4AtomicCacheEntry *e)
{
    uint16_t *link = &sCacheHash[cache_hash(e->verts, e->triangles, e->numVertices)];

    while (*link != 0) {
        P4AtomicCacheEntry *c = &sCache[*link - 1u];

        if (c == e) {
            *link = c->hashNext;
            return;
        }
        link = &c->hashNext;
    }
}

static inline __attribute__((always_inline)) void cache_free_entry(P4AtomicCacheEntry *e)
{
    if (e->valid) {
        GLuint buffers[2];

        cache_unlink(e);
        sCachePages[P4_ATOMIC_PAGE(e->verts)]--;
        sCachePages[P4_ATOMIC_PAGE(e->triangles)]--;

        if (e->vao != 0 && sVaoPoolCount < P4_ATOMIC_CACHE_SIZE) {
            sVaoPool[sVaoPoolCount++] = e->vao;
        }
        buffers[0] = e->vbo;
        buffers[1] = e->ibo;
        p4gl_glDeleteBuffers(2, buffers);
        if (e->gpu != NULL) {
            if (e->gpu->vbo != 0) {
                p4gl_glDeleteBuffers(1, &e->gpu->vbo);
            }
            if (e->gpu->vao != 0 && sGVaoPoolCount < P4_ATOMIC_CACHE_SIZE) {
                sGVaoPool[sGVaoPoolCount++] = e->gpu->vao;
            }
            free(e->gpu->src);
            free(e->gpu);
        }
        free(e->ranges);
        free(e->alphaRange);
        free(e->cpuVerts);
        free(e->skinStatic);
        free(e->skinSrc);
    }
    memset(e, 0, sizeof *e);
}

void p4gl_atomic_context_lost(void)
{
    for (int i = 0; i < P4_ATOMIC_CACHE_SIZE; i++) {
        if (sCache[i].valid) {
            free(sCache[i].alphaRange);
            free(sCache[i].cpuVerts);
            free(sCache[i].skinStatic);
            free(sCache[i].skinSrc);
            if (sCache[i].gpu != NULL) {
                free(sCache[i].gpu->src);
                free(sCache[i].gpu);
            }
            free(sCache[i].ranges); /* the buffers went with the context: no glDeleteBuffers, the names are other objects' now */
        }
        memset(&sCache[i], 0, sizeof sCache[i]);
    }
    sCacheNext = 0;
    memset(sCacheHash, 0, sizeof sCacheHash);
    memset(sCachePages, 0, sizeof sCachePages);
    sVaoPoolCount = 0;
    sGVaoPoolCount = 0;
    for (int i = 0; i < P4_PALETTE_SLOTS; i++) {
        free(sPalette[i].bytes);
    }
    memset(sPalette, 0, sizeof sPalette);
    for (int i = 0; i < P4_PALETTE_SLOTS; i++) {
        free(sRingPalette[i].bytes);
    }
    memset(sRingPalette, 0, sizeof sRingPalette);
    sRingPaletteBound = P4GL_RING_NONE;
    sPaletteBound = -1;
    sSkinBucket = 0;
    sVao = 0;
    sClipVao = sClipVbo = sClipIbo = 0;
    sProgram = 0;
    sModelUvActive = 0;
    sModelAnchorValid = 0;
    memset(sPrograms, 0, sizeof sPrograms);
    sProgramKey = -1;
    sReady = 0;
}

/* Build the vertex and per-material index buffers for one geometry. Triangles whose vertex
 * indices fall outside numVertices are dropped. A triangle whose matIndex is outside the
 * material list goes into the trailing bucket, drawn untextured and white. */

/* A prelit colour reaches the GS as colour * material * 128.1 / 255 where it is drawn textured, and the GS computes texel * colour / 128: the
 * texel times the byte over 255, with 0xFF as 1.0. An untextured GS draw shows its vertex colour as it is, 0xFF as 1.0 too. */

/* A geometry that RenderWare lights (rpGEOMETRYLIGHT with normals): its vertex colours are the prelit colours (black without)
 * and the shader adds the lights. */
static int geometry_lit(const P4GeomView *v)
{
    return (v->flags & 0x20) != 0 && (v->flags & 0x10) != 0 && v->normals != NULL;
}

static void vertex_colour(uint8_t out[4], const uint8_t *prelit, int32_t i, int lit)
{
    if (prelit != NULL) {
        if (lit) {
            memcpy(out, prelit + (size_t)i * 4u, 4);
        } else {
            memcpy(out, prelit + (size_t)i * 4u, 4);
        }
    } else if (lit) {
        out[0] = out[1] = out[2] = 0;
        out[3] = 0xFF;
    } else {
        memset(out, 0xFF, 4);
    }
}


/* The vertices of a geometry or sector as the shaders read them (position, normal, UV sets, colour), and the bounds of their positions. */
static inline __attribute__((always_inline)) void fill_vertices(const P4GeomView *g, P4AtomicVertex *vertices, float bmin[3], float bmax[3])
{
    int32_t i;
    int axis;

    /* Written out, not as a loop (Izanagi 947b030dc8, queue 001307): Apple clang turns a loop of constant stores into a call of memset_pattern16, which the CRT guard
     * (tools/crt_guard.py) rejects in game code. */
    bmin[0] = 1e30f;
    bmin[1] = 1e30f;
    bmin[2] = 1e30f;
    bmax[0] = -1e30f;
    bmax[1] = -1e30f;
    bmax[2] = -1e30f;
    for (i = 0; i < g->numVertices; i++) {
        P4AtomicVertex *v = &vertices[i];

        memcpy(v->pos, (const uint8_t *)g->verts + (size_t)i * 12u, 12);
        for (axis = 0; axis < 3; axis++) {
            bmin[axis] = v->pos[axis] < bmin[axis] ? v->pos[axis] : bmin[axis];
            bmax[axis] = v->pos[axis] > bmax[axis] ? v->pos[axis] : bmax[axis];
        }
        if (g->normals && g->mesh != NULL) {
            /* A world sector's normals are RpVertexNormal: three signed bytes (scale 1/128) and a pad byte, not three floats. */
            const int8_t *packed = (const int8_t *)g->normals + (size_t)i * 4u;

            v->nrm[0] = (float)packed[0] * (1.0f / 128.0f);
            v->nrm[1] = (float)packed[1] * (1.0f / 128.0f);
            v->nrm[2] = (float)packed[2] * (1.0f / 128.0f);
            p4gl_unit_normal(v->nrm);
        } else if (g->normals) {
            memcpy(v->nrm, (const uint8_t *)g->normals + (size_t)i * 12u, 12);
        } else {
            memset(v->nrm, 0, 12);
        }
        if (g->uv) {
            memcpy(v->uv, (const uint8_t *)g->uv + (size_t)i * 8u, 8);
        } else {
            memset(v->uv, 0, 8);
        }
        memcpy(v->uv2, g->uv2 ? (const uint8_t *)g->uv2 + (size_t)i * 8u : (const uint8_t *)v->uv, 8);
        vertex_colour(v->rgba, g->prelit, i, geometry_lit(g));
    }
}

static int build_entry(P4AtomicCacheEntry *e, const P4GeomView *g)
{
    const int32_t numVertices = g->numVertices;
    const int32_t numMaterials = g->numMaterials;
    P4AtomicVertex *vertices = NULL;
    uint32_t *indices = NULL;
    uint32_t *cursor = NULL;
    uint32_t *ranges = NULL;
    uint8_t *alphaRange = NULL;
    P4Tri *tris = NULL;
    int32_t numTris = 0;
    uint32_t bucketCount;
    uint32_t total = 0;
    int32_t t;
    uint32_t b;
    GLuint buffers[2];
    GLuint vao = 0;

    if (numVertices <= 0 || numMaterials < 0 || numMaterials > P4_ATOMIC_MAX_MATERIALS || g->verts == NULL ||
        (g->mesh == NULL && (g->numTriangles <= 0 || g->triangles == NULL))) {
        return 0;
    }
    numTris = p4rw_gather_triangles(g, &tris);
    if (numTris < 0) {
        return 0;
    }

    bucketCount = (uint32_t)numMaterials + 1u;
    ranges = calloc(bucketCount * 2u, sizeof *ranges);
    alphaRange = malloc((size_t)bucketCount * 2u);
    cursor = calloc(bucketCount, sizeof *cursor);
    vertices = malloc((size_t)numVertices * sizeof *vertices);
    if (!ranges || !cursor || !vertices || !alphaRange) {
        goto fail;
    }
    for (b = 0; b < bucketCount; b++) {
        alphaRange[2u * b] = 255;
        alphaRange[2u * b + 1u] = 0;
    }

    fill_vertices(g, vertices, e->bmin, e->bmax);

    for (t = 0; t < numTris; t++) {
        uint8_t *ar = alphaRange + 2u * tris[t].bucket;
        int k;

        ranges[2u * tris[t].bucket + 1u] += 3;
        total += 3;
        for (k = 0; k < 3; k++) {
            const uint8_t a = vertices[tris[t].idx[k]].rgba[3];

            ar[0] = a < ar[0] ? a : ar[0];
            ar[1] = a > ar[1] ? a : ar[1];
        }
    }

    indices = malloc((size_t)total * sizeof *indices + sizeof *indices);
    if (!indices) {
        goto fail;
    }

    /* Prefix sums give each bucket's first index; cursor walks each bucket while filling. */
    {
        uint32_t start = 0;

        for (b = 0; b < bucketCount; b++) {
            ranges[2u * b] = start;
            cursor[b] = start;
            start += ranges[2u * b + 1u];
        }
    }

    for (t = 0; t < numTris; t++) {
        uint32_t slot = cursor[tris[t].bucket];

        indices[slot] = tris[t].idx[0];
        indices[slot + 1u] = tris[t].idx[1];
        indices[slot + 2u] = tris[t].idx[2];
        cursor[tris[t].bucket] = slot + 3u;
    }

    if (sVaoOn < 0) {
        sVaoOn = p4gl_gl_feature("P4PC_ATOMIC_VAO");
    }
    if (sVaoOn) {
        if (sVaoPoolCount != 0) {
            vao = sVaoPool[--sVaoPoolCount];
        } else {
            p4gl_glGenVertexArrays(1, &vao);
        }
        p4gl_glBindVertexArray(vao); /* the element buffer below becomes this array's */
    }
    p4gl_glGenBuffers(2, buffers);
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, buffers[0]);
    p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)numVertices * (GLsizeiptr)sizeof *vertices,
                      vertices, GL_STATIC_DRAW);
    p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffers[1]);
    p4gl_glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)total * (GLsizeiptr)sizeof *indices,
                      indices, GL_STATIC_DRAW);

    if (vao != 0) {
        p4gl_glEnableVertexAttribArray(0);
        p4gl_glEnableVertexAttribArray(1);
        p4gl_glEnableVertexAttribArray(2);
        p4gl_glEnableVertexAttribArray(3);
        p4gl_glEnableVertexAttribArray(4);
        entry_attribs(); /* the array buffer bound last is this entry's vertex buffer */
    }
    e->vao = vao;
    e->vbo = buffers[0];
    e->ibo = buffers[1];
    e->onRing = 0;
    e->ranges = ranges;
    e->alphaRange = alphaRange;
    e->numVertices = numVertices;
    e->numTriangles = g->numTriangles;
    e->numMaterials = numMaterials;
    e->verts = g->verts;
    e->normals = g->normals;
    e->prelit = g->prelit;
    e->uv = g->uv;
    e->uv2 = g->uv2;
    e->triangles = g->triangles;
    e->meshHeader = g->meshHeader;
    e->locked = g->locked;
    e->dead = 0;
    e->modelEdgeCount = 0;
    e->valid = 1;

    free(tris);
    free(indices);
    free(cursor);
    free(vertices);
    return 1;

fail:
    free(tris);
    free(indices);
    free(ranges);
    free(alphaRange);
    free(cursor);
    free(vertices);
    return 0;
}

/* The retail pipe clips a triangle with a vertex behind the camera at the near plane before the GS sees it, and gives the new vertices the colour, texture coordinates and fog
 * byte of the 3D points (the vertex fog byte is linear in the camera depth, so the vertex shader's value at the new vertex, which lies at the near plane, is the same). The
 * GS's affine interpolation of the colour is then taken between vertices in front of the camera, which is what the clip-w scaling of the vertex shader emulates and is exact
 * only there: a vertex behind the camera has a negative w, and the scaled values blow up. The rain mist of the morning of 05/07 (a slab from in front of the camera to behind
 * it, vertex alpha 0xcb to 0, fog byte 0.22 to 1) drew a hard-edged bright band across the stone wall (public issue 19, "the line"). The other planes of p4viewcut.h cut an
 * atomic the same way. A draw with a vertex outside a plane it is cut at is therefore drawn from a clipped copy of its triangles (clip_prepare). The bounds of the positions (the cache entry's, found at the build) clear the draws that
 * cannot reach a plane without touching their vertices; a draw whose bounds do reach it is confirmed vertex by vertex (stopping at the first). Skinned meshes (positions in
 * world space, rebuilt every frame) are left alone. P4PC_NEARPLANE=0 turns the clipping off. */
static inline float clip_within(const float plane[4], const float *p)
{
    return plane[0] * p[0] + plane[1] * p[1] + plane[2] * p[2] + plane[3];
}

static unsigned draw_crosses_planes(const P4AtomicCacheEntry *e, const P4GeomView *gv, const float plane[P4_VIEW_PLANES][4], unsigned planes)
{
    const float *positions = (const float *)gv->verts;
    unsigned crossed = 0;
    int k;
    int32_t i;

    if (positions == NULL) {
        return 0;
    }
    for (k = 0; k < P4_VIEW_PLANES; k++) {
        const float *n = plane[k];
        float least = n[3];

        if ((planes >> k & 1u) == 0) {
            continue;
        }
        for (i = 0; i < 3; i++) {
            least += n[i] * (n[i] < 0.0f ? e->bmax[i] : e->bmin[i]);
        }
        for (i = 0; least < 0.0f && i < gv->numVertices; i++) {
            if (clip_within(n, positions + 3 * i) < 0.0f) {
                crossed |= 1u << k;
                break;
            }
        }
    }
    return crossed;
}

/* The planes the draw is cut at, over its positions, and which of them it crosses. The near one stands a little past the
 * camera's own. A mesh fitted to the layout's canvas is moved after this (canvasScale, canvasShift): the near plane alone. */
static unsigned draw_cut_planes(const P4AtomicCacheEntry *e, const P4GeomView *gv, const void *atomic, const void *camera, int sector, const float mvp[16],
                                float plane[P4_VIEW_PLANES][4])
{
    static int enabled = -1;
    const float nearPlane = f32_at(camera, P4_CAMERA_NEAR);
    unsigned planes = P4_VIEW_NEAR_BIT;
    float rows[16];
    int i;

    if (enabled < 0) {
        enabled = p4gl_gl_feature("P4PC_NEARPLANE");
    }
    if (!enabled || fabsf(mvp[3]) + fabsf(mvp[7]) + fabsf(mvp[11]) < 1e-6f) {
        return 0; /* a parallel camera (the field's shadow camera): w is 1 everywhere and its near plane is a depth, not a w */
    }
    if (!sector && p4gl_layout_model_scale() == 1.0f) {
        float sphere[4], toCamera[4][4], worldToClip[16];

        p4rw_atomic_sphere(atomic, sphere);
        if (p4gl_camera_object_matrix(NULL, camera, toCamera, worldToClip)) {
            for (i = 0; i < 16; i++) {
                rows[i] = worldToClip[(i & 3) * 4 + (i >> 2)];
            }
            planes = p4_view_cut(sphere, rows);
        }
    }
    for (i = 0; i < 16; i++) {
        rows[i] = mvp[(i & 3) * 4 + (i >> 2)];
    }
    for (i = 0; i < P4_VIEW_PLANES; i++) {
        p4_view_plane(rows, &kP4ViewPlane[i], kP4ViewPlane[i].reach, plane[i]);
    }
    memcpy(plane[P4_VIEW_NEAR], rows + 12, sizeof plane[P4_VIEW_NEAR]);
    plane[P4_VIEW_NEAR][3] -= nearPlane * 1.001f + 1e-4f;
    return draw_crosses_planes(e, gv, plane, planes);
}

static inline __attribute__((always_inline)) void clip_lerp(P4AtomicVertex *o, const P4AtomicVertex *a, const P4AtomicVertex *b, float t)
{
    int k;

    for (k = 0; k < 3; k++) {
        o->pos[k] = a->pos[k] + (b->pos[k] - a->pos[k]) * t;
        o->nrm[k] = a->nrm[k] + (b->nrm[k] - a->nrm[k]) * t;
    }
    for (k = 0; k < 2; k++) {
        o->uv[k] = a->uv[k] + (b->uv[k] - a->uv[k]) * t;
        o->uv2[k] = a->uv2[k] + (b->uv2[k] - a->uv2[k]) * t;
    }
    for (k = 0; k < 4; k++) {
        const float c = (float)a->rgba[k] + ((float)b->rgba[k] - (float)a->rgba[k]) * t + 0.5f;

        o->rgba[k] = (uint8_t)(c < 0.0f ? 0.0f : c > 255.0f ? 255.0f : c);
    }
}

/* Scratch of the clipped draw, grown to the largest draw seen and kept. */
static P4AtomicVertex *sClipVerts;
static size_t sClipVertCap;
static P4Tri *sClipOut;
static size_t sClipOutCap;
static uint32_t *sClipIndices;
static size_t sClipIndexCap;
static uint32_t *sClipRanges;
static size_t sClipRangeCap;
static uint8_t *sClipOutside; /* the planes each vertex is outside of */
static size_t sClipOutsideCap;

static inline __attribute__((always_inline)) int clip_grow(void **p, size_t *cap, size_t need, size_t unit)
{
    if (need > *cap) {
        void *grown = realloc(*p, need * unit);

        if (grown == NULL) {
            return 0;
        }
        *p = grown;
        *cap = need;
    }
    return 1;
}

/* P4PC_NEAR_CACHE=0 (Orpheus only; Izanagi has no switch for it): the vertices of a draw across the camera plane are filled again from the guest's arrays on every draw, as before
 * Izanagi's a338b1d0c4 (for A/B captures and timing of the cache alone; P4PC_NEARPLANE=0 turns the whole clipping off). Read once. */
static int near_cache_enabled(void)
{
    static int enabled = -1;

    if (enabled < 0) {
        enabled = p4gl_gl_feature("P4PC_NEAR_CACHE");
    }
    return enabled;
}

/* Fills *out with a copy of *e whose buffers hold the draw's triangles clipped at the planes `crossed` (the triangles within them unchanged, the ones outside one dropped, the
 * ones across them cut, the new vertices appended). Returns 0 when the scratch cannot be had; the draw then goes on unclipped. */
static inline __attribute__((always_inline)) int clip_prepare(P4AtomicCacheEntry *e, const P4GeomView *g, const float plane[P4_VIEW_PLANES][4], unsigned crossed, P4AtomicCacheEntry *out)
{
    const uint32_t most = (uint32_t)__builtin_popcount(crossed); /* the corners a triangle gains */
    const uint32_t buckets = (uint32_t)g->numMaterials + 1u;
    P4Tri *tris = NULL;
    int32_t numTris;
    int32_t t;
    int32_t i;
    uint32_t nv;
    uint32_t nOut = 0;
    uint32_t b;
    uint32_t total = 0;
    float bmin[3], bmax[3];

    numTris = p4rw_gather_triangles(g, &tris);
    if (numTris < 0) {
        return 0;
    }
    if (!clip_grow((void **)&sClipVerts, &sClipVertCap, (size_t)g->numVertices + 2u * most * (size_t)numTris + 1u, sizeof *sClipVerts) ||
        !clip_grow((void **)&sClipOut, &sClipOutCap, (1u + most) * (size_t)numTris + 1u, sizeof *sClipOut) ||
        !clip_grow((void **)&sClipIndices, &sClipIndexCap, 3u * (1u + most) * (size_t)numTris + 1u, sizeof *sClipIndices) ||
        !clip_grow((void **)&sClipRanges, &sClipRangeCap, 2u * (size_t)buckets, sizeof *sClipRanges) ||
        !clip_grow((void **)&sClipOutside, &sClipOutsideCap, (size_t)g->numVertices, sizeof *sClipOutside)) {
        free(tris);
        return 0;
    }
    if (e->cpuVerts != NULL) {
        memcpy(sClipVerts, e->cpuVerts, (size_t)g->numVertices * sizeof *sClipVerts);
    } else {
        fill_vertices(g, sClipVerts, bmin, bmax);
        e->cpuVerts = near_cache_enabled() ? malloc((size_t)g->numVertices * sizeof *sClipVerts) : NULL; /* the draw does not need them: no memory, filled every time */
        if (e->cpuVerts != NULL) {
            memcpy(e->cpuVerts, sClipVerts, (size_t)g->numVertices * sizeof *sClipVerts);
        }
    }
    for (i = 0; i < g->numVertices; i++) {
        int k;

        sClipOutside[i] = 0;
        for (k = 0; k < P4_VIEW_PLANES; k++) {
            if ((crossed >> k & 1u) != 0 && !(clip_within(plane[k], sClipVerts[i].pos) >= 0.0f)) {
                sClipOutside[i] |= (uint8_t)(1u << k);
            }
        }
    }
    nv = (uint32_t)g->numVertices;
    for (t = 0; t < numTris; t++) {
        const P4Tri *tri = &tris[t];
        const uint8_t *o = sClipOutside;
        const unsigned across = o[tri->idx[0]] | o[tri->idx[1]] | o[tri->idx[2]];
        uint32_t poly[2][3 + P4_VIEW_PLANES];
        int now = 0;
        int n = 3;
        int k;

        if (across == 0) {
            sClipOut[nOut++] = *tri;
            continue;
        }
        if ((o[tri->idx[0]] & o[tri->idx[1]] & o[tri->idx[2]]) != 0) {
            continue;
        }
        memcpy(poly[0], tri->idx, sizeof tri->idx);
        for (k = 0; k < P4_VIEW_PLANES && n != 0; k++) {
            const uint32_t *from = poly[now];
            uint32_t *to = poly[now ^ 1];
            int left = 0;
            int c;

            if ((across >> k & 1u) == 0) {
                continue;
            }
            for (c = 0; c < n && left < 3 + (int)most; c++) { /* rounding must not leave it a corner more than it can have */
                const uint32_t ia = from[c];
                const uint32_t ib = from[c + 1 == n ? 0 : c + 1];
                const float da = clip_within(plane[k], sClipVerts[ia].pos);
                const float db = clip_within(plane[k], sClipVerts[ib].pos);

                if (da >= 0.0f) {
                    to[left++] = ia;
                }
                if ((da >= 0.0f) != (db >= 0.0f) && left < 3 + (int)most && nv < sClipVertCap) {
                    clip_lerp(&sClipVerts[nv], &sClipVerts[ia], &sClipVerts[ib], da / (da - db));
                    to[left++] = nv++;
                }
            }
            n = left < 3 ? 0 : left;
            now ^= 1;
        }
        for (k = 2; k < n; k++) {
            sClipOut[nOut].idx[0] = poly[now][0];
            sClipOut[nOut].idx[1] = poly[now][k - 1];
            sClipOut[nOut].idx[2] = poly[now][k];
            sClipOut[nOut].bucket = tri->bucket;
            nOut++;
        }
    }
    free(tris);
    for (b = 0; b < buckets; b++) {
        sClipRanges[2u * b + 1u] = 0;
    }
    for (t = 0; t < (int32_t)nOut; t++) {
        sClipRanges[2u * sClipOut[t].bucket + 1u] += 3u;
    }
    for (b = 0; b < buckets; b++) {
        sClipRanges[2u * b] = total;
        total += sClipRanges[2u * b + 1u];
        sClipRanges[2u * b + 1u] = 0; /* the fill below counts it up again */
    }
    for (t = 0; t < (int32_t)nOut; t++) {
        const uint32_t bucket = sClipOut[t].bucket;
        const uint32_t slot = sClipRanges[2u * bucket] + sClipRanges[2u * bucket + 1u];

        sClipIndices[slot] = sClipOut[t].idx[0];
        sClipIndices[slot + 1u] = sClipOut[t].idx[1];
        sClipIndices[slot + 2u] = sClipOut[t].idx[2];
        sClipRanges[2u * bucket + 1u] += 3u;
    }
    if (sClipVbo == 0) {
        GLuint buffers[2];

        if (sVaoOn) {
            p4gl_glGenVertexArrays(1, &sClipVao);
        }
        p4gl_glGenBuffers(2, buffers);
        sClipVbo = buffers[0];
        sClipIbo = buffers[1];
    }
    if (sClipVao != 0) {
        p4gl_glBindVertexArray(sClipVao);
    }
    if (sClipVao != 0 && p4gl_ring_usable()) {
        /* the streaming ring: a memcpy into storage that stays mapped, the vertex attributes and the index offset point at it (no glBufferData, no orphaning) */
        const size_t vo = p4gl_ring_put(sClipVerts, (size_t)nv * sizeof *sClipVerts);
        const size_t io = vo != P4GL_RING_NONE ? p4gl_ring_put(sClipIndices, (size_t)total * sizeof *sClipIndices) : P4GL_RING_NONE;

        if (io != P4GL_RING_NONE) {
            p4gl_glBindBuffer(GL_ARRAY_BUFFER, p4gl_ring_buffer());
            p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, p4gl_ring_buffer());
            p4gl_glEnableVertexAttribArray(0);
            p4gl_glEnableVertexAttribArray(1);
            p4gl_glEnableVertexAttribArray(2);
            p4gl_glEnableVertexAttribArray(3);
            p4gl_glEnableVertexAttribArray(4);
            entry_attribs_at(vo);
            sIndexBase = io;
            *out = *e;
            out->vao = sClipVao;
            out->vbo = sClipVbo;
            out->ibo = sClipIbo;
            out->ranges = sClipRanges;
            return 1;
        }
    }
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, sClipVbo);
    p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nv * (GLsizeiptr)sizeof *sClipVerts, sClipVerts, GL_STREAM_DRAW);
    p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sClipIbo);
    p4gl_glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)total * (GLsizeiptr)sizeof *sClipIndices, sClipIndices, GL_STREAM_DRAW);
    if (sClipVao != 0) {
        p4gl_glEnableVertexAttribArray(0);
        p4gl_glEnableVertexAttribArray(1);
        p4gl_glEnableVertexAttribArray(2);
        p4gl_glEnableVertexAttribArray(3);
        p4gl_glEnableVertexAttribArray(4);
        entry_attribs(); /* the array buffer bound last is the clipped copy's vertex buffer */
    }
    *out = *e;
    out->vao = sClipVao;
    out->vbo = sClipVbo;
    out->ibo = sClipIbo;
    out->ranges = sClipRanges;
    return 1;
}

/* Find the cache entry for this geometry or sector, or build one into the next round-robin slot. The
 * key is the array pointers and counts plus lockedSinceLastInst. */
static P4AtomicCacheEntry *cache_lookup_or_build(const P4GeomView *g)
{
    P4AtomicCacheEntry *e;
    uint32_t slot;
    int i;

    const uint32_t bucket = cache_hash(g->verts, g->triangles, g->numVertices);

    for (i = sCacheHash[bucket]; i != 0; i = e->hashNext) {
        e = &sCache[i - 1];
        if (e->valid && !e->dead && e->verts == g->verts && e->normals == g->normals && e->prelit == g->prelit &&
            e->uv == g->uv && e->uv2 == g->uv2 && e->triangles == g->triangles && e->meshHeader == g->meshHeader && e->numVertices == g->numVertices &&
            e->numTriangles == g->numTriangles && e->numMaterials == g->numMaterials &&
            e->locked == g->locked) {
            return e;
        }
    }

    slot = sCacheNext;
    sCacheNext = (sCacheNext + 1u) % P4_ATOMIC_CACHE_SIZE;
    e = &sCache[slot];
    cache_free_entry(e);
    if (!build_entry(e, g)) {
        cache_free_entry(e);
        return NULL;
    }
    e->hashNext = sCacheHash[bucket];
    sCacheHash[bucket] = (uint16_t)(slot + 1u);
    p4pc_heap_observer_add(cache_block_freed);
    sCachePages[P4_ATOMIC_PAGE(e->verts)]++;
    sCachePages[P4_ATOMIC_PAGE(e->triangles)]++;
    if (g->lockedAddr != NULL) {
        /* RenderWare clears lockedSinceLastInst when it instances the geometry, which the retail pipe does on every draw; here the cache entry is the instance.
         * Cleared, the next RpGeometryLock of an effect that rewrites its vertices every frame (the strike star and rays, 30 + 30 + 2 atomics of line vertices)
         * changes the key and the entry is rebuilt; left set, the key never changed and the first frame's vertices were drawn for ever. */
        *g->lockedAddr = 0;
        e->locked = 0;
    }
    return e;
}



static int sSkinDirty = -1; /* P4PC_SKIN_DIRTY=1: track palette changes at the matrix stores */
static inline __attribute__((always_inline)) int bytes_equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    size_t i;
    uint8_t diff = 0;

    /* On a dirty pose, reject the other slots on the first differing bytes
     * instead of reducing all eight palettes. Still check every guest vertex
     * stream: they have no reliable write barrier. */
    if (sSkinDirty == 1) return memcmp(a, b, n) == 0;
    for (i = 0; i < n; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

/* The static part of a skinned vertex (texture coordinates, colour) of the entry, kept while its sources are the bytes it was made from. */
static inline __attribute__((always_inline)) int skin_static_current(const P4AtomicCacheEntry *e, int32_t numVertices, const uint8_t *uv, const uint8_t *uv2, const uint8_t *prelit, int lit)
{
    const size_t uvBytes = uv != NULL ? (size_t)numVertices * 8u : 0u;
    const size_t uv2Bytes = uv2 != NULL ? (size_t)numVertices * 8u : 0u;
    const size_t preBytes = prelit != NULL ? (size_t)numVertices * 4u : 0u;

    return e->skinStatic != NULL && e->skinSrc != NULL && e->skinLit == (uint8_t)lit && e->skinHasUv == (uv != NULL) && e->skinHasUv2 == (uv2 != NULL) &&
           e->skinHasPrelit == (prelit != NULL) && (uvBytes == 0 || bytes_equal(e->skinSrc, uv, uvBytes)) &&
           (uv2Bytes == 0 || bytes_equal(e->skinSrc + uvBytes, uv2, uv2Bytes)) &&
           (preBytes == 0 || bytes_equal(e->skinSrc + uvBytes + uv2Bytes, prelit, preBytes));
}

/* The static bytes of a vertex are its uv, rgba and uv2, the contiguous run of P4AtomicVertex from `uv` on. */
#define P4_SKIN_STATIC_BYTES 20u
_Static_assert(offsetof(P4AtomicVertex, rgba) == offsetof(P4AtomicVertex, uv) + 8 && offsetof(P4AtomicVertex, uv2) == offsetof(P4AtomicVertex, rgba) + 4 &&
               sizeof(P4AtomicVertex) == offsetof(P4AtomicVertex, uv2) + 8, "skin static run");

static inline __attribute__((always_inline)) void skin_static_build(P4AtomicCacheEntry *e, int32_t numVertices, const uint8_t *uv, const uint8_t *uv2, const uint8_t *prelit, int lit)
{
    const size_t uvBytes = uv != NULL ? (size_t)numVertices * 8u : 0u;
    const size_t uv2Bytes = uv2 != NULL ? (size_t)numVertices * 8u : 0u;
    const size_t preBytes = prelit != NULL ? (size_t)numVertices * 4u : 0u;
    uint8_t aLo = 255, aHi = 0;
    int32_t i;

    free(e->skinStatic);
    free(e->skinSrc);
    e->skinStatic = malloc((size_t)numVertices * P4_SKIN_STATIC_BYTES);
    e->skinSrc = malloc(uvBytes + uv2Bytes + preBytes + 1u);
    if (e->skinStatic == NULL || e->skinSrc == NULL) { /* no memory: the vertices are made every frame */
        free(e->skinStatic);
        free(e->skinSrc);
        e->skinStatic = e->skinSrc = NULL;
        return;
    }
    for (i = 0; i < numVertices; i++) {
        uint8_t *o = e->skinStatic + (size_t)i * P4_SKIN_STATIC_BYTES;
        float t[2] = {0.0f, 0.0f};

        if (uv != NULL) {
            memcpy(t, uv + (size_t)i * 8u, 8);
        }
        memcpy(o, t, 8);
        vertex_colour(o + 8, prelit, i, lit);
        memcpy(o + 12, uv2 != NULL ? uv2 + (size_t)i * 8u : (const uint8_t *)t, 8);
        aLo = o[11] < aLo ? o[11] : aLo;
        aHi = o[11] > aHi ? o[11] : aHi;
    }
    if (uvBytes != 0) {
        memcpy(e->skinSrc, uv, uvBytes);
    }
    if (uv2Bytes != 0) {
        memcpy(e->skinSrc + uvBytes, uv2, uv2Bytes);
    }
    if (preBytes != 0) {
        memcpy(e->skinSrc + uvBytes + uv2Bytes, prelit, preBytes);
    }
    e->skinLit = (uint8_t)lit;
    e->skinHasUv = uv != NULL;
    e->skinHasUv2 = uv2 != NULL;
    e->skinHasPrelit = prelit != NULL;
    e->skinStaticLo = aLo;
    e->skinStaticHi = aHi;
}

/* Rebuilds the entry's vertex buffer from the skinned geometry. Returns 1 when the skin applied. */
static int sSkinFast = -1;
static int sSkinSimd = -1;
static int sSkinWantBounds; /* the next skin_upload also finds the bounds of the positions (the caller's draw copies only the rectangle they project to: p4gl_date_rect.h) */

static int skin_upload(P4AtomicCacheEntry *e, const void *geometry, const void *morph, const void *skin,
                       const void *hier)
{
    static P4AtomicVertex *scratch;
    static int32_t scratchCap;
    const int32_t numVertices = i32_at(geometry, P4_GEOM_NUMVERTICES);
    const int32_t numBones = i32_at(skin, P4_SKIN_NUMBONES);
    const int32_t numNodes = i32_at(hier, P4_HANIM_NUMNODES);
    const float *skinToBone = ptr_at(skin, P4_SKIN_MATRICES);
    const uint32_t *indices = ptr_at(skin, P4_SKIN_INDICES);
    const float *weights = ptr_at(skin, P4_SKIN_WEIGHTS);
    const float *nodes = ptr_at(hier, P4_HANIM_MATRICES);
    const uint8_t *verts = ptr_at(morph, P4_MORPH_VERTS);
    const uint8_t *normals = ptr_at(morph, P4_MORPH_NORMALS);
    const uint8_t *uv = ptr_at(geometry, P4_GEOM_TEXCOORDS);
    const uint8_t *prelit = ptr_at(geometry, P4_GEOM_PRELIT);
    const uint8_t *uv2;
    static float bones[P4_MAX_BONES][16] __attribute__((aligned(16)));
    int32_t i;
    int32_t usable;
    uint8_t aLo = 255, aHi = 0;
    int lit, useStatic, haveNormals;
    P4GeomView gv;

    p4rw_view_geometry(&gv, geometry, morph);
    uv2 = gv.uv2;
    if (numBones <= 0 || numNodes <= 0 || skinToBone == NULL || indices == NULL || weights == NULL || nodes == NULL ||
        verts == NULL || numVertices <= 0) {
        return 0;
    }
    usable = numBones < numNodes ? numBones : numNodes;
    if (usable > P4_MAX_BONES) {
        usable = P4_MAX_BONES;
    }
    if (sSkinSimd < 0) {
        sSkinSimd = P4GL_SKIN_SIMD && p4gl_gl_feature("P4PC_SKIN_SIMD"); /* 0: the scalar kernels (p4gl_skin.h), the same bits */
    }
#if P4GL_SKIN_SIMD
    if (sSkinSimd) {
        p4gl_skin_bones_simd(skinToBone, nodes, usable, bones);
    } else
#endif
    {
        p4gl_skin_bones_scalar(skinToBone, nodes, usable, bones);
    }
    if (scratchCap < numVertices) {
        free(scratch);
        scratch = malloc((size_t)numVertices * sizeof *scratch);
        scratchCap = scratch != NULL ? numVertices : 0;
        if (scratch == NULL) {
            return 0;
        }
    }
    if (sSkinFast < 0) {
        sSkinFast = p4gl_gl_feature("P4PC_SKIN_FAST"); /* 0: the vertex colours, texture coordinates and normals of every vertex are made every frame, as they were */
    }
    haveNormals = normals != NULL || !sSkinFast; /* without normals the vertex's normal is zero, nothing to blend (the shader reads none) */
    lit = geometry_lit(&gv);
    useStatic = sSkinFast && numVertices == e->numVertices;
    if (useStatic && !skin_static_current(e, numVertices, uv, uv2, prelit, lit)) {
        skin_static_build(e, numVertices, uv, uv2, prelit, lit);
    }
    useStatic = useStatic && e->skinStatic != NULL;
#if P4GL_SKIN_SIMD
    if (sSkinSimd) {
        p4gl_skin_verts_simd((uint8_t *)scratch, sizeof *scratch, verts, normals, weights, indices, (const float (*)[16])bones, usable, numVertices, haveNormals);
    } else
#endif
    {
        p4gl_skin_verts_scalar((uint8_t *)scratch, sizeof *scratch, verts, normals, weights, indices, (const float (*)[16])bones, usable, numVertices, haveNormals);
    }
    for (i = 0; i < numVertices; i++) {
        P4AtomicVertex *v = &scratch[i];

        if (useStatic) {
            memcpy(v->uv, e->skinStatic + (size_t)i * P4_SKIN_STATIC_BYTES, P4_SKIN_STATIC_BYTES); /* uv, rgba, uv2: the vertex's last 20 bytes */
            continue;
        }
        if (uv != NULL) {
            memcpy(v->uv, uv + (size_t)i * 8u, 8);
        } else {
            v->uv[0] = v->uv[1] = 0.0f;
        }
        memcpy(v->uv2, uv2 != NULL ? uv2 + (size_t)i * 8u : (const uint8_t *)v->uv, 8);
        vertex_colour(v->rgba, prelit, i, lit);
        aLo = v->rgba[3] < aLo ? v->rgba[3] : aLo;
        aHi = v->rgba[3] > aHi ? v->rgba[3] : aHi;
    }
    if (useStatic) {
        aLo = e->skinStaticLo;
        aHi = e->skinStaticHi;
    }
    e->skinAlphaLo = aLo;
    e->skinAlphaHi = aHi;
    e->skinBounds = 0;
    if (sSkinWantBounds) {
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        int k;

        for (i = 0; i < numVertices; i++) {
            for (k = 0; k < 3; k++) {
                const float c = scratch[i].pos[k];

                lo[k] = c < lo[k] ? c : lo[k];
                hi[k] = c > hi[k] ? c : hi[k];
            }
        }
        for (k = 0; k < 3; k++) {
            e->skinMin[k] = lo[k];
            e->skinMax[k] = hi[k];
        }
        e->skinBounds = 1;
    }
    if (e->vao != 0 && p4gl_ring_usable()) {
        /* the streaming ring (p4gl_ring.h): one memcpy into storage that stays mapped; the entry's vertex array (bound by the caller) reads it from that offset */
        const size_t off = p4gl_ring_put(scratch, (size_t)numVertices * sizeof *scratch);

        if (off != P4GL_RING_NONE) {
            p4gl_glBindBuffer(GL_ARRAY_BUFFER, p4gl_ring_buffer());
            entry_attribs_at(off);
            e->onRing = 1;
            return 1;
        }
    }
    p4gl_glBindBuffer(GL_ARRAY_BUFFER, e->vbo);
    p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)numVertices * (GLsizeiptr)sizeof *scratch, scratch, GL_DYNAMIC_DRAW);
    if (e->onRing) {
        entry_attribs(); /* back to the entry's own buffer */
        e->onRing = 0;
    }
    return 1;
}

static int sGpuSkin = -1; /* the vertex shader skins (skin_gpu_prepare); P4PC_GPU_SKIN=0: skin_upload's CPU blend (on by default since an earlier batch: as close to retail frames as the CPU blend, docs/platform/performance.md) */
static unsigned sGpuSkinDraws; /* draws set up by skin_gpu_prepare (tests/render_smoke.c) */

/* A skinning program that does not build (a driver that refuses the uniform block or the shader) switches GPU skinning off for good: the draws after this one take skin_upload's CPU route
 * (the draw that found it is lost, one frame of one model). */
static void skin_gpu_program_failed(void)
{
    sGpuSkin = 0;
}
static int sGpuSkinDiag = -1; /* P4PC_GPU_SKIN_DIAG=1: every bounds is checked against the CPU skinner's positions and the ratio of the boxes counted (printed by p4gl_atomic_draw) */
static unsigned long long sDiagDraws, sDiagViolations;
static double sDiagVolumeRatio, sDiagExtentRatio[3];

/* The diagnostic: skins on the CPU as skin_upload does and compares the posed bounds with the exact ones. */
static __attribute__((noinline)) void skin_bounds_diag(const uint8_t *verts, const uint8_t *normals, const float *weights, const uint32_t *indices, const float (*bones)[16], int32_t usable,
                             int32_t numVertices, const float lo[3], const float hi[3])
{
    static P4AtomicVertex *scratch;
    static int32_t scratchCap;
    float xlo[3] = {1e30f, 1e30f, 1e30f}, xhi[3] = {-1e30f, -1e30f, -1e30f};
    double vol = 1.0, xvol = 1.0;
    int32_t i;
    int k, bad = 0;

    if (scratchCap < numVertices) {
        free(scratch);
        scratch = malloc((size_t)numVertices * sizeof *scratch);
        scratchCap = scratch != NULL ? numVertices : 0;
    }
    if (scratch == NULL) {
        return;
    }
    p4gl_skin_verts_scalar((uint8_t *)scratch, sizeof *scratch, verts, normals, weights, indices, bones, usable, numVertices, 0);
    for (i = 0; i < numVertices; i++) {
        for (k = 0; k < 3; k++) {
            const float c = scratch[i].pos[k];

            xlo[k] = c < xlo[k] ? c : xlo[k];
            xhi[k] = c > xhi[k] ? c : xhi[k];
            bad |= !(c >= lo[k] && c <= hi[k]);
        }
    }
    for (k = 0; k < 3; k++) {
        vol *= (double)(hi[k] - lo[k]);
        xvol *= (double)(xhi[k] - xlo[k]) + 1e-9;
        sDiagExtentRatio[k] += (double)(hi[k] - lo[k]) / ((double)(xhi[k] - xlo[k]) + 1e-6);
    }
    sDiagVolumeRatio += vol / xvol;
    sDiagViolations += (unsigned)bad;
    sDiagDraws++;
}

void p4gl_atomic_test_gpu_skin(int on)
{
    sGpuSkin = on != 0;
}

unsigned p4gl_atomic_test_gpu_skin_draws(void)
{
    return sGpuSkinDraws;
}

static void skin_attribs(void)
{
    const GLsizei stride = (GLsizei)sizeof(P4SkinVertex);

    p4gl_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(P4SkinVertex, v.pos));
    p4gl_glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(P4SkinVertex, v.nrm));
    p4gl_glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(P4SkinVertex, v.uv));
    p4gl_glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (const void *)offsetof(P4SkinVertex, v.rgba));
    p4gl_glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(P4SkinVertex, v.uv2));
    p4gl_glVertexAttribPointer(5, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, (const void *)offsetof(P4SkinVertex, bone)); /* the indices as the floats 0..255 */
    p4gl_glVertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, stride, (const void *)offsetof(P4SkinVertex, w));
}

/* Binds the uniform buffer that holds the first `usable` matrices of bones (a block of `size` bytes at least), filling one when none does. */
static __attribute__((noinline)) int skin_palette_bind_ring(const float (*bones)[16], int32_t usable, uint32_t size, const uint8_t *clean, int *hint)
{
    const size_t used = (size_t)usable * 64u;
    const unsigned long long generation = p4gl_ring_generation();
    int i, slot = -1, lru = 0;

    for (i = 0; i < P4_PALETTE_SLOTS; i++) {
        if (sRingPalette[i].bytes != NULL && sRingPalette[i].generation == generation && sRingPalette[i].size >= size &&
            (clean ? sRingPalette[i].bytes == clean : bytes_equal(sRingPalette[i].bytes, (const uint8_t *)bones, used))) {
            slot = i;
            break;
        }
        if (sRingPalette[i].bytes == NULL || (sRingPalette[lru].bytes != NULL && sRingPalette[i].stamp < sRingPalette[lru].stamp)) {
            lru = i;
        }
    }
    if (slot < 0) {
        const size_t offset = p4gl_ring_put_aligned(bones, size, 256u);

        if (offset == P4GL_RING_NONE) {
            return 0;
        }
        slot = lru;
        if (sRingPalette[slot].bytes == NULL) {
            sRingPalette[slot].bytes = malloc((size_t)P4_MAX_BONES * 64u);
            if (sRingPalette[slot].bytes == NULL) {
                return 0;
            }
        }
        P4GL_COUNT(paletteWrites, 1);
        P4GL_COUNT(paletteBytes, size);
        memcpy(sRingPalette[slot].bytes, bones, size);
        sRingPalette[slot].size = size;
        sRingPalette[slot].offset = offset;
        sRingPalette[slot].generation = generation;
    }
    *hint = slot;
    sRingPalette[slot].stamp = ++sPaletteClock;
    if (sRingPaletteBound != sRingPalette[slot].offset || sRingPaletteBoundSize != size || sPaletteBound != -2) {
        p4gl_glBindBufferRange(GL_UNIFORM_BUFFER, 0, p4gl_ring_buffer(), (ptrdiff_t)sRingPalette[slot].offset, (GLsizeiptr)size);
        sRingPaletteBound = sRingPalette[slot].offset;
        sRingPaletteBoundSize = size;
        sPaletteBound = -2; /* binding point 0 holds a ring range, not one of sPalette's buffers */
    }
    return 1;
}

static __attribute__((noinline)) void skin_palette_bind(const float (*bones)[16], int32_t usable, uint32_t size, const uint8_t *clean, int *hint)
{
    const size_t used = (size_t)usable * 64u;
    int i, slot = -1, lru = 0;

    if (p4gl_ring_usable()) {
        if (skin_palette_bind_ring(bones, usable, size, clean, hint)) return;
        clean = NULL; /* the hint was for the streaming ring, not a standalone UBO */
    }

    for (i = 0; i < P4_PALETTE_SLOTS; i++) {
        if (sPalette[i].buffer != 0 && sPalette[i].size >= size &&
            (clean ? sPalette[i].bytes == clean : bytes_equal(sPalette[i].bytes, (const uint8_t *)bones, used))) {
            slot = i;
            break;
        }
        if (sPalette[i].buffer == 0 || (sPalette[lru].buffer != 0 && sPalette[i].stamp < sPalette[lru].stamp)) {
            lru = i;
        }
    }
    if (slot < 0) {
        slot = lru;
        if (sPalette[slot].buffer == 0) {
            GLuint buffer;

            sPalette[slot].bytes = malloc((size_t)P4_MAX_BONES * 64u);
            if (sPalette[slot].bytes == NULL) {
                return;
            }
            p4gl_glGenBuffers(1, &buffer);
            sPalette[slot].buffer = buffer;
        }
        p4gl_glBindBuffer(GL_UNIFORM_BUFFER, sPalette[slot].buffer);
        p4gl_glBufferData(GL_UNIFORM_BUFFER, (GLsizeiptr)size, bones, GL_STREAM_DRAW);
        P4GL_COUNT(paletteWrites, 1);
        P4GL_COUNT(paletteBytes, size);
        memcpy(sPalette[slot].bytes, bones, size);
        sPalette[slot].size = size;
    }
    *hint = slot;
    sPalette[slot].stamp = ++sPaletteClock;
    if (sPaletteBound != slot) { /* (-2: binding point 0 holds a ring range, see skin_palette_bind_ring) */
        p4gl_glBindBufferBase(GL_UNIFORM_BUFFER, 0, sPalette[slot].buffer);
        sPaletteBound = slot;
    }
}

/* skin_upload with the blend of the vertices left to the vertex shader. What the CPU still does per draw: the bone matrices (skin-to-bone times node, in the thread's EE float mode, the same
 * bits as before), their upload (a palette of up to 256 bones, 64 bytes each, instead of 44 bytes of every vertex), and a comparison of the guest bytes the vertex buffer was made from. The vertex
 * buffer (bind-pose position and normal, texture coordinates, colour, bone indices, weights) is made once and again when one of those bytes changes. Returns 1 when the draw is set up (vertex array
 * bound, bucket and bone count chosen, palette uploaded; e->skinMin/skinMax hold conservative world bounds when sSkinWantBounds), 0 to leave the draw to skin_upload. The shader's float
 * operations are the GPU's (round to nearest, perhaps fused), so positions can differ from skin_upload's in the last bit or two: P4PC_GPU_SKIN is a divergence from the PS2's rounding. */
static __attribute__((noinline)) int skin_gpu_prepare(P4AtomicCacheEntry *e, const void *geometry, const void *morph, const void *skin, const void *hier)
{
    static float bones[P4_MAX_BONES][16] __attribute__((aligned(16)));
    const int32_t numVertices = i32_at(geometry, P4_GEOM_NUMVERTICES);
    const int32_t numBones = i32_at(skin, P4_SKIN_NUMBONES);
    const int32_t numNodes = i32_at(hier, P4_HANIM_NUMNODES);
    const float *skinToBone = ptr_at(skin, P4_SKIN_MATRICES);
    const uint32_t *indices = ptr_at(skin, P4_SKIN_INDICES);
    const float *weights = ptr_at(skin, P4_SKIN_WEIGHTS);
    const float *nodes = ptr_at(hier, P4_HANIM_MATRICES);
    const uint8_t *verts = ptr_at(morph, P4_MORPH_VERTS);
    const uint8_t *normals = ptr_at(morph, P4_MORPH_NORMALS);
    const uint8_t *uv = ptr_at(geometry, P4_GEOM_TEXCOORDS);
    const uint8_t *prelit = ptr_at(geometry, P4_GEOM_PRELIT);
    const uint8_t *uv2;
    const size_t nv = numVertices > 0 ? (size_t)numVertices : 0u;
    const size_t normalBytes = normals != NULL ? nv * 12u : 0u;
    P4GpuSkin *gs;
    int32_t usable;
    int lit, rebuild = 0, bucket;
    const uint8_t *clean = NULL;
    uint32_t size;
    P4GeomView gv;

    if (sGpuSkin < 0) {
        sGpuSkin = p4gl_gl_feature("P4PC_GPU_SKIN") && p4gl_glBindBufferBase != NULL; /* on unless P4PC_GPU_SKIN=0: the GPU's blend is not the EE's arithmetic, but against retail frames (PCSX2 software GS) it is as close as the CPU blend (docs/platform/performance.md) */
    }
    if (!sGpuSkin || !sVaoOn) {
        return 0;
    }
    p4rw_view_geometry(&gv, geometry, morph);
    uv2 = gv.uv2;
    if (numBones <= 0 || numNodes <= 0 || skinToBone == NULL || indices == NULL || weights == NULL || nodes == NULL || verts == NULL || numVertices <= 0 ||
        numVertices != e->numVertices) {
        return 0;
    }
    if (sSkinFast < 0) {
        sSkinFast = p4gl_gl_feature("P4PC_SKIN_FAST");
    }
    if (!sSkinFast) {
        return 0;
    }
    usable = numBones < numNodes ? numBones : numNodes;
    if (usable > P4_MAX_BONES) {
        usable = P4_MAX_BONES;
    }
    if (sSkinSimd < 0) {
        sSkinSimd = P4GL_SKIN_SIMD && p4gl_gl_feature("P4PC_SKIN_SIMD");
    }
    if (sSkinDirty < 0) sSkinDirty = p4gl_gl_opt_in("P4PC_SKIN_DIRTY");
    lit = geometry_lit(&gv);
    if (!skin_static_current(e, numVertices, uv, uv2, prelit, lit)) {
        skin_static_build(e, numVertices, uv, uv2, prelit, lit);
        rebuild = 1;
    }
    if (e->skinStatic == NULL) {
        return 0;
    }
    gs = e->gpu;
    if (gs == NULL) {
        gs = calloc(1, sizeof *gs);
        if (gs == NULL) {
            return 0;
        }
        e->gpu = gs;
    }
    if (gs->vbo == 0 || gs->src == NULL || gs->numVertices != numVertices || gs->hasNormals != (normals != NULL) || !bytes_equal(gs->src, verts, nv * 12u) ||
        (normals != NULL && !bytes_equal(gs->src + nv * 12u, normals, normalBytes)) || !bytes_equal(gs->src + nv * 12u + normalBytes, (const uint8_t *)weights, nv * 16u) ||
        !bytes_equal(gs->src + nv * 28u + normalBytes, (const uint8_t *)indices, nv * 4u)) {
        rebuild = 1;
    }
    if (rebuild) {
        P4SkinVertex *tmp = malloc(nv * sizeof *tmp);
        uint8_t *src = malloc(nv * 32u + normalBytes);
        size_t i;
        int k;

        if (tmp == NULL || src == NULL) {
            free(tmp);
            free(src);
            return 0;
        }
        memcpy(src, verts, nv * 12u);
        if (normals != NULL) {
            memcpy(src + nv * 12u, normals, normalBytes);
        }
        memcpy(src + nv * 12u + normalBytes, weights, nv * 16u);
        memcpy(src + nv * 28u + normalBytes, indices, nv * 4u);
        for (i = 0; i < nv; i++) {
            P4SkinVertex *o = &tmp[i];

            memcpy(o->v.pos, verts + i * 12u, 12);
            if (normals != NULL) {
                memcpy(o->v.nrm, normals + i * 12u, 12);
            } else {
                memset(o->v.nrm, 0, 12);
            }
            memcpy(o->v.uv, e->skinStatic + i * P4_SKIN_STATIC_BYTES, P4_SKIN_STATIC_BYTES); /* uv, rgba, uv2: the vertex's last 20 bytes */
            for (k = 0; k < 4; k++) {
                o->bone[k] = (uint8_t)((indices[i] >> (8 * k)) & 0xFFu);
                o->w[k] = p4gl_skin_weight_canon(weights[4 * i + (size_t)k]);
            }
        }
        if (gs->vbo == 0) {
            GLuint buffer;

            p4gl_glGenBuffers(1, &buffer);
            gs->vbo = buffer;
            if (sGVaoPoolCount != 0) {
                gs->vao = sGVaoPool[--sGVaoPoolCount];
            } else {
                p4gl_glGenVertexArrays(1, &gs->vao);
            }
            p4gl_glBindVertexArray(gs->vao);
            p4gl_glBindBuffer(GL_ARRAY_BUFFER, gs->vbo);
            p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, e->ibo); /* the array's own */
            for (k = 0; k < 7; k++) {
                p4gl_glEnableVertexAttribArray((GLuint)k);
            }
            p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * sizeof *tmp), tmp, GL_STATIC_DRAW);
            skin_attribs();
        } else {
            p4gl_glBindBuffer(GL_ARRAY_BUFFER, gs->vbo);
            p4gl_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(nv * sizeof *tmp), tmp, GL_STATIC_DRAW);
        }
        free(tmp);
        free(gs->src);
        gs->src = src;
        gs->numVertices = numVertices;
        gs->hasNormals = normals != NULL;
        gs->boxUsable = 0;
    }
    for (bucket = 0; bucket < P4_ATOMIC_SKIN_BUCKETS - 1 && usable > kSkinBucketBones[bucket]; bucket++) {
    }
    size = kSkinBucketBones[bucket] * 64u;
#if P4GL_SKIN_SIMD
    if (sSkinSimd) {
        if (sSkinDirty) {
            const int i = gs->paletteSlot;
            /* A ring range expires each frame. An evicted slot is still a valid
             * candidate: the stores below test against its CURRENT contents. */
            if (p4gl_ring_usable()) {
                if (sRingPalette[i].generation == p4gl_ring_generation() && sRingPalette[i].size >= size) clean = sRingPalette[i].bytes;
            } else if (sPalette[i].buffer && sPalette[i].size >= size) {
                clean = sPalette[i].bytes;
            }
        }
        if (clean != NULL) {
            if (p4gl_skin_write_bones(skinToBone, nodes, usable, bones, clean)) clean = NULL;
        } else {
            p4gl_skin_bones_simd(skinToBone, nodes, usable, bones);
        }
    } else
#endif
    {
        p4gl_skin_bones_scalar(skinToBone, nodes, usable, bones);
    }
    e->skinAlphaLo = e->skinStaticLo;
    e->skinAlphaHi = e->skinStaticHi;
    e->skinBounds = 0;
    if (sSkinWantBounds) {
        float lo[3], hi[3];

        if (gs->boxUsable != usable) {
            p4gl_skin_bind_boxes(&gs->boxes, verts, weights, indices, usable, numVertices);
            gs->boxUsable = usable;
        }
        if (p4gl_skin_posed_bounds(&gs->boxes, (const float (*)[16])bones, usable, lo, hi)) {
            memcpy(e->skinMin, lo, sizeof lo);
            memcpy(e->skinMax, hi, sizeof hi);
            e->skinBounds = 1;
            if (sGpuSkinDiag < 0) {
                sGpuSkinDiag = p4gl_gl_opt_in("P4PC_GPU_SKIN_DIAG");
            }
            if (sGpuSkinDiag) {
                skin_bounds_diag(verts, normals, weights, indices, bones, usable, numVertices, lo, hi);
            }
        }
    }
    P4GL_COUNT(skinned, 1);
    P4GL_COUNT(clean, clean != NULL);
    skin_palette_bind(bones, usable, size, clean, &gs->paletteSlot);
    p4gl_glBindVertexArray(gs->vao);
    sSkinBucket = bucket + 1;
    sD[23][3] = (float)usable;
    sGpuSkinDraws++;
    return 1;
}

/* Upload MVP and the normal matrix (upper-left 3x3 of the camera-space object matrix, transposed
 * from the row-vector rotation). A NULL frame is the identity LTM. Returns 0 for a degenerate
 * camera (src/render/p4gl_camera.c). */
static int upload_transforms(const void *atomicFrame, const void *camera, float mvpCol[16])
{
    const void *ltm = atomicFrame ? (const uint8_t *)atomicFrame + P4_FRAME_LTM : NULL;
    float m[4][4];
    float nrmCol[9];
    int r;
    int c;

    if (!p4gl_camera_object_matrix(ltm, camera, m, mvpCol)) {
        return 0;
    }
    for (c = 0; c < 3; c++) {
        for (r = 0; r < 3; r++) {
            nrmCol[c * 3 + r] = m[r][c];
        }
    }

    memcpy(sD[0], mvpCol, 16 * sizeof(float));
    for (c = 0; c < 3; c++) {
        memcpy(sD[4 + c], nrmCol + 3 * c, 3 * sizeof(float));
        sD[4 + c][3] = 0.0f;
    }
    {
        /* The object-to-world rotation (the LTM's right, up and at rows as the columns): world normals for the lights. */
        float rot[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

        if (ltm != NULL) {
            int row;

            for (row = 0; row < 3; row++) {
                memcpy(rot + 3 * row, (const uint8_t *)ltm + 16 * row, 12);
            }
        }
        for (c = 0; c < 3; c++) {
            memcpy(sD[7 + c], rot + 3 * c, 3 * sizeof(float));
            sD[7 + c][3] = 0.0f;
        }
    }
    return 1;
}

enum { MODEL_DIAGONAL, MODEL_VERTICAL_CROP, MODEL_HORIZONTAL_CROP };

/* The polygon topology and UV basis belong to the cached geometry, not to an
 * animation frame. Prepare once, without heap allocation or guest mutation. */
static int prepare_model_mask(P4AtomicCacheEntry *e)
{
    float p[8][2], tex[8][2], best = 0.0f;
    const int n = e->numVertices;
    unsigned count = 0;
    e->modelEdgeCount = 255;
    if (n < 3 || n > 8 || e->uv == NULL) return 0;
    for (int i = 0; i < n; i++) {
        memcpy(p[i], (const uint8_t *)e->verts + 12u * i, sizeof p[i]);
        memcpy(tex[i], (const uint8_t *)e->uv + 8u * i, sizeof tex[i]);
    }
    for (int a = 1; a < n; a++) for (int b = a + 1; b < n; b++) {
        const float d = (p[a][0] - p[0][0]) * (p[b][1] - p[0][1]) -
                        (p[b][0] - p[0][0]) * (p[a][1] - p[0][1]);
        if (fabsf(d) > fabsf(best)) {
            best = d;
            e->modelBasis[0] = (uint8_t)a;
            e->modelBasis[1] = (uint8_t)b;
        }
    }
    if (fabsf(best) < 0.000001f) return 0;
    for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++) {
        const float dx = p[b][0] - p[a][0], dy = p[b][1] - p[a][1];
        int side = 0, boundary = 1;
        for (int c = 0; c < n; c++) {
            const float cross = dx * (p[c][1] - p[a][1]) - dy * (p[c][0] - p[a][0]);
            const int current = cross > 0.000001f ? 1 : cross < -0.000001f ? -1 : 0;
            if (current != 0 && side != 0 && current != side) boundary = 0;
            if (current != 0) side = current;
        }
        if (!boundary) continue;
        if (count == 8) return 0;
        e->modelEdges[count][0] = (uint8_t)a;
        e->modelEdges[count][1] = (uint8_t)b;
        e->modelEdges[count][2] =
            fabsf(dx) <= 0.01f * fabsf(dy) && fabsf(tex[b][0] - tex[a][0]) < 0.01f
            ? MODEL_VERTICAL_CROP :
            fabsf(dy) <= 0.01f * fabsf(dx) && fabsf(tex[b][1] - tex[a][1]) < 0.01f
            ? MODEL_HORIZONTAL_CROP : MODEL_DIAGONAL;
        count++;
    }
    e->modelEdgeCount = (uint8_t)count;
    return count != 0;
}

/* EPL all-out art is already triangulated to a diagonal panel, not a rectangular
 * sprite. Cover that authored mask, then invert its scale in UV space so faces
 * retain their pixel size. Side portraits follow the retail outer screen edge;
 * their vertical translation follows the shared diagonal, not an arbitrary Y
 * offset. The attached glasses sparkle uses precisely the same translation. */
static int model_portrait_uv(P4AtomicCacheEntry *e, const float xy[8],
                             const float mvp[16], int portrait, float uv[3])
{
    float p[8][2];
    const int n = e->numVertices;
    const float ratio = p4gl_aspect_width();
    if (e->modelEdgeCount == 0 && !prepare_model_mask(e)) return 0;
    if (e->modelEdgeCount == 255) return 0;
    const int basisA = e->modelBasis[0], basisB = e->modelBasis[1];
    for (int i = 0; i < n; i++) {
        const float x = f32_at(e->verts, 12u * i);
        const float y = f32_at(e->verts, 12u * i + 4);
        const float z = f32_at(e->verts, 12u * i + 8);
        const float w = mvp[3] * x + mvp[7] * y + mvp[11] * z + mvp[15];
        if (fabsf(w) < 0.000001f) return 0;
        p[i][0] = (xy[0] * x + xy[2] * y + xy[4] * z + xy[6]) / w;
        p[i][1] = (xy[1] * x + xy[3] * y + xy[5] * z + xy[7]) / w;
    }
    const float determinant =
        (p[basisA][0] - p[0][0]) * (p[basisB][1] - p[0][1]) -
        (p[basisB][0] - p[0][0]) * (p[basisA][1] - p[0][1]);
    if (fabsf(determinant) < 0.000001f) return 0;
    float tx = 0.0f, ty = 0.0f;
    float cropLength = 0.0f, cropSide = 0.0f, diagonalLength = 0.0f;
    int diagonalA = 0, diagonalB = 0;
    const float canvasRatio = 640.0f * ratio / 448.0f;
    for (unsigned edge = 0; edge < e->modelEdgeCount; edge++) {
        const int a = e->modelEdges[edge][0], b = e->modelEdges[edge][1];
        const int crop = e->modelEdges[edge][2];
        const float dx = p[b][0] - p[a][0], dy = p[b][1] - p[a][1];
        const float length = dx * dx * canvasRatio * canvasRatio + dy * dy;
        if (crop != MODEL_DIAGONAL && length > cropLength) {
            cropLength = length;
            cropSide = crop == MODEL_VERTICAL_CROP ? p[a][0] + p[b][0] : 0.0f;
        }
        /* Three-member panels have steep dividers and retain their Y placement. */
        if (crop == MODEL_DIAGONAL && fabsf(dy) < fabsf(dx) * canvasRatio &&
            length > diagonalLength) {
            diagonalLength = length;
            diagonalA = a;
            diagonalB = b;
        }
    }
    if (cropSide != 0.0f) {
        tx = (cropSide < 0.0f ? -1.0f : 1.0f) * (1.0f - 1.0f / ratio);
        if (diagonalLength != 0.0f) {
            const float dx = p[diagonalB][0] - p[diagonalA][0];
            const float dy = p[diagonalB][1] - p[diagonalA][1];
            const float distance = dy * p[diagonalA][0] - dx * p[diagonalA][1];
            ty = (dy * tx - (ratio - 1.0f) * distance) / dx;
        }
    }
    uv[0] = ratio;
    for (int component = 0; component < 2; component++) {
        const float base = f32_at(e->uv, 4u * component);
        const float da = f32_at(e->uv, 8u * basisA + 4u * component) - base;
        const float db = f32_at(e->uv, 8u * basisB + 4u * component) - base;
        const float ax = (da * (p[basisB][1] - p[0][1]) -
                          db * (p[basisA][1] - p[0][1])) / determinant;
        const float ay = ((p[basisA][0] - p[0][0]) * db -
                          (p[basisB][0] - p[0][0]) * da) / determinant;
        const float origin = base - ax * p[0][0] - ay * p[0][1];
        uv[component + 1] = (1.0f - ratio) * origin - ax * tx - ay * ty;
    }
    sModelAnchor[portrait][0] = tx;
    sModelAnchor[portrait][1] = ty;
    sModelAnchorValid |= 1u << portrait;
    return 1;
}

static void bind_material(const void *mat);

/* RwBlendFunction (rwplcore.h) to a GL factor. */
static GLenum rw_blend_factor(uint32_t f)
{
    switch (f) {
    case 1: return GL_ZERO;
    case 2: return GL_ONE;
    case 3: return GL_SRC_COLOR;
    case 4: return GL_ONE_MINUS_SRC_COLOR;
    case 5: return GL_SRC_ALPHA;
    case 6: return GL_ONE_MINUS_SRC_ALPHA;
    case 7: return GL_DST_ALPHA;
    case 8: return GL_ONE_MINUS_DST_ALPHA;
    case 9: return GL_DST_COLOR;
    case 10: return GL_ONE_MINUS_DST_COLOR;
    default: return GL_SRC_ALPHA_SATURATE;
    }
}

/* Draws the material's dual-texture pass over the triangles just drawn (the index range first .. first + count): the second texture and UV set, the
 * material's blend pair, no alpha test, no DATE and no depth write. The caller's state (packed values, texture, blend, depth mask) is restored. */
static void draw_dual_pass(const void *mat, uint32_t first, uint32_t count, int32_t alphaFunc)
{
    const void *dualTexture = NULL;
    uint32_t dualSrc = 0, dualDst = 0;
    float dualUv[3][2];
    uint32_t dualRaster;
    float saved[3][4];
    float savedFlags[4];

    if (!p4rw_matfx_dual(mat, &dualTexture, &dualSrc, &dualDst, dualUv)) {
        return;
    }
    dualRaster = p4rw_mesh_raster(dualTexture);
    if (dualRaster == 0u || !p4gl_texture_bind_sampler(dualRaster, (uint32_t)i32_at(dualTexture, P4_TEXTURE_SAMPLER))) {
        bind_material(mat); /* the failed bind may have changed the bound texture */
        return;
    }
    memcpy(saved, sD[20], sizeof saved);
    memcpy(savedFlags, sD[12], sizeof savedFlags);
    memcpy(sD[20], dualUv, sizeof dualUv[0]);
    memcpy(sD[21], dualUv[1], sizeof dualUv[1]);
    memcpy(sD[22], dualUv[2], sizeof dualUv[2]);
    sD[12][3] = (float)p4gl_texture_border_mode();
    sD[11][3] = 1.0f;
    sD[22][3] = 1.0f; /* the pass is blended (the saved column 22 brings the base pass's flag back) */
    sD[15][3] = 0.0f; /* no alpha test */
    sD[14][3] = 0.0f; /* no DATE */
    sD[19][3] = 1.0f; /* the second UV set */
    d_flush();
    p4gl_glEnable(GL_BLEND);
    p4gl_glBlendEquation(GL_FUNC_ADD);
    p4gl_glBlendFuncSeparate(rw_blend_factor(dualSrc), rw_blend_factor(dualDst), GL_ONE, GL_ZERO);
    p4gl_glDepthMask(GL_FALSE);
    p4gl_glDrawElements(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT, (const void *)(uintptr_t)(sIndexBase + first * sizeof(uint32_t)));
    sD[19][3] = 0.0f;
    sD[14][3] = (float)p4gl_sky_date();
    sD[15][3] = (float)alphaFunc;
    memcpy(sD[20], saved, sizeof saved);
    memcpy(sD[12], savedFlags, sizeof savedFlags);
    bind_material(mat); /* the base texture, its transform and colour for the next range */
    if (p4gl_render_state_or(P4GL_RS_VERTEXALPHAENABLE, 0u) != 0u) {
        p4gl_sky_apply_blend();
    } else {
        p4gl_glDisable(GL_BLEND);
    }
    p4gl_glDepthMask(p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u ? GL_TRUE : GL_FALSE);
}


static void draw_env_pass(const void *mat, uint32_t first, uint32_t count, int32_t alphaFunc, const void *atomic, const void *camera, const float *ltm)
{
    const void *envTexture = NULL;
    uint32_t envRaster;
    float coefficient = 0.0f;
    float savedFog[3];
    float envRows[2][3];
    float savedNormal[3][4];
    float savedBlended;

    const int adds = p4rw_matfx_env(mat, &envTexture, &coefficient);

    if (adds == P4_ENV_NONE) {
        return;
    }
    envRaster = p4rw_mesh_raster(envTexture);
    if (envRaster == 0u || !p4gl_texture_bind_sampler(envRaster, (uint32_t)i32_at(envTexture, P4_TEXTURE_SAMPLER))) {
        bind_material(mat);
        return;
    }
    memcpy(savedFog, sD[17], sizeof savedFog);
    sD[11][3] = 1.0f;
    sD[12][3] = (float)p4gl_texture_border_mode();
    sD[14][3] = 0.0f; /* no DATE */
    sD[15][3] = 0.0f; /* no alpha test */
    sD[17][0] = sD[17][1] = sD[17][2] = 0.0f; /* the pass fogs to black (FOGCOL 0) */
    savedBlended = sD[22][3];
    sD[22][3] = 1.0f; /* the pass adds to the frame */
    sD[23][0] = 1.0f;
    p4rw_env_rows(atomic, camera, envRows);
    memcpy(savedNormal, sD[4], sizeof savedNormal);
    for (int axis = 0; axis < 3; axis++) {
        for (int r = 0; r < 2; r++) {
            const float *row = envRows[r];
            sD[4 + axis][r] = ltm != NULL ? ltm[4 * axis] * row[0] + ltm[4 * axis + 1] * row[1] + ltm[4 * axis + 2] * row[2] : row[axis];
        }
    }
    p4gl_env_vertex_color((const uint8_t *)mat + P4_MATERIAL_COLOR, ptr_at(mat, P4_MATERIAL_TEXTURE) != NULL, coefficient,
                          sD[24]); /* times the lit vertex colour: the first pass's colour x coefficient */
    d_flush();
    p4gl_glEnable(GL_BLEND);
    p4gl_glBlendEquation(GL_FUNC_ADD);
    p4gl_glBlendFuncSeparate(adds == P4_ENV_ADDS_BY_FRAME ? GL_DST_ALPHA : GL_ONE, GL_ONE, GL_ONE, GL_ZERO);
    p4gl_glDepthMask(p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u ? GL_TRUE : GL_FALSE);
    p4gl_glDrawElements(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT, (const void *)(uintptr_t)(sIndexBase + first * sizeof(uint32_t)));
    sD[23][0] = 0.0f;
    memcpy(sD[4], savedNormal, sizeof savedNormal);
    sD[22][3] = savedBlended;
    sD[14][3] = (float)p4gl_sky_date();
    sD[15][3] = (float)alphaFunc;
    memcpy(sD[17], savedFog, sizeof savedFog);
    bind_material(mat);
    if (p4gl_render_state_or(P4GL_RS_VERTEXALPHAENABLE, 0u) != 0u) {
        p4gl_sky_apply_blend();
    } else {
        p4gl_glDisable(GL_BLEND);
    }
    p4gl_glDepthMask(p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u ? GL_TRUE : GL_FALSE);
}

static char sLogMat[160];

/* Alpha-test pass culling (p4gl_passcull.h): the bounds of this draw's fragment alpha, then the decision. P4PC_PASSCULL=0 keeps both passes. Returns bit 0: leave
 * out the first pass, bit 1: leave out the second. */
static unsigned fb_pass_cull(const P4AtomicCacheEntry *e, uint32_t bucket, int skinned, const void *mat, int32_t func, float ref)
{
    static int enabled = -1;
    unsigned tlo = 255, thi = 255;
    float matAlpha = 1.0f;

    if (enabled < 0) {
        enabled = p4gl_gl_feature("P4PC_PASSCULL");
    }
    if (!enabled) {
        return 0u;
    }
    if (func == 8) {
        return 1u; /* NEVER: the first pass discards every fragment */
    }
    if (mat != NULL) {
        const void *texture = ptr_at(mat, P4_MATERIAL_TEXTURE);
        const uint32_t raster = p4rw_mesh_raster(texture);

        matAlpha = ((const uint8_t *)mat)[P4_MATERIAL_COLOR + 3] / 255.0f;
        if (raster != 0u) {
            const uint32_t sampler = (uint32_t)i32_at(texture, P4_TEXTURE_SAMPLER);

            /* border addressing samples a transparent border; a raster whose pixels are not all known may hold any alpha */
            if (((sampler >> 8) & 15u) == 4u || ((sampler >> 12) & 15u) == 4u || !p4gl_raster_alpha_range((const P4RwRaster *)P4_G2H(raster), &tlo, &thi)) {
                return 0u;
            }
        }
    }
    return p4gl_alpha_pass_cull(func, ref, skinned ? e->skinAlphaLo : e->alphaRange[2u * bucket], skinned ? e->skinAlphaHi : e->alphaRange[2u * bucket + 1u], matAlpha,
                                tlo, thi);
}

/* The alpha test of a material whose texture is a texture pack image, as PCSX2 runs it (p4gl_texpack.h): decided from the original texture's CLUT and the
 * draw's vertex and material alpha, not from the image the draw samples. Returns 2 when no fragment of the original could fail (the test is off: the first pass
 * alone, without the test), 1 when none could pass (the test is off: under FB_ONLY / RGB_ONLY the second pass alone, without the test), 0 when the test runs per
 * fragment as for any other texture (no replacement, a 32-bit original, a range that straddles the reference, EQUAL / NOTEQUAL). */
static unsigned replaced_alpha_test(const P4AtomicCacheEntry *e, uint32_t bucket, int skinned, const void *mat, int32_t func, float ref)
{
    const void *texture = mat != NULL ? ptr_at(mat, P4_MATERIAL_TEXTURE) : NULL;
    const uint32_t raster = p4rw_mesh_raster(texture);
    unsigned tlo, thi;
    uint32_t sampler;

    if (!p4gl_texpack_on || func == 0 || raster == 0u || !p4gl_raster_replaced_alpha_range((const P4RwRaster *)P4_G2H(raster), &tlo, &thi)) {
        return 0u;
    }
    sampler = (uint32_t)i32_at(texture, P4_TEXTURE_SAMPLER);
    if (((sampler >> 8) & 15u) == 4u || ((sampler >> 12) & 15u) == 4u) {
        return 0u; /* border addressing samples a transparent border the CLUT does not hold */
    }
    return p4gl_alpha_pass_cull(func, ref, skinned ? e->skinAlphaLo : e->alphaRange[2u * bucket], skinned ? e->skinAlphaHi : e->alphaRange[2u * bucket + 1u],
                                ((const uint8_t *)mat)[P4_MATERIAL_COLOR + 3] / 255.0f, tlo, thi);
}


static void bind_material(const void *mat)
{
    const int logWanted = p4gl_drawlog_wanted();

    sLogMat[0] = '\0';
    float color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    int textured = 0;

    if (mat) {
        const uint8_t *rgba = (const uint8_t *)mat + P4_MATERIAL_COLOR;
        const void *texture = ptr_at(mat, P4_MATERIAL_TEXTURE);

        color[0] = rgba[0] / 255.0f;
        color[1] = rgba[1] / 255.0f;
        color[2] = rgba[2] / 255.0f;
        color[3] = rgba[3] / 255.0f;
        if (logWanted) {
            snprintf(sLogMat, sizeof sLogMat, "material rgba %02x%02x%02x%02x", rgba[0], rgba[1], rgba[2], rgba[3]);
        }
        if (texture) {
            const uint32_t raster = p4rw_mesh_raster(texture);

            if (raster) {
                const P4RwRaster *rr = (const P4RwRaster *)P4_G2H(raster);

                textured = p4gl_texture_bind_sampler(raster, (uint32_t)i32_at(texture, P4_TEXTURE_SAMPLER));
                if (logWanted) {
                    size_t l = strlen(sLogMat);
                    snprintf(sLogMat + l, sizeof sLogMat - l, " texture %dx%d d%d fmt%02x", (int)rr->width, (int)rr->height, (int)rr->depth, (unsigned)rr->cFormat);
                }
            }
        }
    }
    {
        float uv[3][2];
        p4rw_matfx_uv(mat, uv);
        for (int c = 0; c < 3; c++) {
            sD[20 + c][0] = uv[c][0];
            sD[20 + c][1] = uv[c][1];
        }
    }
    memcpy(sD[16], color, sizeof color);
    sD[11][3] = (float)textured;
    sD[12][3] = (float)(textured ? p4gl_texture_border_mode() : 0);
    {
        /* RpMaterial.surfaceProps (ambient, specular, diffuse) at +12 scale the ambient and the directional lights. */
        float sp[3] = { 1.0f, 0.0f, 1.0f };
        float amb[3];
        float col[2][3];
        int d;
        int k;

        if (mat) {
            memcpy(sp, (const uint8_t *)mat + 12, sizeof sp);
        }
        for (k = 0; k < 3; k++) {
            amb[k] = p4rw_lights.amb[k] * sp[0];
            col[0][k] = p4rw_lights.col[0][k] * sp[2];
            col[1][k] = p4rw_lights.col[1][k] * sp[2];
        }
        for (d = p4rw_lights.numDir; d < 2; d++) {
            col[d][0] = col[d][1] = col[d][2] = 0.0f;
        }
        memcpy(sD[11], amb, sizeof amb);
        memcpy(sD[14], col[0], sizeof col[0]);
        memcpy(sD[15], col[1], sizeof col[1]);
    }
}

/* P4PC_GS_LOG (docs/renderer_port.md 11): one line per material draw, the material colour in rgba, the geometry flags in z, with the screen box of the geometry's bounding sphere (the whole screen for skinned meshes
 * and world sectors, whose vertices are already in world space) and the texture the material binds. */
static void atomic_gs_log(const void *frame, const void *camera, const void *morph, int skinned, const void *mat, uint32_t count, uint32_t flags)
{
    float box[4] = { 0.0f, 0.0f, 640.0f, 448.0f };
    float m[4][4];
    float mvp[16];
    uint32_t tex = 0;
    const void *texture = mat != NULL ? ptr_at(mat, P4_MATERIAL_TEXTURE) : NULL;
    const void *raster = texture != NULL ? ptr_at(texture, P4_TEXTURE_RASTER) : NULL;

    if (raster != NULL) {
        tex = P4_H2G(raster);
    }
    if (morph != NULL && !skinned && p4gl_camera_object_matrix(frame != NULL ? (const uint8_t *)frame + P4_FRAME_LTM : NULL, camera, m, mvp)) {
        float c[3];
        float radius;
        float cx, cy, cw, rx, ry;

        memcpy(c, (const uint8_t *)morph + 4, sizeof c);
        memcpy(&radius, (const uint8_t *)morph + 16, sizeof radius);
        cx = mvp[0] * c[0] + mvp[4] * c[1] + mvp[8] * c[2] + mvp[12];
        cy = mvp[1] * c[0] + mvp[5] * c[1] + mvp[9] * c[2] + mvp[13];
        cw = mvp[3] * c[0] + mvp[7] * c[1] + mvp[11] * c[2] + mvp[15];
        if (cw > 1e-3f) {
            rx = radius * sqrtf(mvp[0] * mvp[0] + mvp[1] * mvp[1] + mvp[2] * mvp[2]) / cw * 320.0f;
            ry = radius * sqrtf(mvp[4] * mvp[4] + mvp[5] * mvp[5] + mvp[6] * mvp[6]) / cw * 224.0f;
            box[0] = (cx / cw * 0.5f + 0.5f) * 640.0f - rx;
            box[2] = (cx / cw * 0.5f + 0.5f) * 640.0f + rx;
            box[1] = (0.5f - cy / cw * 0.5f) * 448.0f - ry;
            box[3] = (0.5f - cy / cw * 0.5f) * 448.0f + ry;
        }
    }
    {
        float rgba[4] = { 255.0f, 255.0f, 255.0f, 255.0f };
        int k;

        /* the material colour in the rgba field, the geometry flags (RpGeometry.flags, lit = 0x30) in z */
        for (k = 0; mat != NULL && k < 4; k++) {
            rgba[k] = (float)((const uint8_t *)mat)[P4_MATERIAL_COLOR + k];
        }
        p4gl_gs_log_draw("atomic", morph == NULL ? 2 : skinned, (int)count / 3, box, flags, rgba, tex,
                         p4gl_render_state_or(P4GL_RS_VERTEXALPHAENABLE, 0u) != 0u ? p4gl_sky_alpha_raw() : 0u, p4gl_sky_test_raw(),
                         (unsigned)p4gl_render_state_or(P4GL_RS_ZTESTENABLE, 1u), (unsigned)p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u));
    }
}

int p4gl_fog_state(float *start, float *end, float rgb[3])
{
    const void *camera = p4gl_camera_current();
    const uint32_t fogColor = p4gl_render_state_or(P4GL_RS_FOGCOLOR, 0u);

    *start = 0.0f;
    *end = 1.0f;
    rgb[0] = (float)((fogColor >> 16) & 0xffu) / 255.0f;
    rgb[1] = (float)((fogColor >> 8) & 0xffu) / 255.0f;
    rgb[2] = (float)(fogColor & 0xffu) / 255.0f;
    if (camera == NULL || p4gl_render_state_or(P4GL_RS_FOGENABLE, 0u) == 0u) {
        return 0;
    }
    *start = f32_at(camera, P4_CAMERA_FOGPLANE);
    *end = p4gl_sky_far_fog(*start);
    if (*end == 0.0f) {
        *end = f32_at(camera, P4_CAMERA_FAR);
    }
    return 1;
}

/* Draw one RpAtomic inside a camera update (p4gl_camera_current). Returns 1 when drawn, 0
 * when skipped or failed; failures print a diagnostic. */
int p4gl_atomic_draw(void *atomic)
{
    P4GeomView gv;
    const void *camera;
    const void *frame;
    P4AtomicCacheEntry *e;
    int32_t numMaterials;
    uint32_t b;
    int fbOnly;
    int skinned = 0;
    int32_t fbFunc = 0;
    float fbRef = 0.0f;
    const void *geometry = NULL;
    const void *morph = NULL;
    int sector;
    P4AtomicCacheEntry clipped;
    float mvp[16], originalXY[8];
    float canvasScale[2] = {1.0f, 1.0f}, canvasShift[2] = {0.0f, 0.0f};
    int savedXY = 0;

    if (atomic == NULL) {
        return 0;
    }
    sector = *(const uint8_t *)atomic == P4_SECTOR_TYPE_ATOMIC;
    if (!sector && *(const uint8_t *)atomic != P4_OBJECT_ATOMIC) {
        fprintf(stderr, "p4gl_atomic: node input is object type %u, not an atomic\n",
                (unsigned)*(const uint8_t *)atomic);
        return 0;
    }
    if (!sector) {
        /* RenderWare's pipeline reads the atomic's LTM through RwFrameGetLTM, which brings a dirty frame up to date. A frame moved after the camera update began (the
         * critical hit's line nova is placed on the camera's pose by RwFrameTransform every tick, from inside the update) has only its modelling matrix current here.
         * P3 twin of Izanagi func_003e9700: RwFrameGetLTM, 0x004cb2f0. */
        extern void *func_004cb2f0(void *frame);
        void *dirtyFrame = (void *)ptr_at(atomic, P4_ATOMIC_PARENT);

        if (dirtyFrame != NULL) {
            func_004cb2f0(dirtyFrame);
        }
    }
    if (sector) {
        if (!p4rw_view_sector(&gv, atomic)) {
            return 0;
        }
    } else {
        geometry = ptr_at(atomic, P4_ATOMIC_GEOMETRY);
        if (geometry == NULL) {
            return 0;
        }
        morph = ptr_at(geometry, P4_GEOM_MORPHTARGET);
        if (morph == NULL) {
            return 0;
        }
        p4rw_view_geometry(&gv, geometry, morph);
    }
    camera = p4gl_camera_current();
    if (camera == NULL) {
        fprintf(stderr, "p4gl_atomic: atomic drawn outside a camera update\n");
        return 0;
    }
    /* Skinning, cache construction and uniforms below affect only this draw, not guest state.
     * The next drawn frame rebuilds/uploads from its current geometry and bone matrices. */
    if (!p4gl_gl_prepare_draw()) {
        return 1;
    }
    p4gl_im2d_flush();
    if (p4gl_profile_pass != NULL) p4gl_profile_pass(P4GL_PROFILE_SCENE);
    if (!ensure_ready()) {
        return 0;
    }

    if (sVaoOn < 0) {
        sVaoOn = p4gl_gl_feature("P4PC_ATOMIC_VAO");
    }
    if (sDateRect < 0) {
        sDateRect = p4gl_gl_feature("P4PC_DATE_RECT");
    }
    if (!sVaoOn) {
        p4gl_glBindVertexArray(sVao);
    }
    sSkinBucket = 0;
    sIndexBase = 0;
    sD[23][3] = 0.0f;
    e = cache_lookup_or_build(&gv);
    if (e == NULL) {
        return 0;
    }
    if (e->vao != 0) {
        p4gl_glBindVertexArray(e->vao);
    }

    if (sector) {
        frame = NULL; /* a world sector's vertices are in world space */
    } else {
        const void *skin = p4rw_skin_of(geometry);
        const void *hier = p4rw_hierarchy_of(atomic);

        frame = ptr_at(atomic, P4_ATOMIC_PARENT);
        sSkinWantBounds = p4gl_sky_date() && sDateRect != 0;
        if (skin != NULL && hier != NULL && (skin_gpu_prepare(e, geometry, morph, skin, hier) || skin_upload(e, geometry, morph, skin, hier))) {
            frame = NULL; /* skinned vertices are in world space */
            skinned = 1;
        }
        if (sGpuSkinDiag > 0 && sDiagDraws >= 500) {
            fprintf(stderr, "p4diag: gpuskin bounds %llu draws, %llu outside the exact bounds, extent ratio x %.3f y %.3f z %.3f, volume ratio %.3f\n", sDiagDraws, sDiagViolations,
                    sDiagExtentRatio[0] / (double)sDiagDraws, sDiagExtentRatio[1] / (double)sDiagDraws, sDiagExtentRatio[2] / (double)sDiagDraws,
                    sDiagVolumeRatio / (double)sDiagDraws);
            sDiagDraws = sDiagViolations = 0;
            sDiagVolumeRatio = sDiagExtentRatio[0] = sDiagExtentRatio[1] = sDiagExtentRatio[2] = 0.0;
        }
    }
    p4gl_glUseProgram(sProgram); /* the uniforms below belong to this program, not the previous draw's */
    if (!upload_transforms(frame, camera, mvp)) {
        return 0;
    }

    if (!skinned) {
        float plane[P4_VIEW_PLANES][4];
        const unsigned crossed = draw_cut_planes(e, &gv, atomic, camera, sector, mvp, plane);

        if (crossed != 0 && clip_prepare(e, &gv, plane, crossed, &clipped)) {
            e = &clipped;
        }
    }
    p4gl_glUseProgram(sProgram);
    memcpy(sD[18], kLightDir, sizeof kLightDir);
    sD[13][3] = (float)(sViewerLight && gv.normals != NULL);
    p4rw_gather_lights(sector);
    if (p4pkt_active()) {
        P4PktLights lights;
        memset(&lights, 0, sizeof lights);
        memcpy(lights.ambient, p4rw_lights.amb, sizeof lights.ambient);
        lights.directionalCount = (uint32_t)p4rw_lights.numDir;
        memcpy(lights.at, p4rw_lights.at, sizeof lights.at);
        memcpy(lights.colour, p4rw_lights.col, sizeof lights.colour);
        p4pkt_lights(&lights);
    }
    sD[10][3] = (float)geometry_lit(&gv);
    {
        float toward[2][3];

        if (frame != NULL) {
            float ltm[16];

            memcpy(ltm, (const uint8_t *)frame + P4_FRAME_LTM, sizeof ltm);
            p4gl_rigid_lights(ltm, p4rw_lights.at, toward);
        } else {
            memcpy(toward, p4rw_lights.at, sizeof toward);
        }
        memcpy(sD[12], toward[0], sizeof toward[0]);
        memcpy(sD[13], toward[1], sizeof toward[1]);
        sD[7][3] = (float)skinned;
    }

    /* Depth, blending and fog follow the render state the game set. Derived from sky2hook
     * src/render_queue.cpp (readRenderStateInto) and src/device.cpp (captureCameraState),
     * tge-was-taken, reused with permission; see third_party/README.md. Depth defaults on when the
     * game never set it; blending needs VERTEXALPHAENABLE; fog is linear from the camera's fog
     * plane to the FARFOGPLANE float (the camera far plane when that is not set), in FOGCOLOR
     * (a << 24 | r << 16 | g << 8 | b). */
    p4gl_depth_apply_values(p4gl_render_state_or(P4GL_RS_ZTESTENABLE, 1u) != 0u,
                            p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u);
    p4gl_cull_apply();
    if (p4gl_render_state_or(P4GL_RS_VERTEXALPHAENABLE, 0u) != 0u) {
        p4gl_sky_apply_blend();
        sD[22][3] = 1.0f;
    } else {
        p4gl_glDisable(GL_BLEND);
        sD[22][3] = 0.0f;
    }
    {
        const uint32_t fogColor = p4gl_render_state_or(P4GL_RS_FOGCOLOR, 0u);
        const float fogStart = f32_at(camera, P4_CAMERA_FOGPLANE);
        float fogEnd = p4gl_sky_far_fog(fogStart);

        if (fogEnd == 0.0f) {
            fogEnd = f32_at(camera, P4_CAMERA_FAR);
        }
        sD[17][3] = (float)(p4gl_render_state_or(P4GL_RS_FOGENABLE, 0u) != 0u);
        sD[17][0] = (float)((fogColor >> 16) & 0xffu) / 255.0f;
        sD[17][1] = (float)((fogColor >> 8) & 0xffu) / 255.0f;
        sD[17][2] = (float)(fogColor & 0xffu) / 255.0f;
        float fog[3];
        p4gl_fog_planes(i32_at(camera, P4_CAMERA_PROJECTION) != P4_CAMERA_PERSPECTIVE, f32_at(camera, P4_CAMERA_NEAR), f32_at(camera, P4_CAMERA_FAR), fogStart, fogEnd, fog);
        sD[19][0] = fog[0];
        sD[19][1] = fog[1];
        sD[23][1] = fog[2];
    }
    sD[15][3] = (float)p4gl_sky_alpha_func();
    sD[18][3] = p4gl_sky_alpha_ref();
    sD[19][2] = 0.0f;
    sD[14][3] = (float)p4gl_sky_date();
    fbOnly = p4gl_gs_alpha_color_fail(p4gl_sky_test_raw(), &fbFunc, &fbRef);
    if (fbOnly) {
        sD[15][3] = (float)fbFunc;
        sD[18][3] = fbRef;
    }
    p4gl_frame_mask_apply();

    if (e->vao == 0) {
        p4gl_glBindBuffer(GL_ARRAY_BUFFER, e->vbo);
        p4gl_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, e->ibo);
        entry_attribs();
    }

    numMaterials = gv.numMaterials;
    const int modelCanvas = p4gl_layout_model_scale() != 1.0f;
    const int effectPasses = p4rw_draws_effect_passes(atomic);
    static uint16_t order[P4_ATOMIC_MAX_MATERIALS + 1];
    p4rw_draw_order(&gv, order);
    for (uint32_t k = 0; k <= (uint32_t)numMaterials; k++) {
        b = order[k];
        uint32_t count = e->ranges[2u * b + 1u];
        const void *mat = NULL;

        if (count == 0) {
            continue;
        }
        if (b < (uint32_t)numMaterials) {
            mat = p4rw_view_material(&gv, b); /* a guest array of 4-byte material addresses, or the meshes of a sector */
        }
        const int policy = modelCanvas ? p4gl_layout_model_material(mat) : P4GL_MODEL_FIT;
        const int portrait = policy >= P4GL_MODEL_PORTRAIT_A && policy <= P4GL_MODEL_PORTRAIT_D;
        const float targetScaleY = policy == P4GL_MODEL_COVER || portrait ? p4gl_aspect_width() : 1.0f;
        const float targetScaleX = policy == P4GL_MODEL_FILL_X ? p4gl_aspect_width() : targetScaleY;
        float shift[2] = {0.0f, 0.0f};
        if (policy >= P4GL_MODEL_GLINT_A && policy <= P4GL_MODEL_GLINT_D) {
            const unsigned slot = (unsigned)(policy - P4GL_MODEL_GLINT_A);
            if (sModelAnchorValid & (1u << slot)) memcpy(shift, sModelAnchor[slot], sizeof shift);
        }
        const int transformChanged = targetScaleX != canvasScale[0] || targetScaleY != canvasScale[1] ||
                                     shift[0] != canvasShift[0] || shift[1] != canvasShift[1];
        if ((portrait || transformChanged) && !savedXY) {
            for (unsigned column = 0; column < 4; column++) {
                originalXY[column * 2] = mvp[column * 4];
                originalXY[column * 2 + 1] = mvp[column * 4 + 1];
            }
            savedXY = 1;
        }
        if (portrait) {
            float uv[3];
            if (!model_portrait_uv(e, originalXY, mvp, policy - P4GL_MODEL_PORTRAIT_A, uv)) {
                fprintf(stderr, "p4gl_atomic: invalid all-out portrait mask\n");
                return 0;
            }
            memcpy(sD[10], uv, sizeof uv);
            sModelUvActive = 1;
        } else if (sModelUvActive) {
            sD[10][0] = sD[10][1] = sD[10][2] = 0.0f;
            sModelUvActive = 0;
        }
        if (transformChanged) {
            for (unsigned column = 0; column < 4; column++) {
                mvp[column * 4] = originalXY[column * 2] * targetScaleX + shift[0] * mvp[column * 4 + 3];
                mvp[column * 4 + 1] = originalXY[column * 2 + 1] * targetScaleY + shift[1] * mvp[column * 4 + 3];
            }
            memcpy(sD[0], mvp, sizeof mvp);
            canvasScale[0] = targetScaleX;
            canvasScale[1] = targetScaleY;
            memcpy(canvasShift, shift, sizeof canvasShift);
        }
        bind_material(mat);
        p4rw_mesh_drawn(mat, effectPasses);
        {
            int skipped = !p4gl_drawlog("atomic", 4, (int)count, NULL, NULL, sLogMat);

            if (p4pkt_active()) {
                const void *skin = skinned ? p4rw_skin_of(geometry) : NULL;
                const void *hier = skinned ? p4rw_hierarchy_of(atomic) : NULL;
                const P4PktGeomSource source = {gv.verts, gv.normals, gv.uv, gv.uv2, gv.prelit, gv.triangles, &gv,
                                                skin ? ptr_at(skin, P4_SKIN_MATRICES) : NULL, skin ? ptr_at(skin, P4_SKIN_INDICES) : NULL,
                                                skin ? ptr_at(skin, P4_SKIN_WEIGHTS) : NULL, gv.numVertices, gv.numTriangles, gv.numMaterials, gv.flags,
                                                skin ? i32_at(skin, P4_SKIN_NUMBONES) : 0, sector};
                P4PktState state;
                const void *texture = mat != NULL ? ptr_at(mat, P4_MATERIAL_TEXTURE) : NULL;

                p4pkt_state_now(&state);
                if (!sector && !skinned) p4rw_atomic_sphere(atomic, state.sphere);
                if (sD[11][3] != 0.0f) { /* bind_material bound the material's texture */
                    const uint32_t sampler = p4gl_texture_bound_sampler();

                    state.texture = p4rw_mesh_raster(texture);
                    state.filter = sampler & 255u;
                    state.addressU = (sampler >> 8) & 15u;
                    state.addressV = (sampler >> 12) & 15u;
                } else {
                    state.texture = 0u;
                }
                if (mat != NULL) memcpy(&state.materialColour, (const uint8_t *)mat + P4_MATERIAL_COLOR, 4);
                p4rw_packet_material(mat, effectPasses, atomic);
                p4pkt_draw_mesh(&state, &source, (uint32_t)(uintptr_t)mat, b, count,
                                frame != NULL ? (const uint8_t *)frame + P4_FRAME_LTM : NULL,
                                hier ? ptr_at(hier, P4_HANIM_MATRICES) : NULL, hier ? (uint32_t)i32_at(hier, P4_HANIM_NUMNODES) : 0u);
            }

            if (p4gl_gs_log_on()) {
                atomic_gs_log(frame, camera, morph, skinned, mat, count, (uint32_t)gv.flags);
                skipped |= p4gl_gs_skip();
            }
            if (skipped) {
                continue;
            }
        }
        unsigned shadowTag = 0;
        if (p4gl_sky_date()) {
            int width, height, vp[4], rect[4];
            p4gl_date_trace(skinned ? "skin" : "atomic", count, b, fbOnly);
            if (!p4gl_target_pixel_size(&width, &height)) return 0;
            /* TEST c01b/f08b, DATM=1, black projected shadows. Texture and
             * vertex alpha are UNORM, so As <= 160/255 leaves ample headroom.
             * Preserve the snapshot path for dual/environment passes, alternate
             * targets, masks and all other TEST states. */
            const unsigned test = p4gl_sky_test_raw();
            if ((test == 0xc01bu || test == 0xf08bu) && p4gl_date_stencil_available() &&
                p4gl_frame_mask_get() == 0 && p4gl_sky_alpha_raw() == 0x44u &&
                p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) == 0 &&
                sD[16][0] == 0 && sD[16][1] == 0 && sD[16][2] == 0 && sD[16][3] <= 0.63f &&
                mat && !p4rw_matfx_record(mat)) {
                shadowTag = p4gl_date_stencil_begin(width, height);
            } else if (sDateRect && e != &clipped && (!skinned || e->skinBounds) && p4gl_gl_viewport(vp) &&
                p4gl_date_rect(&sD[0][0], skinned ? e->skinMin : e->bmin, skinned ? e->skinMax : e->bmax, vp[0], vp[1], vp[2], vp[3], width, height, rect)) {
                p4gl_dest_alpha_snapshot_rect(width, height, rect[0], rect[1], rect[2] - rect[0], rect[3] - rect[1]);
            } else {
                p4gl_dest_alpha_snapshot(width, height);
            }
        }
        unsigned cull = fbOnly ? fb_pass_cull(e, b, skinned, mat, fbFunc, fbRef) : 0u;
        const float alphaFunc = sD[15][3];
        const unsigned forced = replaced_alpha_test(e, b, skinned, mat, (int32_t)alphaFunc, sD[18][3]);

        if (forced == 2u || (fbOnly && forced == 1u)) {
            cull = forced; /* the pass left draws every fragment: no alpha test */
            sD[15][3] = 0.0f;
        }

        if (!(cull & 1u)) {
            d_flush();
            p4gl_glDrawElements(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT,
                                (const void *)(uintptr_t)(sIndexBase + e->ranges[2u * b] * sizeof(uint32_t))); /* byte offset into the bound index buffer */
        }
        if (fbOnly && !(cull & 2u)) {
            /* Failed FB_ONLY/RGB_ONLY fragments never write Z; RGB_ONLY also keeps Ad. */
            if (shadowTag) p4gl_glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
            sD[19][2] = 1.0f;
            d_flush();
            p4gl_glDepthMask(GL_FALSE);
            if (fbOnly == 3) {
                p4gl_frame_mask_rgb_only();
            }
            p4gl_glDrawElements(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT,
                                (const void *)(uintptr_t)(sIndexBase + e->ranges[2u * b] * sizeof(uint32_t)));
            if (fbOnly == 3) {
                p4gl_frame_mask_restore();
                p4gl_frame_mask_apply();
            }
            p4gl_glDepthMask(p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u ? GL_TRUE : GL_FALSE);
            sD[19][2] = 0.0f;
        }
        if (shadowTag) p4gl_date_stencil_end(shadowTag);
        sD[15][3] = alphaFunc;
        if (mat != NULL && effectPasses) {
            draw_dual_pass(mat, e->ranges[2u * b], count, fbOnly ? fbFunc : p4gl_sky_alpha_func());
            draw_env_pass(mat, e->ranges[2u * b], count, fbOnly ? fbFunc : p4gl_sky_alpha_func(), atomic, camera,
                          frame != NULL ? (const float *)((const uint8_t *)frame + P4_FRAME_LTM) : NULL);
        }
    }
    p4gl_frame_mask_restore();
    p4gl_depth_restore();
    return 1;
}

/* P4PC_GL_SHADERCHECK (p4gl_gl.c): every draw state's program, plain and skinned on the GPU, and the one that branches at run time. */
void p4gl_atomic_shadercheck(int *built, int *failed)
{
    for (int index = 0; index < (P4_ATOMIC_VARIANTS + 1) * (1 + P4_ATOMIC_SKIN_BUCKETS); index++) {
        if (program_select(index)) {
            (*built)++;
        } else {
            (*failed)++;
        }
        if (sPrograms[index].program != 0) {
            p4gl_glDeleteProgram(sPrograms[index].program);
            sPrograms[index].program = 0;
        }
    }
    sProgramKey = -1;
    p4gl_glUseProgram(0);
}
