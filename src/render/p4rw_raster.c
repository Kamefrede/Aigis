/* The raster slot table and the RenderWare raster handlers that only keep guest bookkeeping (stdFunc slots 4, 5, 8, 12, 15, 16,
 * 23, 24, 28). A raster keeps a linear CPU shadow of its pixels; the renderer turns it into a texture through the hooks in
 * p4rw_raster.h. Driver state lives in a port-owned table keyed by raster pointer: the RW 3.7 raster struct has no driver-data
 * slot (see docs/renderer_port.md section 4). No GL here.
 *
 * Handler signature (RwStandardFunc): int32 handler(void *pOut, void *pInOut, int32 nI). */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4rw_raster.h"
#include "p4pc/gmem.h"
#include "p4pc/platform.h"
#include "p4pc/ps2_libc.h"

extern void func_004cde90(void *raster); /* RwRasterDestroy */

P4RwSlot p4rw_slots[P4RW_RASTER_SLOTS];

static unsigned slotHash(const void *key)
{
    uint32_t v = P4_H2G(key) >> 4;
    return (v * 2654435761u >> 20) & P4RW_RASTER_SLOT_MASK;
}

P4RwSlot *p4rw_slot_find(const P4RwRaster *key)
{
    unsigned idx = slotHash(key);
    for (unsigned i = 0; i < P4RW_RASTER_SLOTS; i++, idx = (idx + 1u) & P4RW_RASTER_SLOT_MASK) {
        P4RwSlot *s = &p4rw_slots[idx];
        if (s->state == P4_SLOT_EMPTY) {
            return NULL;
        }
        if (s->state == P4_SLOT_USED && s->key == key) {
            return s;
        }
    }
    return NULL;
}

/* Claims a slot for key. Returns NULL when the table is full. */
P4RwSlot *p4rw_slot_claim(P4RwRaster *key)
{
    unsigned idx = slotHash(key);
    P4RwSlot *freeSlot = NULL;
    for (unsigned i = 0; i < P4RW_RASTER_SLOTS; i++, idx = (idx + 1u) & P4RW_RASTER_SLOT_MASK) {
        P4RwSlot *s = &p4rw_slots[idx];
        if (s->state == P4_SLOT_USED) {
            if (s->key == key) {
                return s;
            }
            continue;
        }
        if (freeSlot == NULL) {
            freeSlot = s;
        }
        if (s->state == P4_SLOT_EMPTY) {
            break;
        }
    }
    if (freeSlot != NULL) {
        freeSlot->state = P4_SLOT_USED;
        freeSlot->key = key;
        freeSlot->pixels = NULL;
        freeSlot->borrowed = 0;
        freeSlot->frame = 0;
        freeSlot->lastLevel = 0;
        freeSlot->content = NULL;
        freeSlot->content_origin = P4_TEXTURE_UNKNOWN;
        p4gl_raster_claimed(freeSlot);
    }
    return freeSlot;
}
/* A paletted raster carries its palette's colour format beside the index flag (PAL8 | 8888 is
 * 0x2500): the index flag decides the pixel layout, the palette entries are RGBA bytes. */
uint32_t p4rw_raster_format_base(const P4RwRaster *r)
{
    const uint32_t f = (uint32_t)r->cFormat & P4_FMT_BASE_MASK;

    if (f & P4_FMT_PAL4) {
        return (uint32_t)P4_FMT_PAL4 << 8;
    }
    if (f & P4_FMT_PAL8) {
        return (uint32_t)P4_FMT_PAL8 << 8;
    }
    return f << 8;
}

/* Bytes per row for a format base (rwRASTERFORMAT value), or 0 when unsupported. */
int32_t p4rw_raster_stride(uint32_t base, int32_t width)
{
    switch (base) {
    case 0x0100u: /* 1555 */
    case 0x0200u: /* 565 */
    case 0x0300u: /* 4444 */
        return width * 2;
    case 0x0400u: /* LUM8 */
    case 0x2000u: /* PAL8 */
        return width;
    case 0x0500u: /* 8888 */
        return width * 4;
    case 0x0600u: /* 888 */
        return width * 3;
    case 0x4000u: /* PAL4: two pixels per byte */
        return (width + 1) / 2;
    default:
        return 0;
    }
}
int p4rw_raster_set_content(P4RwSlot *s, const P4ContentSource *source)
{
    if (p4_content_raster_set(&s->content,source)!=0) return -1;
    s->content_origin=(uint8_t)source->origin;
    return 0;
}

