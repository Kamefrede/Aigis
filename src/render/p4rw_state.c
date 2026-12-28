/* RenderWare render-state set/get (device block +0x10 / +0x14, see src/render/p4gl.h) and the raw RpSky GS
 * registers. The core calls fpRenderStateSet(state, value) with the value passed by value, and fpRenderStateGet(state, out)
 * with a pointer that receives the value. Values are recorded per state id; a renderer reads them when it draws. No GL here:
 * the GL backend applies them in p4gl_state.c. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4gl.h"
#include "p4gl_quadblend.h"
#include "p4rw_raster.h"
#include "p4pc/gmem.h"
#include "p4pc/platform.h"
#include "p4pc/lockstep.h"

/* RwRenderState ids 0..28 (decomp/include/rw/sky2/rwplcore.h:5162-5279). The core passes
 * RW ids straight to the device (baimmedi.c RwRenderStateSetMacro). */
#define P4GL_RENDERSTATE_COUNT 29u

/* Render state the game never set reads 0, which is not "off": the defaults differ per path (see
 * p4gl_render_state_or). Im3D and PTank draw with depth test on and depth write off until the game
 * sets them (sky2hook measured that against PCSX2); atomics default both on. */
static uint32_t sRenderState[P4GL_RENDERSTATE_COUNT];
static uint32_t sRenderStateHit;   /* bit per id the game has set */
static int sBlendLeft = 1;         /* p4gl_quadblend.h */
static uint32_t sSkyAlpha1 = 0x44u; /* the ALPHA_1 word RpSkyRenderStateSet(2, ...) and the blend-factor states below write (defined with the RpSky state) */

/* RwRenderState ids of the blend factors and the factor values the game sets (rwBLEND*): the pair (source alpha, inverse source alpha) is the ordinary
 * alpha blend. RenderWare's sky device turns the two factors into the GS ALPHA_1 register as they are set, so a draw that sets them after a pass that wrote
 * ALPHA_1 directly (the scene's additive glow tiles: 0x48) draws with the ordinary blend again. The port draws from ALPHA_1 only, and left the factors as
 * recorded values: the shop's black cover (fclFadeRectSetRenderStates sets the pair) was composited additively, i.e. not at all, over the room
 * (public issue 46). The other factor pairs the game sets (none today) stay recorded only. */
#define P4GL_RS_SRCBLEND 10
#define P4GL_RS_DESTBLEND 11
#define P4GL_BLEND_SRCALPHA 5u
#define P4GL_BLEND_INVSRCALPHA 6u
#define P4GL_ALPHA1_SOURCE_ALPHA 0x44u /* SCE_GS_SET_ALPHA_1(0,1,0,1,0) */

/* fpRenderStateSet: returns 1 for a known state id, 0 otherwise. The value is a 32-bit register word: an integer
 * (filter, address mode, a flag) or the guest address of a raster, never converted. */
static int32_t render_state_set(int32_t state, uint32_t value)
{
    if ((uint32_t)state >= P4GL_RENDERSTATE_COUNT) {
        return 0;
    }
    sRenderState[state] = value;
    sRenderStateHit |= 1u << (unsigned)state;
    if (state == P4GL_RS_VERTEXALPHAENABLE) sBlendLeft = value != 0u;
    if ((state == P4GL_RS_SRCBLEND || state == P4GL_RS_DESTBLEND) &&
        sRenderState[P4GL_RS_SRCBLEND] == P4GL_BLEND_SRCALPHA && sRenderState[P4GL_RS_DESTBLEND] == P4GL_BLEND_INVSRCALPHA &&
        (sRenderStateHit & (1u << P4GL_RS_SRCBLEND)) != 0u && (sRenderStateHit & (1u << P4GL_RS_DESTBLEND)) != 0u) {
        sSkyAlpha1 = P4GL_ALPHA1_SOURCE_ALPHA;
    }
    return 1;
}

/* The device's fpRenderStateSet. RwRenderStateSet calls it as (state, void *value), so it is declared that way and the indirect call
 * needs no adapter; the value it records is the guest word p4_h2g makes of the pointer. The Ghidra-style units (src/rw/rtanim.c) call
 * the word with an integer value: those calls go through an adapter, and their values, small integers and raster guest addresses,
 * come back unchanged. */
int32_t func_004d6b90(int32_t state, void *value)
{
    return render_state_set(state, P4_H2G(value));
}

