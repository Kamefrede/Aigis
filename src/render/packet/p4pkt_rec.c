/* The Linux frame recorder: P4PC_FRAME_CAPTURE=<flip> runs the front half (p4pkt_front.c) beside the GL backend for that flip and
 * writes its packets to P4PC_FRAME_CAPTURE_PATH (default frame-<flip>.p3f in the working directory).
 * P4PC_FRAME_CAPTURE=<flip>:<step> records that flip and every <step>-th after it, to sweep a scene for its costliest frame; the path
 * then holds one %ld for the flip. */
#include "p4pkt.h"

#include <stdio.h>
#include <stdlib.h>

#include "p4pc/platform.h"

static int sParsed, sDone;
static long sFlip = -1, sStep, sCaptured;
static P4PktBuffer sStream;

/* Called where a camera update begins: the first one of the armed flip starts the stream. */
void p4pkt_rec_camera_begin(void)
{
    if (!sParsed) {
        const char *e = getenv("P4PC_FRAME_CAPTURE");
        sParsed = 1;
        if (e != NULL) {
            char *rest;
            sFlip = strtol(e, &rest, 10);
            if (*rest == ':') sStep = strtol(rest + 1, NULL, 10);
        }
    }
    long flip = (long)p4pc_flip_count();
    int armed = sStep > 0 ? flip >= sFlip && (flip - sFlip) % sStep == 0 : flip == sFlip;
    if (sFlip < 0 || sDone || p4pkt_active() || !armed) return;
    sCaptured = flip;
    p4pkt_begin(&sStream, (uint32_t)flip, 640u, 448u);
}

int p4pkt_rec_traced(void)
{
    return p4pkt_active();
}

/* Called before the flip is shown: ends the stream and writes the file. */
void p4pkt_rec_present(void)
{
    size_t size = 0;
    char name[4096];
    const char *path = getenv("P4PC_FRAME_CAPTURE_PATH");

    if (!p4pkt_active()) return;
    p4pkt_present(p4pc_flip_count());
    const uint8_t *bytes = p4pkt_end(&size);
    sDone = sStep <= 0;
    if (path == NULL) {
        snprintf(name, sizeof name, "frame-%ld.p3f", sCaptured);
        path = name;
    } else if (sStep > 0) {
        snprintf(name, sizeof name, path, sCaptured);
        path = name;
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL || fwrite(bytes, 1, size, f) != size) {
        fprintf(stderr, "p4pkt: could not write %s\n", path);
        if (f != NULL) fclose(f);
        return;
    }
    fclose(f);
    fprintf(stderr, "p4pkt: captured flip %ld, %zu bytes, %s\n", sCaptured, size, path);
}