void p4gl_raster_content_source(P4RwRaster *r, const P4ContentSource *source)
{
    P4RwSlot *s;
    if (!p4_content_sources_enabled || !r || !source) return;
    s=p4rw_slot_find(r);
    if (!s || s->frame || (r->cType&P4_RASTER_TYPE_MASK)==P4_RASTER_TYPE_CAMERATEXTURE ||
        s->content_origin==P4_TEXTURE_FRAMEBUFFER || s->content_origin==P4_TEXTURE_MOVIE ||
        s->content_origin==P4_TEXTURE_PROCEDURAL) return;
    if (p4rw_raster_set_content(s,source)!=0 && p4_texture_dump_active()) {
        /* Failure belongs to diagnostic capture, not the game's raster upload. */
        p4_texture_dump_submit(NULL,P4_TEXTURE_DISC,"raster metadata allocation",NULL);
    }
}
void p4gl_raster_content_exclude(void *raster, int origin)
{
    P4RwSlot *s;
    if (!p4_content_sources_enabled || !raster) return;
    s=p4rw_slot_find(raster);
    if (!s) return;
    if (origin==P4_TEXTURE_UNKNOWN && (s->content_origin==P4_TEXTURE_FRAMEBUFFER ||
        s->content_origin==P4_TEXTURE_MOVIE || s->content_origin==P4_TEXTURE_PROCEDURAL)) return;
    if (origin!=P4_TEXTURE_UNKNOWN && s->content_origin!=origin && p4_texture_dump_active())
        p4_texture_dump_submit(NULL,(enum P4TextureOrigin)origin,NULL,NULL);
    p4_content_raster_free(s->content); s->content=NULL;
    s->content_origin=(uint8_t)origin;
}
const char *p4gl_raster_content_key(const P4RwRaster *raster)
{
    P4RwSlot *s=raster?p4rw_slot_find(raster):NULL;
    return s && s->content && s->content->key[0]?s->content->key:NULL;
}
void p4gl_raster_content_reset(void)
{
    for (unsigned i=0;i<P4RW_RASTER_SLOTS;++i) {
        p4_content_raster_free(p4rw_slots[i].content);
        p4rw_slots[i].content=NULL;
        p4rw_slots[i].content_origin=P4_TEXTURE_UNKNOWN;
    }
}
const uint8_t *p4gl_raster_pixels(const P4RwRaster *r, size_t *bytes)
{
    const P4RwSlot *s = r != NULL ? p4rw_slot_find(r) : NULL;
    *bytes = 0;
    if (s == NULL || s->pixels == NULL || s->frame || r->stride <= 0 || r->height <= 0) return NULL;
    *bytes = (size_t)r->stride * (size_t)r->height;
    return s->pixels;
}

/* Bits per pixel of the layout the GL backend decodes the raster's pixels with: its format, not its depth field, which RASTERCREATE
 * leaves as the caller set it (0 for the PTank rasters). 0 for an unsupported format. */
int32_t p4gl_raster_bits(const P4RwRaster *r)
{
    switch (p4rw_raster_format_base(r)) {
    case 0x4000u: return 4;
    case 0x2000u:
    case 0x0400u: return 8;
    case 0x0100u:
    case 0x0200u:
    case 0x0300u: return 16;
    case 0x0600u: return 24;
    case 0x0500u: return 32;
    default: return 0;
    }
}
/* RASTERCREATE (stdFunc 4). The caller has set width, height, depth and cFlags;
 * nI carries the rwRASTER type and format bits. */
