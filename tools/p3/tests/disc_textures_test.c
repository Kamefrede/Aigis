/* Every texture disc_textures_test.py sends: through the port's native reader or a TMX raster to the texels and palette GXM is given, against a
 * decoder that writes the uploads into a model of the GS's memory and reads them back. In: u32 kind (0 native, 1 TMX), size, bytes. Out: a line each. */
#include "../../../src/render/gxm/gxm.c"
#include "../../../src/render/p4gl.h"
uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }
void *p4pc_heap_calloc(size_t n, size_t s) { return calloc(n, s); }
void p4pc_heap_free(void *p) { free(p); }
int p4_content_sources_enabled;
extern int32_t func_004db350(void *, void *, int32_t), func_004dd2e0(void *, void *, int32_t), p4gl_raster_bits(const P4RwRaster *);
extern const uint8_t *p4gl_raster_pixels(const P4RwRaster *, size_t *);
extern void *func_004df3f0(void *);
void p4gl_raster_claimed(void *s) { (void)s; }
void p4gl_raster_release(const void *r, void *s) { (void)r; (void)s; }
int p4gl_raster_upload(void *r, void *s) { (void)r; (void)s; return 0; }
void p4_content_raster_free(void *c) { (void)c; }
void *RwRasterCreate(int32_t w, int32_t h, int32_t d, uint32_t f)
{
    P4RwRaster *r = calloc(1, sizeof *r);
    r->width = w; r->height = h; r->depth = d;
    return func_004db350(NULL, r, (int32_t)f) ? r : NULL;
}
void func_004cde90(void *r) { func_004dd2e0(NULL, r, 0); free(r); }
uint8_t *RwRasterLock(void *r, uint8_t l, int32_t m) { size_t n; (void)l; (void)m; return (uint8_t *)p4gl_raster_pixels(r, &n); }
void *RwRasterUnlock(void *r) { return r; }
uint8_t *RwRasterLockPalette(void *r, int32_t m) { (void)m; return (uint8_t *)(uintptr_t)((P4RwRaster *)r)->palette; }
void *RwRasterUnlockPalette(void *r) { return r; }
static const uint8_t *sAt;
int32_t func_004c1600(void *s, int32_t t, int32_t *size, int32_t *version)
{
    (void)s; (void)t; memcpy(size, sAt + 4, 4); *version = 0x37002; sAt += 12; return 1;
}
int32_t func_004c5250(void *s, void *to, int32_t n) { (void)s; memcpy(to, sAt, (size_t)n); sAt += n; return n; }