/* fpRenderStateGet: writes the recorded value through out. Returns 1 for a known state id. */
int32_t func_004d78b0(int32_t state, void *out)
{
    if ((uint32_t)state >= P4GL_RENDERSTATE_COUNT || out == NULL) {
        return 0;
    }
    *(uint32_t *)out = sRenderState[state];
    return 1;
}

/* Current value of a render state id, 0 if unset. The GL draw path reads texture and
 * filter state through this. */
uint32_t p4gl_render_state(uint32_t state)
{
    if (state >= P4GL_RENDERSTATE_COUNT) {
        return 0;
    }
    return sRenderState[state];
}

void p4gl_blend_left(int on) { sBlendLeft = on; }
int p4gl_im2d_blends(uint32_t raster) { return p4gl_quad_blends(raster != 0u, sBlendLeft); }

uint32_t p4gl_render_state_written(void) { return sRenderStateHit; }
void p4gl_render_state_restore(uint32_t state, uint32_t value, uint32_t written_mask)
{
    if (!render_state_set((int32_t)state, value)) return;
    const uint32_t bit = 1u << state;
    sRenderStateHit = (sRenderStateHit & ~bit) | (written_mask & bit);
}

/* The value the game set for a state id, else dflt (a state it never set reads 0, which is not
 * "off": RenderWare's defaults differ per state). */
uint32_t p4gl_render_state_or(uint32_t state, uint32_t dflt)
{
    if (state >= P4GL_RENDERSTATE_COUNT || (sRenderStateHit & (1u << state)) == 0u) {
        return dflt;
    }
    return sRenderState[state];
}

/* Every recorded state by id, and the ids the game has set as bits: p4gl_render_state_or for a reader of a dozen states at once. */
const uint32_t *p4gl_render_states(uint32_t *written)
{
    *written = sRenderStateHit;
    return sRenderState;
}

/* Retail globals written by RpSkySelectDeepZBuffer (basky.c). The core reads D_00960088
 * as the depth scale and iGpffffbdd8 as the sky driver's disable flag. */
#define iGpffffb0e8 P4_GPDATA(int32_t, 0xb0e8)
#define iGpffffbdd8 P4_GPDATA(int32_t, 0xbdd8)
#define D_00960088 P4_GARRAY(int32_t, 0x00960088u)

/* RpSkySelectDeepZBuffer: arg0 != 0 selects the 24-bit deep depth scale, 0 the 16-bit one.
 * Returns 0 while iGpffffbdd8 is set, else 1. Same bits as retail (basky.c:281). */
int32_t RpSkySelectDeepZBuffer(int32_t arg0)
{
    if (iGpffffbdd8 != 0) {
        return 0;
    }
    if (arg0 != 0) {
        iGpffffb0e8 = 0x20;
        D_00960088[0] = 0x4B7FFFFF;
    } else {
        iGpffffb0e8 = 0x10;
        D_00960088[0] = 0x477FFF00;
    }
    return 1;
}

/* RpSky render state: retail RpSkyRenderStateSet 0x004D7F60 and RpSkyRenderStateGet 0x004D81B0
 * (decomp/src/rw/basky.c, excluded). The retail functions wrote GIF packets and gp-globals for
 * the GS registers. The port records the same values here and the GL draw paths read them:
 * ALPHA_1 and TEST_1 drive blending and the alpha test. FARFOGPLANE, DITHER and MAXMIPLEVELS
 * are recorded for Get and not applied on GL (docs/renderer_port.md section 9). Ids follow
 * RpSkyRenderState (decomp/include/rw/sky2/rwcore.h:5683-5716). */
#define P4GL_SKY_DITHER 1
#define P4GL_SKY_ALPHA_1 2
#define P4GL_SKY_ATEST_1 3
#define P4GL_SKY_FARFOGPLANE 4
#define P4GL_SKY_MAXMIPLEVELS 5

/* Initial values. ALPHA_1 0x44 is SCE_GS_SET_ALPHA_1(0,1,0,1,0), the standard source-alpha
 * blend that Im2D drew with before this state existed. TEST_1 0 leaves the alpha test off.
 * MAXMIP 0 means never set. */
static uint32_t sSkyDither;
static uint32_t sSkyTest1;