int32_t func_004db350(void *pOut, void *pInOut, int32_t flags)
{
    P4RwRaster *r = pInOut;
    (void)pOut;

    if (r == NULL || r->width <= 0 || r->height <= 0) {
        return 0;
    }
    {   /* the sky extension of the raster (P3's skyRasterExt word at gp-0x4248, size 0x5c): retail's RASTERCREATE zeroes its fields (+0x17 locked flag, +0x58 ring entry); the
         * free-list block holds its previous owner's bytes, and the P3 readers of the extension (RpSkyTexCacheRasterLock, the ring) must see zeros */
        int32_t ext = *(const int32_t *)P4_G2H(0x007ceaa8u);

        if (ext > 0 && ext < 0x400) {
            memset((uint8_t *)r + ext, 0, 0x5c);
        }
    }
    r->cType = (uint8_t)((uint32_t)flags & P4_RASTER_TYPE_MASK);
    r->cFormat = (uint8_t)(((uint32_t)flags >> 8) & 0xFFu);
    if ((r->cFormat & P4_FMT_BASE_MASK) == 0) {
        r->cFormat = P4_FMT_8888; /* DEFAULT: the device picks 8888 */
    }

    const uint32_t base = p4rw_raster_format_base(r);
    const int32_t stride = p4rw_raster_stride(base, r->width);
    if (stride == 0) {
        fprintf(stderr, "p4gl: RASTERCREATE: unsupported format 0x%04x\n", (unsigned)base);
        return 0;
    }
    r->stride = stride;
    r->cpPixels = 0;

    if (base == 0x2000u || base == 0x4000u) {
        uint32_t entries = base == 0x2000u ? 256u : 16u;
        if (r->palette == 0) {
            uint8_t *pal = p4pc_heap_calloc(entries, 4u);

            if (pal == NULL) {
                return 0;
            }
            r->palette = P4_H2G(pal);
        }
    }

    P4RwSlot *s = p4rw_slot_claim(r);
    if (s == NULL) {
        fprintf(stderr, "p4gl: raster table full (%u slots)\n", (unsigned)P4RW_RASTER_SLOTS);
        return 0;
    }

    uint32_t type = r->cType & P4_RASTER_TYPE_MASK;
    if (type == P4_RASTER_TYPE_CAMERA || type == P4_RASTER_TYPE_ZBUFFER ||
        (r->cFlags & P4_RASTER_DONTALLOCATE)) {
        return 1; /* no CPU shadow: the default framebuffer or a deferred allocation */
    }
    s->pixels = p4pc_heap_calloc((size_t)stride, (size_t)r->height);
    if (s->pixels == NULL) {
        s->state = P4_SLOT_DEAD;
        s->key = NULL;
        return 0;
    }
    return 1;
}

/* RASTERDESTROY (stdFunc 5). */
int32_t func_004dd2e0(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *r = pInOut;
    (void)pOut;
    (void)nI;

    if (r == NULL) {
        return 0;
    }
    P4RwSlot *s = p4rw_slot_find(r);
    if (s != NULL) {
        p4_content_raster_free(s->content); s->content=NULL;
        s->content_origin=P4_TEXTURE_UNKNOWN;
    }
    p4gl_raster_release(r, s);
    if (s != NULL) {
        if (!s->borrowed) {
            p4pc_heap_free(s->pixels);
        }
        s->borrowed = 0;
        s->state = P4_SLOT_DEAD;
        s->key = NULL;
        s->pixels = NULL;
        if (s->lastLevel != 0) {
            func_004cde90(P4_G2H(s->lastLevel));
            s->lastLevel = 0;
        }
    }
    p4pc_heap_free(P4_G2H(r->palette));
    r->palette = 0;
    r->cpPixels = 0;
    return 1;
}

/* RASTERLOCK (stdFunc 15): nI = lockMode + (level << 8). Writes the pixel pointer to pOut. */
int32_t func_004de0a0(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *r = pInOut;
    uint32_t level = (uint32_t)nI >> 8;

    if (r == NULL || pOut == NULL || level != 0) {
        return 0; /* only level 0 exists */
    }
    P4RwSlot *s = p4rw_slot_find(r);
    if (s == NULL || s->pixels == NULL) {
        return 0;
    }
    r->cpPixels = P4_H2G(s->pixels);
    *(uint32_t *)pOut = P4_H2G(s->pixels);
    return 1;
}

/* RASTERUNLOCK (stdFunc 16): converts and uploads the shadow, then drops the pixel pointer. */
int32_t func_004dece0(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *r = pInOut;
    (void)pOut;
    (void)nI;

    if (r == NULL) {
        return 0;
    }
    P4RwSlot *s = p4rw_slot_find(r);
    r->cpPixels = 0;
    if (s == NULL || s->pixels == NULL) {
        return 1;
    }
    return p4gl_raster_upload(r, s) == 0 ? 1 : 0;
}

/* RASTERLOCKPALETTE (stdFunc 23): pOut receives the palette pointer. */
int32_t func_004def10(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *r = pInOut;
    (void)nI;

    if (r == NULL || pOut == NULL || r->palette == 0) {
        return 0;
    }
    *(uint32_t *)pOut = r->palette;
    return 1;
}

