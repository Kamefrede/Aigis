/* ptank_place_test: where a particle tank's sprites land (src/render/p4gl_ptank.c), against a paused Shuffle Time of the original: its camera, five
 * of its light spots, and the screen box the retail VU1 program gives each. The tank has platFlags 0 and a frame at (0, 100, 100) that must not move it.
 *
 * Build and run (from the repository root):
 *   clang -m32 -O1 -D_GNU_SOURCE -Iinclude -Isrc/render tools/p3/tests/ptank_place_test.c -o ptank_place_test -lm && ./ptank_place_test
 * Exit 0 = passes, 1 = a spot is elsewhere, of another size or strength, or not drawn. */
#include <math.h>
#include <sys/mman.h>

#include "../../../src/render/p4gl_ptank.c"

#define SPOTS 5
#define SCREEN_W 640.0f
#define SCREEN_H 448.0f

static const float kEye[3] = {0.0f, 100.0f, 0.0f};
static const float kViewWindow[2] = {0.647058010f, 0.363970160f};
static const float kSpot[SPOTS][3] = {
    {-11.7986984f, 43.3091202f, 185.275528f}, {67.6884766f, 103.30912f, 162.418381f}, {53.4760284f, 73.0527115f, 143.370773f},
    {-25.4250717f, 136.495926f, 160.660141f}, {41.9742126f, 32.1735916f, 186.52095f},
};
static const uint8_t kAlpha[SPOTS] = {120, 128, 128, 128, 82};
/* centre x, y, width, height in pixels of the 640 x 448 picture */
static const float kBox[SPOTS][4] = {
    {351.494f, 412.312f, 53.385f, 66.435f}, {113.896f, 211.461f, 60.898f, 75.784f}, {135.539f, 339.674f, 68.988f, 85.852f},
    {398.264f, 84.196f, 61.564f, 76.613f}, {208.709f, 447.797f, 53.028f, 65.991f},
};

static int fails;
static int drawn;

static void near_to(const char *what, int spot, float got, float want)
{
    if (fabsf(got - want) > 0.01f) {
        fprintf(stderr, "ptank_place_test: spot %d %s is %g, not %g\n", spot, what, (double)got, (double)want);
        fails++;
    }
}

void p4_sincosf(float angle, float *sine, float *cosine) { *sine = sinf(angle); *cosine = cosf(angle); }
int p4pkt_rec_traced(void) { return 0; }
uint32_t p4gl_render_state(uint32_t state) { (void)state; return 0; }
const void *p4gl_camera_current(void) { return kEye; }

/* The camera looks along +z; ltm places the object as p4rw_camera.c does. */
int p4gl_camera_object_matrix(const void *ltm, const void *camera, float m[4][4], float mvpCol[16])
{
    (void)camera;
    (void)mvpCol;
    memset(m, 0, 16 * sizeof(float));
    for (int i = 0; i < 3; i++) {
        m[i][i] = 1.0f;
        m[i][3] = (ltm != NULL ? ((const float *)ltm)[12 + i] : 0.0f) - kEye[i];
    }
    m[3][3] = 1.0f;
    return 1;
}

int p4gl_camera_projection(const void *camera, float out[8])
{
    (void)camera;
    memset(out, 0, 8 * sizeof(float));
    out[0] = -1.0f / kViewWindow[0];
    out[1] = 1.0f / kViewWindow[1];
    out[2] = 1.0f;
    return 1;
}

int p4gl_clip_draw_triangles(const P4ClipVertex *verts, uint32_t numVerts, const uint32_t *indices, uint32_t numIndices, const P4ClipDrawParams *params)
{
    (void)indices;
    drawn++;
    if (numVerts != 4 * SPOTS || numIndices != 6 * SPOTS || !params->blend || params->alpha != 0x44u) {
        fprintf(stderr, "ptank_place_test: %u vertices, %u indices, blend %d\n", (unsigned)numVerts, (unsigned)numIndices, params->blend);
        fails++;
        return 1;
    }
    for (int i = 0; i < SPOTS; i++) {
        const P4ClipVertex *v = &verts[4 * i];
        const float left = (0.5f + 0.5f * v[0].pos[0] / v[0].pos[3]) * SCREEN_W;
        const float right = (0.5f + 0.5f * v[2].pos[0] / v[2].pos[3]) * SCREEN_W;
        const float top = (0.5f - 0.5f * v[0].pos[1] / v[0].pos[3]) * SCREEN_H;
        const float bottom = (0.5f - 0.5f * v[2].pos[1] / v[2].pos[3]) * SCREEN_H;
        near_to("x", i, 0.5f * (left + right), kBox[i][0]);
        near_to("y", i, 0.5f * (top + bottom), kBox[i][1]);
        near_to("width", i, right - left, kBox[i][2]);
        near_to("height", i, bottom - top, kBox[i][3]);
        near_to("alpha", i, v[0].col[3] * 255.0f, kAlpha[i]);
    }
    return 1;
}

static void put(void *base, size_t at, uint32_t value) { memcpy((uint8_t *)base + at, &value, sizeof value); }
static void put_pointer(void *base, size_t at, const void *pointer) { put(base, at, P4_H2G(pointer)); }
static void put_float(void *base, size_t at, float value) { memcpy((uint8_t *)base + at, &value, sizeof value); }

int main(void)
{
    enum { STRIDE = 16, PLUGIN = 0x80 };
    static uint8_t atomic[0x100], frame[0x100], record[0x140], userData[0x300], particles[SPOTS * STRIDE];
    uint8_t *const pd = record + PT_PUBLIC;
    const uintptr_t slot = P4_GPADDR(0xba80);

    if (mmap((void *)(slot & ~(uintptr_t)0xfff), 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED) {
        perror("ptank_place_test: mmap");
        return 1;
    }
    P4_G32(slot) = PLUGIN;
    put_pointer(atomic, 4, frame);
    put_float(frame, 80 + 52, 100.0f);
    put_float(frame, 80 + 56, 100.0f);
    put_pointer(atomic, PLUGIN, record);
    put(record, PT_MAXCOUNT, 128);
    put(record, PT_ACTCOUNT, SPOTS);
    put(pd, PD_DATAFLAGS, 0x20080003u);
    put(pd, PD_VALPHA, 1);
    put_float(pd, PD_CSIZE, 20.0f);
    put_float(pd, PD_CSIZE + 4, 20.0f);
    put_pointer(pd, PD_USERDATA, userData);
    put(userData, SKY_ALPHA, 0x44);
    put(userData, SKY_TEST, 0x50000);
    put_pointer(pd, PD_CLUSTER + 8 * CL_POSITION, particles);
    put(pd, PD_CLUSTER + 8 * CL_POSITION + 4, STRIDE);
    put_pointer(pd, PD_CLUSTER + 8 * CL_COLOR, particles + 12);
    put(pd, PD_CLUSTER + 8 * CL_COLOR + 4, STRIDE);
    for (int i = 0; i < SPOTS; i++) {
        memcpy(particles + i * STRIDE, kSpot[i], sizeof kSpot[i]);
        put(particles, (size_t)i * STRIDE + 12, 0xffffffu | (uint32_t)kAlpha[i] << 24);
    }
    if (p4gl_ptank_draw(atomic) != 1 || drawn != 1) {
        fprintf(stderr, "ptank_place_test: the tank was not drawn\n");
        fails++;
    }
    return fails != 0;
}