/* Diagnostic only. Return PCs relative to the PE image, for the symbol table of
 * this exact binary. A trace is for attribution, never for timings. */
#if defined(P3_GL_TRACE) && defined(_WIN64)
static void date_stack(const char *pass, unsigned count, unsigned mesh, unsigned variant)
{
    extern unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long, unsigned long, void **, unsigned long *);
    extern const char __ImageBase;
    extern uint32_t p4pc_flip_count(void);
    static FILE *f;
    static int init;
    if (!init) {
        init = 1;
        const char *path = getenv("P4PC_DATE_TRACE");
        if (path && path[0]) f = fopen(path, "w");
        if (f) fprintf(f, "flip,pass,test,alpha,mask,count,mesh,variant,rvas\n");
    }
    if (!f) return;
    void *pc[40];
    unsigned n = RtlCaptureStackBackTrace(1, 40, pc, NULL);
    fprintf(f, "%u,%s,%04x,%08x,%08x,%u,%u,%u,", (unsigned)p4pc_flip_count(), pass, (unsigned)sSkyTest1,
            (unsigned)sSkyAlpha1, (unsigned)p4gl_frame_mask_get(), count, mesh, variant);
    for (unsigned i = 0; i < n; ++i) {
        const uintptr_t rva = (uintptr_t)pc[i] - (uintptr_t)&__ImageBase;
        if (rva < UINT32_MAX) fprintf(f, "%x ", (unsigned)rva);
    }
    fputc('\n', f);
}

void p4gl_date_trace(const char *pass, unsigned count, unsigned mesh, unsigned variant)
{
    date_stack(pass, count, mesh, variant);
}
#endif
static const float *sSkyFarFog;   /* the game's float, read per draw (sky2hook device.cpp) */
static int32_t sSkyMaxMip;

/* RpSkyRenderStateSet(state, value). Ids 1-3 take the raw 32-bit value; ATEST_1 keeps the low
 * 16 bits, as retail did. Ids 4-5 take the guest address of a float and of an int32. MAXMIPLEVELS accepts
 * 1..7. Returns 1 for a known state with a valid value, else 0. The value is an integer parameter: a payload
 * (colour, flags) is never an address and must not be translated. */
int32_t RpSkyRenderStateSet(int32_t state, uint32_t value)
{
    switch (state) {
    case P4GL_SKY_DITHER:
        sSkyDither = value;
        return 1;
    case P4GL_SKY_ALPHA_1:
        sSkyAlpha1 = value;
        return 1;
    case P4GL_SKY_ATEST_1:
        sSkyTest1 = value & 0xffffu;
#if defined(P3_GL_TRACE) && defined(_WIN64)
        if (sSkyTest1 & 0x4000u) date_stack("setup", 0, 0, 0);
#endif
        return 1;
    case P4GL_SKY_FARFOGPLANE:
        if (value == 0) {
            return 0;
        }
        sSkyFarFog = (const float *)P4_G2H(value);
        return 1;
    case P4GL_SKY_MAXMIPLEVELS:
        if (value == 0 || *(const int32_t *)P4_G2H(value) < 1 || *(const int32_t *)P4_G2H(value) > 7) {
            return 0;
        }
        sSkyMaxMip = *(const int32_t *)P4_G2H(value);
        return 1;
    default:
        return 0;
    }
}

/* RpSkyRenderStateGet(state, out): writes the value that Set stored. Returns 1 for a known id. */
int32_t RpSkyRenderStateGet(int32_t state, void *out)
{
    if (out == NULL) {
        return 0;
    }
    switch (state) {
    case P4GL_SKY_DITHER:
        *(uint32_t *)out = sSkyDither;
        return 1;
    case P4GL_SKY_ALPHA_1:
        *(uint32_t *)out = sSkyAlpha1;
        return 1;
    case P4GL_SKY_ATEST_1:
        *(uint32_t *)out = sSkyTest1;
        return 1;
    case P4GL_SKY_FARFOGPLANE:
        *(float *)out = sSkyFarFog != NULL ? *sSkyFarFog : 0.0f;
        return 1;
    case P4GL_SKY_MAXMIPLEVELS:
        *(int32_t *)out = sSkyMaxMip;
        return 1;
    default:
        return 0;
    }
}

/* retail RpSkyRenderStateGet 0x004D81B0 under the decomp's draft name (the decomp's symbol list names only the Set at 0x004D7F60; the effect code calls
 * FUN_004d81b0(2, &state) to save the ALPHA_1 value around its billboard passes). */