static uint8_t gs[1 << 22], want[1 << 22];
static uint32_t block32(uint32_t x, uint32_t y) { return (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2; }
static uint32_t block16(uint32_t x, uint32_t y) { return (y & 1) | (x & 1) << 1 | (y & 2) << 1 | (x & 2) << 2 | (y & 4) << 2; }
static uint32_t at32(uint32_t x, uint32_t y, uint32_t pages) /* bytes */
{
    static const uint8_t c[2][8] = {{0, 1, 4, 5, 8, 9, 12, 13}, {2, 3, 6, 7, 10, 11, 14, 15}};
    return (y / 32 * pages + x / 64) * 8192 + block32(x / 8 % 8, y / 8 % 4) * 256 + y / 2 % 4 * 64 + c[y & 1][x & 7] * 4u;
}
static uint32_t at16(uint32_t x, uint32_t y, uint32_t pages)
{
    static const uint8_t c[16] = {0, 2, 8, 10, 16, 18, 24, 26, 1, 3, 9, 11, 17, 19, 25, 27};
    return (y / 64 * pages + x / 64) * 8192 + block16(x / 16 % 4, y / 8 % 8) * 256 + y / 2 % 4 * 64 + (c[x & 15] + (y & 1) * 4u) * 2u;
}
static uint32_t at8(uint32_t x, uint32_t y, uint32_t pages)
{
    static const uint8_t c[16] = {0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54};
    const uint32_t i = (x & 15) ^ (((y >> 1) ^ (y >> 2)) & 1) * 4;
    return (y / 64 * pages + x / 128) * 8192 + block32(x / 16 % 8, y / 16 % 4) * 256 + y / 4 % 4 * 64 + c[i] + (y & 1) * 8 + (y >> 1 & 1);
}
static uint32_t at4(uint32_t x, uint32_t y, uint32_t pages) /* nibbles */
{
    static const uint8_t c[8] = {0, 8, 32, 40, 64, 72, 96, 104};
    const uint32_t i = (x & 7) ^ (((y >> 1) ^ (y >> 2)) & 1) * 4;
    return ((y / 128 * pages + x / 128) * 8192 + block16(x / 32 % 4, y / 16 % 8) * 256 + y / 4 % 4 * 64) * 2 + c[i] + (x >> 3 & 3) * 2 + (y & 1) * 16 + (y >> 1 & 1);
}
static void colour(uint8_t *to, const uint8_t *from) { memcpy(to, from, 3); to[3] = from[3] >= 128 ? 255 : (uint8_t)(from[3] * 2); }
static uint32_t csm1(uint32_t i) { return (i & ~24u) | (i & 8) << 1 | (i & 16) >> 1; }

/* level's texels as RGBA, alpha 0x80 as 1.0 */
static int decode(const uint8_t *d, uint32_t n, uint32_t level, uint32_t w, uint32_t h, uint32_t depth)
{
    const uint8_t *image[16];
    uint32_t bytes[16], rw[16], rh[16], count = 0, tw = 0, th = 0;
    for (uint32_t o = 0; o + 16 <= n;) {
        uint32_t t[4];
        memcpy(t, d + o, 16); o += 16;
        const uint32_t loops = t[0] & 0x7fff, size = loops * 16;
        if ((t[1] >> 26 & 3) == 2) { if (count == 16) return 0; image[count] = d + o; bytes[count] = size; rw[count] = tw; rh[count++] = th; o += size; continue; }
        for (uint32_t k = 0; k < loops * (t[1] >> 28); k++, o += 16) if (d[o + 8] == 0x52) memcpy(&tw, d + o, 4), memcpy(&th, d + o + 4, 4);
    }
    if (count < level + 1 + (depth != 32)) return 0;
    const uint8_t *in = image[level], *clut = image[count - 1];
    if (depth == 32) { for (uint32_t i = 0; i < w * h; i++) colour(want + i * 4, in + i * 4); return 1; }
    const uint32_t each = bytes[level] / (rw[level] * rh[level]), pages = (w + 127) / 128;
    memset(gs, 0, sizeof gs);
    for (uint32_t y = 0; y < rh[level]; y++)
        for (uint32_t x = 0; x < rw[level]; x++, in += each) memcpy(gs + (each == 4 ? at32(x, y, pages) : at16(x, y, pages)), in, each);
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            const uint32_t a = depth == 4 ? at4(x, y, pages) : 0, i = depth == 8 ? csm1(gs[at8(x, y, pages)]) : gs[a / 2] >> a % 2 * 4 & 15;
            colour(want + (y * w + x) * 4, clut + i * 4);
        }
    return 1;
}
static uint32_t sIndex;
static void compare(P4RwRaster *r)
{
    size_t bytes;
    const uint8_t *pixels = p4gl_raster_pixels(r, &bytes);
    const uint32_t clut = r->cFormat & 0x20 ? 1024 : r->cFormat & 0x40 ? 64 : 0;
    P4PktRaster *a = calloc(1, sizeof *a + bytes + clut);
    a->width = r->width; a->height = r->height; a->depth = p4gl_raster_bits(r); a->stride = r->stride; a->type = r->cType; a->format = r->cFormat;
    a->pixelBytes = (uint32_t)bytes; a->paletteBytes = clut;
    memcpy(a + 1, pixels, bytes);
    memcpy((uint8_t *)(a + 1) + bytes, (void *)(uintptr_t)r->palette, clut);
    const int slot = asset_claim(sIndex++);
    upload_raster((uint32_t)slot, a);
    if (!sHasTexture[slot]) { printf(" not-uploaded"); free(a); return; }
    const SceGxmTexture *t = &sTexture[slot];
    const uint8_t *texel = sceGxmTextureGetData(t), *palette = clut ? sceGxmTextureGetPalette(t) : NULL;
    uint32_t bad = 0, first = 0; uint8_t got[4], is[4] = {0};
    for (uint32_t i = 0; i < (uint32_t)(r->width * r->height); i++) {
        memcpy(got, clut == 1024 ? palette + texel[i] * 4 : clut ? palette + (texel[i / 2] >> i % 2 * 4 & 15) * 4 : texel + i * 4, 4);
        if (memcmp(got, want + i * 4, 4) != 0 && bad++ == 0) first = i, memcpy(is, got, 4);
    }
    if (bad == 0) printf(" same");
    else printf(" differ:%u,%u,%u:%02x%02x%02x%02x/%02x%02x%02x%02x", bad, first % (uint32_t)r->width, first / (uint32_t)r->width, is[0], is[1], is[2], is[3],
                want[first * 4], want[first * 4 + 1], want[first * 4 + 2], want[first * 4 + 3]);
    texels_free(sAssetGpu[slot]); sAssetGpu[slot] = NULL; asset_free(slot);
    free(a);
}
int main(void)
{
    uint32_t head[2];
    while (fread(head, 4, 2, stdin) == 2) {
        uint8_t *b = calloc(1, head[1] + 16);
        if (fread(b, 1, head[1], stdin) != head[1]) return 1;
        if (head[0] == 0) {
            uint32_t h[16];
            memcpy(h, b + 12, 64); sAt = b;
            P4RwRaster *r = func_004df3f0(NULL);
            printf("%s", decode(b + 88, head[1] - 88, 0, h[0], h[1], h[2]) ? "" : " undecoded"); compare(r);
            const uint32_t level = h[7] >> 2 & 7;
            extern uint32_t test_last_level(const void *);
            if (level != 0) { P4RwRaster *l = (void *)(uintptr_t)test_last_level(r); if (l && decode(b + 88, head[1] - 88, level, h[0] >> level, h[1] >> level, h[2])) compare(l); else printf(" no-last-level"); }
            func_004cde90(r);
        } else { /* uttmxCreateRasterFromTmx (decomp/src/uttmx.c): the palette's first entries and the pixels copied as they lie, 24 bits as 4 bytes a texel */
            const uint32_t w = b[18] | b[19] << 8, h = b[20] | b[21] << 8, f = b[22], bits = f == 0 ? 32 : f == 1 ? 24 : f == 0x13 ? 8 : 4;
            const uint32_t entries = bits < 16 ? 1u << bits : 0, skip = b[16] * entries * (b[17] ? 2 : 4), size = bits >= 24 ? w * h * 4 : w * bits / 8 * h;
            P4RwRaster *r = RwRasterCreate((int32_t)w, (int32_t)h, (int32_t)bits, (bits == 8 ? 0x2000u : bits == 4 ? 0x4000u : 0) | 0x504u);
            if (r == NULL) { puts(" refused"); free(b); continue; }
            memcpy(RwRasterLock(r, 0, 1), b + 64 + skip, size);
            if (entries) memcpy(RwRasterLockPalette(r, 1), b + 64, entries * 4);
            for (uint32_t i = 0; i < w * h; i++) {
                const uint8_t *p = b + 64 + skip;
                colour(want + i * 4, bits >= 24 ? p + i * 4 : b + 64 + (bits == 8 ? csm1(p[i]) : p[i / 2] >> i % 2 * 4 & 15u) * 4);
            }
            compare(r); func_004cde90(r);
        }
        putchar('\n'); free(b);
    }
    return 0;
}
