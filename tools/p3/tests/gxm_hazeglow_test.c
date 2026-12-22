/* gxm.c find_im3d_haze (gxm_hazeglow_broken.sh builds and runs it): a depth-tested additive Im2D glow of coarse texels joins the smoke's
 * segment, whichever primitive draws it, and one the quarter target would change does not; smoke blended over smoke may meet the solids' depth. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/gxm.c"

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

#define CHECK(ok, what) do { if (!(ok)) { printf("%s\n", what); exit(1); } } while (0)
static uint8_t sTexels[64 * 64 * 4] __attribute__((aligned(16)));
static ImVertex sVertices[5][5];

/* The whole screen at depth z, its texture 64 texels wide and high. */
static Draw *layer(int kind, uint8_t blend, SceGxmPrimitiveType primitive, float z)
{
    static const uint16_t list[6] = {0, 1, 2, 2, 1, 3}, strip[4] = {0, 1, 2, 3}, fan[5] = {0, 1, 4, 3, 2};
    const unsigned i = sDrawCount++;
    Draw *d = &sDraws[i];
    memset(d, 0, sizeof *d);
    for (int k = 0; k < 4; k++)
        sVertices[i][k] = (ImVertex){.pos = {(float)(k & 1) * 2.0f - 1.0f, 1.0f - (float)(k >> 1) * 2.0f, z, 1.0f}, .col = {1, 1, 1, 0.5f},
                                     .uv = {(float)(k & 1), (float)(k >> 1)}, .fog = 1.0f};
    sVertices[i][4] = sVertices[i][3]; /* the middle of the right side, a fan's own corner */
    sVertices[i][4].pos[1] = 0.0f, sVertices[i][4].uv[1] = 0.5f;
    d->kind = kind, d->blend = blend, d->mask = SCE_GXM_COLOR_MASK_ALL, d->fix = 1.0f, d->testMode = ALPHA_TEST_OFF, d->clip = CLIP_NONE;
    d->variant[0] = FP_TEXTURE, d->depthTest = 1, d->alphaUnread = 1;
    d->vertices = sVertices[i], d->vertexBytes = sizeof sVertices[i], d->primitive = primitive;
    d->indices = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? list : primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN ? fan : strip;
    d->indexCount = primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? 6 : primitive == SCE_GXM_PRIMITIVE_TRIANGLE_FAN ? 5 : 4;
    sceGxmTextureInitLinear(&d->texture, sTexels, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, 64, 64, 0);
    return d;
}

/* Four layers of smoke, the last the farthest, and a glow after them. */
static Draw *frame(int kind, uint8_t blend, SceGxmPrimitiveType primitive)
{
    sDrawCount = 0;
    for (int k = 0; k < 4; k++) layer(IM3D, GXM_HAZE_OVER, SCE_GXM_PRIMITIVE_TRIANGLES, 0.5f + 0.1f * (float)k);
    return layer(kind, blend, primitive, 0.4f);
}

static void stays_out(const Draw *glow, const char *what)
{
    CHECK(find_im3d_haze() && sDraws[0].segment == 1, "the smoke alone is no segment");
    CHECK(glow->segment == 0, what);
}

int main(void)
{
    const float screen = (float)WIDTH * (float)HEIGHT;
    static const SceGxmPrimitiveType ways[3] = {SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_PRIMITIVE_TRIANGLE_FAN};
    for (int w = 0; w < 3; w++) {
        const Draw *glow = frame(IM2D, GXM_HAZE_ADD, ways[w]);
        float fine = 0.0f;
        CHECK(fabsf(haze_area(glow, &fine, HAZE_ADD_FINE_SCALE) - screen) < 1.0f && fine == 0.0f, "a glow's area");
        CHECK(find_im3d_haze() && sSegmentCount == 1 && glow->segment == 1 && sSegments[0].count == 5, "a glow stays out");
        CHECK(fabsf(sSegments[0].pixels - 5.0f * screen) < 8.0f, "a glow's pixels");
        CHECK(fabsf(nearer_pixels(1) - 4.0f * screen) < 8.0f, "the pixels nearer than the farthest layer");
        CHECK(segment_depth_pays(1, nearer_pixels(1), GXM_HAZE_DEPTH_LEAST_NS), "smoke blended over smoke is drawn again");
    }
    Draw *d = frame(IM2D, GXM_HAZE_OVER, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP);
    stays_out(d, "a veil of the 2D layer joins");
    d = frame(IM2D, GXM_HAZE_ADD, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP), d->depthTest = 0;
    stays_out(d, "an untested glow joins");
    d = frame(IM2D, GXM_HAZE_ADD, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP), d->alphaUnread = 0;
    stays_out(d, "a glow whose alpha is read joins");
    d = frame(IM2D, GXM_HAZE_ADD, SCE_GXM_PRIMITIVE_LINES);
    stays_out(d, "lines join");
    d = frame(IM2D, GXM_HAZE_ADD, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP);
    for (int k = 0; k < 4; k++) sVertices[4][k].uv[0] *= 8.0f;
    stays_out(d, "a glow of fine texels joins");
    d = frame(IM2D, GXM_HAZE_ADD, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP), sVertices[4][3].pos[3] = 2.0f;
    stays_out(d, "a glow in perspective joins");
    printf("gxm_hazeglow_test: ok\n");
    return 0;
}