int32_t func_004d81b0(int32_t state, void *out)
{
    return RpSkyRenderStateGet(state, out);
}

/* Derived from sky2hook src/rw_to_gl.cpp (gsTestToAtest) and src/device.cpp (setGsAtest),
 * tge-was-taken, reused with permission; see third_party/README.md.
 *
 * Alpha test code for the GL shaders, from a GS TEST register (ATE bit 0, ATST bits 1-3, AREF bits
 * 4-11, AFAIL bits 12-13). 0 means no discard: the test is off, ALWAYS, or its failure mode still
 * writes colour (FB_ONLY and RGB_ONLY, which is how ATST NEVER with FB_ONLY means "write colour,
 * skip depth") or Z (ZB_ONLY with NEVER writes depth and no colour: p4gl_frame_mask_apply masks the colour). 2..7 are LESS, LEQUAL, EQUAL, GEQUAL, GREATER and NOTEQUAL; 8 is NEVER with a
 * failure mode that writes no colour. The shaders compare PS2 alpha, where 0x80 is 1.0, so GL alpha
 * is scaled by 128 before the comparison against the AREF value. DATE is decoded separately
 * by p4gl_sky_date(). */
int32_t p4gl_gs_test_func(uint32_t test)
{
    const uint32_t atst = (test >> 1) & 7u;
    const uint32_t afail = (test >> 12) & 3u;

    if ((test & 1u) == 0u || atst == 1u || afail == 1u || afail == 3u || (afail == 2u && atst == 0u)) {
        return 0;
    }
    return atst == 0u ? 8 : (int32_t)atst;
}

float p4gl_gs_test_ref(uint32_t test)
{
    return (float)((test >> 4) & 0xffu);
}

/* Colour-writing alpha failures need a second pass without Z writes. RGB_ONLY also
 * preserves destination alpha. Return the GS AFAIL value (1 or 3), or zero. */
int p4gl_gs_alpha_color_fail(uint32_t test, int32_t *func, float *ref)
{
    const uint32_t atst = (test >> 1) & 7u;
    const uint32_t afail = (test >> 12) & 3u;

    if ((test & 1u) == 0u || (afail != 1u && afail != 3u) || atst == 1u) {
        return 0;
    }
    *func = atst == 0u ? 8 : (int32_t)atst;
    *ref = (float)((test >> 4) & 0xffu);
    return (int)afail;
}

/* The destination alpha test of TEST_1 (DATE, bit 14; DATM, bit 15): a fragment is drawn only where the frame buffer's alpha MSB equals
 * DATM. Returns 0 when it is off, else 1 + DATM. */
int p4gl_sky_date(void)
{
    return (sSkyTest1 & 0x4000u) != 0u ? 1 + (int)((sSkyTest1 >> 15) & 1u) : 0;
}

/* The raw ALPHA_1 and TEST_1 values the game last set (the draw log P4PC_GS_LOG prints them in the form of the PCSX2 GS-dump draw list). */
uint32_t p4gl_sky_alpha_raw(void)
{
    return sSkyAlpha1;
}

uint32_t p4gl_sky_test_raw(void)
{
    return sSkyTest1;
}

/* P4PC_GS_LOG=<first flip>,<last flip> (the draw log, in the terms of the PCSX2 GS-dump draw list: docs/renderer_port.md 11): 1 when the frame being drawn is inside the
 * window. */
static uint32_t sLogFlip = 0xFFFFFFFFu;
static int sLogIndex;
static int sLogNow;

int p4gl_gs_log_on(void)
{
    static int init;
    static unsigned first, last;
    extern uint32_t p4pc_flip_count(void);
    uint32_t flip;

    if (!init) {
        const char *e = getenv("P4PC_GS_LOG");

        init = 1;
        first = 1;
        last = 0;
        if (e != NULL) {
            first = (unsigned)strtoul(e, (char **)&e, 0);
            last = *e == ',' ? (unsigned)strtoul(e + 1, NULL, 0) : first;
        }
    }
    flip = p4pc_flip_count();
    sLogNow = 0;
    if (last >= first && flip >= first && flip <= last) {
        sLogNow = 1;
        if (flip != sLogFlip) {
            sLogFlip = flip;
            sLogIndex = 0;
        } else {
            sLogIndex++;
        }
        return 1;
    }
    return 0;
}

