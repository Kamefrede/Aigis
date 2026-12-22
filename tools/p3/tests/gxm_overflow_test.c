/* gxm.c on frames that need more than its ring or its draws hold (gxm_overflow_broken.sh builds and runs it): the game goes on, what does not
 * fit is left out and a small draw after it is still drawn; and a list of which few triangles show takes the ring for those alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../../../src/render/gxm/gxm.c"

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

enum { LIST = 6000 };
static uint8_t sStream[64 * 1024 * 1024];
static size_t sSize;

static void *chunk(uint32_t tag, size_t size)
{
    const P4PktChunk head = {tag, (uint32_t)size};
    memcpy(sStream + sSize, &head, sizeof head);
    void *body = memset(sStream + sSize + sizeof head, 0, size);
    sSize += sizeof head + size;
    return body;
}

static void begin(void)
{
    sSize = 0;
    *(P4PktFile *)chunk(P4PKT_FILE, sizeof(P4PktFile)) = (P4PktFile){P4PKT_MAGIC, P4PKT_VERSION, 0, 640, 448};
}

/* A list of small triangles in clip space, of which those from `shown` on have alpha 0; neighbours of another blend do not join. */
static void list(uint32_t vertices, uint32_t shown, uint32_t blend)
{
    P4PktDrawIm *im = chunk(P4PKT_DRAW_IM3D, sizeof *im + vertices * 40u);
    im->state = (P4PktState){.cull = 1, .alpha1 = blend, .texture = P4PKT_NONE, .materialColour = 0xffffffffu};
    im->primitive = 4, im->vertexCount = vertices, im->vertexSize = 40;
    float *f = (float *)(im + 1);
    for (uint32_t i = 0; i < vertices; i++, f += 10) {
        f[0] = i % 3u == 1u ? 0.1f : 0.0f, f[1] = i % 3u == 2u ? 0.1f : 0.0f, f[2] = 0.5f, f[3] = 1.0f;
        f[4] = f[5] = f[6] = 0.5f, f[7] = i < shown ? 0.5f : 0.0f;
    }
}

static unsigned frame(void)
{
    static uint32_t flip;
    const unsigned before = sGxmCount.draws, frames = sLiveFrames;
    p3gxm_live_frame(sStream, sSize, ++flip);
    if (sLiveFrames != frames + 1u) puts("FAIL a frame not presented"), exit(1);
    return sGxmCount.draws - before;
}

static void check(unsigned got, unsigned want, const char *what)
{
    if (got == want) return;
    printf("FAIL %s: %u draws, not %u\n", what, got, want);
    exit(1);
}

int main(void)
{
    p3gxm_live_open(0, 0, 0);
    sCounting = 1;

    /* 264,000 bytes of vertices and 12,000 of indices each: 15 fit in 4 MB, and the small list after the 40 */
    begin();
    for (int i = 0; i < 40; i++) list(LIST, LIST, i % 2 ? 0x44u : 0x48u);
    list(3, 3, 0x42u);
    check(frame(), 15 + 1, "a frame of more than the ring");

    begin();
    for (int i = 0; i < 40; i++) list(LIST, 6, i % 2 ? 0x44u : 0x48u);
    check(frame(), 40, "lists of which two triangles show");

    begin();
    for (int i = 0; i < 40; i++) list(LIST, LIST - 3, i % 2 ? 0x44u : 0x48u);
    list(3, 3, 0x42u);
    check(frame(), 15 + 1, "lists of which all but a triangle show");

    begin();
    for (int i = 0; i < 5000; i++) list(3, 3, i % 2 ? 0x44u : 0x48u);
    check(frame(), MAX_DRAWS, "a frame of more than the draws");

    begin();
    list(3, 3, 0x44u);
    check(frame(), 1, "the frame after");
    puts("gxm_overflow_test: ok");
    fflush(stdout);
    _exit(0);
}
