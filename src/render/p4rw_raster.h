/* The raster slot table: the guest bookkeeping of every raster the core creates (key, CPU shadow, sky TEX1 values, content
 * source), with no GL. A renderer keeps its own per-raster state in a parallel array indexed by p4rw_slot_index and implements
 * the hooks at the end. */
#ifndef P4RW_RASTER_H
#define P4RW_RASTER_H

#include <stdint.h>

#include "p4gl.h"
#include "p4pc/content_source.h"


/* Raster type (cType) and flag bits from rwcore.h:1249 and :1257. */
#define P4_RASTER_TYPE_MASK 0x07u
#define P4_RASTER_TYPE_ZBUFFER 0x01u
#define P4_RASTER_TYPE_CAMERA 0x02u
#define P4_RASTER_TYPE_TEXTURE 0x04u
#define P4_RASTER_TYPE_CAMERATEXTURE 0x05u
#define P4_RASTER_TYPE_NORMAL 0x00u
#define P4_RASTER_DONTALLOCATE 0x80u

/* Format byte (cFormat = rwRASTERFORMAT >> 8, rwcore.h:1302-1320). MIPMAP (0x80) is
 * masked off: a raster is one level, the last one a raster of its own (P4RwSlot.lastLevel). 0 (DEFAULT) becomes 8888. */
#define P4_FMT_1555 0x01u
#define P4_FMT_565 0x02u
#define P4_FMT_4444 0x03u
#define P4_FMT_LUM8 0x04u
#define P4_FMT_8888 0x05u
#define P4_FMT_888 0x06u
#define P4_FMT_PAL8 0x20u
#define P4_FMT_PAL4 0x40u
#define P4_FMT_BASE_MASK 0x7Fu

#define P4RW_RASTER_SLOTS 4096u
#define P4RW_RASTER_SLOT_MASK (P4RW_RASTER_SLOTS - 1u)

enum { P4_SLOT_EMPTY = 0, P4_SLOT_USED = 1, P4_SLOT_DEAD = 2 };
typedef struct P4RwSlot {
    P4RwRaster *key;
    uint8_t *pixels; /* linear CPU shadow, stride * height bytes, in guest memory (the game locks it); NULL for non-allocated */
    uint8_t state;
    uint8_t borrowed; /* pixels point into a parent's shadow (SUBRASTER); destroy must not free */
    uint8_t frame;    /* 1 draw raster, 2 display raster: the texture is a copy of the framebuffer */
    int16_t mipK;       /* TEX1.K as the file or the game set it (p4rw_texture_set_mip_k): 1/16 units, -2048..2047 */
    uint8_t mipL;       /* TEX1.L (p4only_func_003f68a0): 0..3 */
    uint8_t lastLevelNumber; /* TEX1.MXL of a raster with a lastLevel */
    uint32_t lastLevel;      /* the raster of the smallest mip level (guest address), destroyed with this one; 0 without levels */
    P4ContentRaster *content;
    uint8_t content_origin;
} P4RwSlot;

extern P4RwSlot p4rw_slots[P4RW_RASTER_SLOTS];

P4RwSlot *p4rw_slot_find(const P4RwRaster *key);
P4RwSlot *p4rw_slot_claim(P4RwRaster *key);
static inline unsigned p4rw_slot_index(const P4RwSlot *s) { return (unsigned)(s - p4rw_slots); }
uint32_t p4rw_raster_format_base(const P4RwRaster *r);
int32_t p4rw_raster_stride(uint32_t base, int32_t width);
int p4rw_raster_set_content(P4RwSlot *s, const P4ContentSource *source);

/* Renderer hooks. claimed: a fresh slot starts with no renderer state. release: RASTERDESTROY of r (s NULL when r has no slot),
 * before its shadow is freed. upload: RASTERUNLOCK or RASTERUNLOCKPALETTE changed the shadow s->pixels; 0 on success. */
void p4gl_raster_claimed(P4RwSlot *s);
void p4gl_raster_release(const P4RwRaster *r, P4RwSlot *s);
int p4gl_raster_upload(P4RwRaster *r, P4RwSlot *s);

/* The draw (0) and display (1) frame rasters of p4gl_frame_rasters_open, NULL before it. */
P4RwRaster *p4rw_frame_raster(int k);

#endif