/* P4PC_GS_SKIP=<first>[-<last>][,<first>[-<last>]...]: the draws with these indices (the order of the GSLOG lines of the frame, from 0) are not drawn, to
 * find which draw makes a pixel. Valid right after p4gl_gs_log_on() returned 1. */
int p4gl_gs_skip(void)
{
    static int init;
    static int nRanges;
    static int range[64][2];
    const char *e;
    int i;

    if (!init) {
        init = 1;
        e = getenv("P4PC_GS_SKIP");
        while (e != NULL && *e != '\0' && nRanges < 64) {
            range[nRanges][0] = (int)strtol(e, (char **)&e, 0);
            range[nRanges][1] = *e == '-' ? (int)strtol(e + 1, (char **)&e, 0) : range[nRanges][0];
            nRanges++;
            if (*e != ',') {
                break;
            }
            e++;
        }
    }
    for (i = 0; sLogNow && i < nRanges; i++) {
        if (sLogIndex >= range[i][0] && sLogIndex <= range[i][1]) {
            return 1;
        }
    }
    return 0;
}

/* One log line of a draw: kind ("im2d", "atomic", "im3d", "ptank"), primitive count (Im2D: GL mode and vertex count), screen box (NULL: unknown), texture
 * raster (a frame raster is marked FRAME), the ALPHA and TEST values the draw ran with, and the depth, frame-mask and cull state. */
void p4gl_gs_log_draw(const char *kind, unsigned mode, int count, const float *box, uint32_t z, const float *rgba, uint32_t tex, uint64_t alpha, uint32_t test,
                      unsigned zt, unsigned zw)
{
    extern uint32_t p4pc_flip_count(void);

    fprintf(stderr, "GSLOG %u %s mode %u n %d box %.0f %.0f %.0f %.0f z %u rgba %.0f,%.0f,%.0f,%.0f tex %08x%s alpha %llx test %x zt %u zw %u fbmsk %08x cull %u rwfog %u fogcol %06x\n",
            (unsigned)p4pc_flip_count(), kind, mode, count, box != NULL ? (double)box[0] : -9999.0, box != NULL ? (double)box[1] : -9999.0,
            box != NULL ? (double)box[2] : -9999.0, box != NULL ? (double)box[3] : -9999.0, (unsigned)z, rgba != NULL ? (double)rgba[0] : 0.0,
            rgba != NULL ? (double)rgba[1] : 0.0, rgba != NULL ? (double)rgba[2] : 0.0, rgba != NULL ? (double)rgba[3] : 0.0, (unsigned)tex,
            tex != 0u && p4gl_raster_is_frame((const P4RwRaster *)P4_G2H(tex)) ? " FRAME" : "", (unsigned long long)alpha, (unsigned)test, zt, zw,
            (unsigned)p4gl_frame_mask_get(), (unsigned)p4gl_render_state_or(P4GL_RS_CULLMODE, 1u),
            (unsigned)p4gl_render_state_or(P4GL_RS_FOGENABLE, 0u), (unsigned)p4gl_render_state(P4GL_RS_FOGCOLOR) & 0xFFFFFFu);
}

/* The ALPHA_1 blend factor C selects the source alpha (as opposed to the destination alpha or FIX). */
int p4gl_sky_alpha_uses_source(void)
{
    return ((sSkyAlpha1 >> 4) & 3u) == 0u;
}

int32_t p4gl_sky_alpha_func(void)
{
    return p4gl_gs_test_func(sSkyTest1);
}

float p4gl_sky_alpha_ref(void)
{
    return p4gl_gs_test_ref(sSkyTest1);
}

/* The fog end distance: the FARFOGPLANE float the game gave RpSkyRenderStateSet when it is finite
 * and beyond fogStart, else 0 (the caller then uses the camera far plane). Derived from sky2hook
 * src/device.cpp (captureCameraState), tge-was-taken, reused with permission; see
 * third_party/README.md. */
float p4gl_sky_far_fog(float fogStart)
{
    float far;

    if (sSkyFarFog == NULL) {
        return 0.0f;
    }
    far = *sSkyFarFog;
    return (far == far && far < 1e30f && far > fogStart) ? far : 0.0f;
}