/* RASTERUNLOCKPALETTE (stdFunc 24): the palette changed, so re-upload the texture. */
int32_t func_004defd0(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *r = pInOut;
    (void)pOut;
    (void)nI;

    if (r == NULL) {
        return 0;
    }
    P4RwSlot *s = p4rw_slot_find(r);
    if (s == NULL || s->pixels == NULL) {
        return 1;
    }
    return p4gl_raster_upload(r, s) == 0 ? 1 : 0;
}

/* TEXTURESETRASTER (stdFunc 8): pOut is the texture, pInOut the raster. The GL texture is
 * owned by the raster record, so binding only needs the record to exist. */
int32_t p4only_func_003f7a60(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *r = pInOut;
    (void)pOut;
    (void)nI;

    if (r == NULL) {
        return 0;
    }
    return p4rw_slot_find(r) != NULL ? 1 : 0;
}
/* RASTERGETMIPLEVELS (stdFunc 28): writes the level count through pOut. The device keeps
 * only level 0, so the count is 1. */
int32_t func_004df0e0(void *pOut, void *pInOut, int32_t nI)
{
    (void)pInOut;
    (void)nI;

    if (pOut == NULL) {
        return 0;
    }
    *(int32_t *)pOut = 1;
    return 1;
}
/* Bytes from a row start to pixel x in a format base, or -1 when the base has no byte layout
 * (palettes are rejected by SUBRASTER before this is reached). */
static int64_t rowBytesTo(uint32_t base, int32_t x)
{
    switch (base) {
    case 0x0100u: /* 1555 */
    case 0x0200u: /* 565 */
    case 0x0300u: /* 4444 */
        return (int64_t)x * 2;
    case 0x0400u: /* LUM8 */
        return x;
    case 0x0500u: /* 8888 */
        return (int64_t)x * 4;
    case 0x0600u: /* 888 */
        return (int64_t)x * 3;
    default:
        return -1;
    }
}

/* SUBRASTER (stdFunc 12): pOut is the child, pInOut the parent. The child is a rectangle of
 * the parent's shadow: its pixels point into the parent's rows at (nOffsetX, nOffsetY) and use
 * the parent's stride, so an unlock uploads exactly the parent's pixels in that rectangle.
 * Offsets are clamped as retail does (decomp/src/rw/basky.c, 003fb3f0). The GS page rounding
 * and TEX0/TEX1 register words are not reproduced: there is no VRAM. The child borrows the
 * parent's shadow, so destroy the child before the parent. A camera parent has no shadow, so
 * its child keeps a shadow of its own. Returns 1 on success, 0 for a wrong type or a rectangle
 * that does not fit. */
int32_t func_004dcea0(void *pOut, void *pInOut, int32_t nI)
{
    P4RwRaster *child = pOut;
    P4RwRaster *parent = pInOut;
    (void)nI;

    if (child == NULL || parent == NULL) {
        return 0;
    }
    if ((parent->cType & P4_RASTER_TYPE_MASK) != P4_RASTER_TYPE_CAMERA ||
        (child->cType & P4_RASTER_TYPE_MASK) != P4_RASTER_TYPE_CAMERATEXTURE) {
        return 0;
    }
    const uint32_t base = p4rw_raster_format_base(parent);
    if (base == 0x2000u || base == 0x4000u) {
        return 0; /* paletted: the child would need its own palette copy, not supported */
    }

    /* Retail clamp: an overhang smaller than the offset moves the rectangle back by the
     * overhang. */
    int32_t x = child->nOffsetX;
    int32_t y = child->nOffsetY;
    const int32_t excessX = x + child->width - parent->width;
    if (excessX > 0 && excessX < x) {
        x -= excessX;
    }
    const int32_t excessY = y + child->height - parent->height;
    if (excessY > 0 && excessY < y) {
        y -= excessY;
    }
    if (x < 0 || y < 0 || x + child->width > parent->width || y + child->height > parent->height) {
        return 0;
    }
    const int64_t xBytes = rowBytesTo(base, x);
    if (xBytes < 0) {
        return 0;
    }

    P4RwSlot *ps = p4rw_slot_find(parent);
    P4RwSlot *cs = p4rw_slot_find(child);
    if (cs == NULL) {
        cs = p4rw_slot_claim(child);
    }
    if (cs == NULL) {
        return 0;
    }
    p4gl_raster_content_exclude(parent,P4_TEXTURE_FRAMEBUFFER);
    p4gl_raster_content_exclude(child,P4_TEXTURE_FRAMEBUFFER);

    child->parent = P4_H2G(parent);
    child->nOffsetX = (int16_t)x;
    child->nOffsetY = (int16_t)y;
    child->cFormat = parent->cFormat;
    child->depth = parent->depth;
    child->stride = parent->stride;

    if (ps != NULL && ps->pixels != NULL) {
        if (cs->pixels != NULL && !cs->borrowed) {
            p4pc_heap_free(cs->pixels);
        }
        cs->pixels = ps->pixels + (size_t)y * (size_t)parent->stride + (size_t)xBytes;
        cs->borrowed = 1;
    } else if (cs->pixels == NULL || cs->borrowed) {
        cs->pixels = p4pc_heap_calloc((size_t)child->stride, (size_t)child->height);
        cs->borrowed = 0;
        if (cs->pixels == NULL) {
            cs->state = P4_SLOT_DEAD;
            cs->key = NULL;
            return 0;
        }
    }
    child->cpPixels = P4_H2G(cs->pixels);
    return 1;
}

