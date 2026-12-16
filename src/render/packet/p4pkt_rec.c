/* The Linux frame recorder: P4PC_FRAME_CAPTURE=<flip> runs the front half (p4pkt_front.c) beside the GL backend for that flip and
 * writes its packets to P4PC_FRAME_CAPTURE_PATH (default frame-<flip>.p3f in the working directory). */
#include "p4pkt.h"

#include <stdio.h>
#include <stdlib.h>

#include "p4pc/platform.h"

static int sParsed, sDone;
static long sFlip = -1;

/* Called where a camera update begins: the first one of the armed flip starts the stream. */
void p4pkt_rec_camera_begin(void)
{
    if (!sParsed) {
        const char *e = getenv("P4PC_FRAME_CAPTURE");
        sParsed = 1;
        if (e != NULL) sFlip = atol(e);
    }
    if (sFlip < 0 || sDone || p4pkt_active() || (long)p4pc_flip_count() != sFlip) return;
    p4pkt_begin((uint32_t)sFlip, 640u, 448u);
}

int p4pkt_rec_traced(void)
{
    return p4pkt_active();
}

/* Called before the flip is shown: ends the stream and writes the file. */
void p4pkt_rec_present(void)
{
    size_t size = 0;
    char fallback[64];
    const char *path = getenv("P4PC_FRAME_CAPTURE_PATH");

    if (!p4pkt_active()) return;
    p4pkt_present(p4pc_flip_count());
    const uint8_t *bytes = p4pkt_end(&size);
    sDone = 1;
    if (path == NULL) {
        snprintf(fallback, sizeof fallback, "frame-%ld.p3f", sFlip);
        path = fallback;
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL || fwrite(bytes, 1, size, f) != size) {
        fprintf(stderr, "p4pkt: could not write %s\n", path);
        if (f != NULL) fclose(f);
        return;
    }
    fclose(f);
    fprintf(stderr, "p4pkt: captured flip %ld, %zu bytes, %s\n", sFlip, size, path);
}