/* GS FRAME_1.FBMSK (the high 32 bits of the register) for the draw paths: a channel whose byte is
 * 0xff is not written. The mdlEffect packet emitters (src/render/p4gl_mdleffect.c) set it; the
 * default is 0, all channels written. Partial masks within a channel are written in full. The
 * caller undoes it with p4gl_frame_mask_restore. */
static uint32_t sFrameMask;

void p4gl_frame_mask_set(uint32_t fbmsk)
{
    sFrameMask = fbmsk;
}

uint32_t p4gl_frame_mask_get(void)
{
    return sFrameMask;
}

/* GS CLAMP_1 override: the game writes the register itself (mdlEffectEmitValuePacket) for effects
 * that read the frame buffer. While it is set, WMS and WMT (bits 0-1 and 2-3: 0 repeat, 1 clamp,
 * 2 region clamp, 3 region repeat) replace the RwRenderState addressing of every texture bind.
 * Region clamp is clamp to edge; the region bounds are not applied. */
static int sClampOverride;
static uint64_t sClampValue;

void p4gl_gs_clamp_set(uint64_t clamp)
{
    sClampOverride = 1;
    sClampValue = clamp;
}

void p4gl_gs_clamp_clear(void)
{
    sClampOverride = 0;
}

/* Returns 1 with the clamp modes when an override is set, else 0. */
int p4gl_gs_clamp_get(uint32_t *wms, uint32_t *wmt)
{
    if (!sClampOverride) {
        return 0;
    }
    *wms = (uint32_t)(sClampValue & 3u);
    *wmt = (uint32_t)((sClampValue >> 2) & 3u);
    return 1;
}

uint32_t p4gl_texture_sampler(uint32_t rasterValue, uint32_t sampler)
{
    const uint32_t filter = sampler & 255u;
    uint32_t addressU = (sampler >> 8) & 15u;
    uint32_t addressV = (sampler >> 12) & 15u;
    uint32_t wms;
    uint32_t wmt;

    /* A camera-texture raster (the shadow map the floor quad samples) is clamped: its surroundings are not the picture. */
    if ((((const P4RwRaster *)P4_G2H(rasterValue))->cType & 0x0Fu) == 5u) {
        addressU = 3u;
        addressV = 3u;
    }
    /* A GS CLAMP_1 the game wrote itself (mdlEffect) replaces the render-state addressing. GS modes
     * 1 (clamp) and 2 (region clamp) are RenderWare clamp (3); 0 and 3 repeat (1). */
    if (p4gl_gs_clamp_get(&wms, &wmt)) {
        addressU = (wms == 1u || wms == 2u) ? 3u : 1u;
        addressV = (wmt == 1u || wmt == 2u) ? 3u : 1u;
    }
    return filter | (addressU << 8) | (addressV << 12);
}

uint32_t p4gl_im_sampler(uint32_t rasterValue)
{
    uint32_t u = p4gl_render_state(P4GL_RS_TEXTUREADDRESSU);
    uint32_t v = p4gl_render_state(P4GL_RS_TEXTUREADDRESSV);

    if (u == 0) u = p4gl_render_state(P4GL_RS_TEXTUREADDRESS);
    if (v == 0) v = p4gl_render_state(P4GL_RS_TEXTUREADDRESS);
    return p4gl_texture_sampler(rasterValue, p4gl_render_state(P4GL_RS_TEXTUREFILTER) | (u << 8) | (v << 12));
}

_Static_assert(sizeof sRenderState == sizeof ((P4GlStateSnap *)0)->rs, "P4GlStateSnap.rs holds the render states");

void p4gl_state_save(P4GlStateSnap *out)
{
    memcpy(out->rs, sRenderState, sizeof out->rs);
    out->rsHit = sRenderStateHit;
    out->skyAlpha1 = sSkyAlpha1;
    out->skyTest1 = sSkyTest1;
    out->frameMask = sFrameMask;
    out->clampOverride = sClampOverride;
    out->clampValue = sClampValue;
}

void p4gl_state_restore(const P4GlStateSnap *in)
{
    memcpy(sRenderState, in->rs, sizeof sRenderState);
    sRenderStateHit = in->rsHit;
    sSkyAlpha1 = in->skyAlpha1;
    sSkyTest1 = in->skyTest1;
    sFrameMask = in->frameMask;
    sClampOverride = in->clampOverride;
    sClampValue = in->clampValue;
}