int p4gl_raster_is_frame(const P4RwRaster *raster)
{
    const P4RwSlot *s = raster != NULL ? p4rw_slot_find(raster) : NULL;

    return s != NULL && s->frame != 0;
}

/* Frame rasters: the retail sky driver keeps two rasters whose GS blocks swap on a flip; effects read the display raster (the last
 * presented frame) or the draw raster (the frame so far) as a texture. The renderer refreshes their pixels (p4gl_raster.c frameCopy). */
/* The retail globals, referenced by address (nothing in a compiled unit names them): */
#define P4_SKY_DISPLAY_RASTER (*(volatile int32_t *)P4_G2H(0x007CEA70u)) /* skyDisplayRaster */
#define P4_SKY_DRAW_RASTER (*(volatile int32_t *)P4_G2H(0x007CEA74u))    /* skyDrawRaster */

#define P4_FRAME_W 640
#define P4_FRAME_H 448

static P4RwRaster *sFrameRaster[2];

P4RwRaster *p4rw_frame_raster(int k)
{
    return sFrameRaster[k];
}

void p4gl_frame_rasters_open(void)
{
    int k;

    for (k = 0; k < 2; k++) {
        P4RwRaster *r;
        P4RwSlot *s;

        if (sFrameRaster[k] != NULL) {
            continue;
        }
        r = (P4RwRaster *)P4_G2H(p4_gport_alloc(sizeof *r, 16)); /* the game holds this raster: guest memory */
        if (r == NULL) {
            return;
        }
        r->parent = P4_H2G(r);
        r->width = r->originalWidth = P4_FRAME_W;
        r->height = r->originalHeight = P4_FRAME_H;
        r->depth = 32;
        r->stride = r->originalStride = P4_FRAME_W * 4;
        r->cType = P4_RASTER_TYPE_CAMERA;
        r->cFormat = P4_FMT_8888;
        s = p4rw_slot_claim(r);
        if (s == NULL) {
            return; /* the guest storage is never freed */
        }
        s->frame = (uint8_t)(k + 1);
        sFrameRaster[k] = r;
    }
    P4_SKY_DRAW_RASTER = P4_H2G(sFrameRaster[0]);
    P4_SKY_DISPLAY_RASTER = P4_H2G(sFrameRaster[1]);
}

/* RpSkyGetDisplayBufferRaster (retail 0x004E3630, basky.c excluded): the presented-frame raster. */
int32_t func_004e3630(void)
{
    return P4_SKY_DISPLAY_RASTER;
}

/* Retail 0x003f68a0: TEX1.L (bits 12-13 of the same halfword) = min(l, 3). */
void *p4only_func_003f68a0(void *texture, uint32_t l)
{
    P4RwRaster *raster;
    uint32_t rasterAddr;
    P4RwSlot *slot;

    if (texture == NULL) {
        return NULL;
    }
    memcpy(&rasterAddr, texture, sizeof rasterAddr);
    raster = (P4RwRaster *)P4_G2H(rasterAddr);
    if (raster == NULL) {
        return NULL;
    }
    slot = p4rw_slot_find(raster);
    if (slot != NULL) {
        if (slot->mipL != (uint8_t)(l < 4u ? l : 3u)) {
            p4gl_im2d_flush();
        }
        slot->mipL = (uint8_t)(l < 4u ? l : 3u);
    }
    return texture;
}
