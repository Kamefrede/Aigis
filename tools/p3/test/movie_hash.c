/* movie_hash: the FFmpeg-dependent output of the movie player, hashed, for comparing two FFmpeg builds (an FFmpeg update must not
 * change a picture or a sample: src/render/p4gl_yuv_shader.h models the pinned libswscale exactly).
 *
 *   movie_hash FILE.SFD...      one line per movie, then an ALL line:
 *                               <name> pictures=N yuv=<fnv64> rgba=<fnv64> adx_frames=N adx_rate=R adx_ch=C pcm=<fnv64>
 *
 * Each movie goes through the player's own code (src/movie/sfd_demux.c, mpeg2_dec.c, adx_dec.c) as src/movie/mwply.c drives it:
 * video stream 0xE0 into p4mpeg2_feed, stream 0xC0 into p4adx_feed, every picture received in display order, a flush at the end.
 * Hashed: the decoded 4:2:0 planes (libavcodec), the libswscale RGBA of each picture (p4mpeg2_to_rgba) and the 16-bit PCM of the
 * ADX track (adx_dec.c's own decoder). The files are read from the host file system (the SFDs copied off the disc; a stand-in for the
 * port VFS below), so the tool never needs the disc image or the game.
 *
 * Build (tools/p3/test/movie_hash.sh does it for each target): cc -O2 -Isrc/movie -Iinclude -Isrc/platform/files tools/p3/test/movie_hash.c
 *   src/movie/sfd_demux.c src/movie/mpeg2_dec.c src/movie/comb.c src/movie/adx_dec.c -lavcodec -lswscale -lavutil -lpthread -lm */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adx_dec.h"
#include "mpeg2_dec.h"
#include "sfd_demux.h"

/* ---- the port VFS, as far as sfd_demux.c uses it: host paths, read-only */
#define MAX_FILES 8
static FILE *files[MAX_FILES];

int vfs_open(const char *path, int writable) {
    if (writable) return -1;
    for (int i = 0; i < MAX_FILES; ++i) {
        if (!files[i]) {
            files[i] = fopen(path, "rb");
            return files[i] ? i : -1;
        }
    }
    return -1;
}

int vfs_read(int fd, void *dst, int n) {
    if (fd < 0 || fd >= MAX_FILES || !files[fd] || n < 0) return -1;
    size_t got = fread(dst, 1, (size_t)n, files[fd]);
    if (got < (size_t)n && ferror(files[fd])) return -1;
    return (int)got;
}

long long vfs_seek(int fd, long long offset, int whence) {
    if (fd < 0 || fd >= MAX_FILES || !files[fd]) return -1;
    if (fseek(files[fd], (long)offset, whence)) return -1;
    return ftell(files[fd]);
}

int vfs_close(int fd) {
    if (fd < 0 || fd >= MAX_FILES || !files[fd]) return -1;
    fclose(files[fd]);
    files[fd] = NULL;
    return 0;
}

/* ---- FNV-1a 64 */
static void fnv(uint64_t *h, const void *p, size_t n) {
    const uint8_t *b = p;
    for (size_t i = 0; i < n; ++i) {
        *h ^= b[i];
        *h *= 0x100000001b3ull;
    }
}

typedef struct Totals {
    uint64_t yuv, rgba, pcm;
    long pictures, adx_frames;
} Totals;

static void take_picture(const P4Mpeg2Frame *f, Totals *t, uint8_t **rgba, size_t *cap) {
    for (int p = 0; p < 3; ++p) {
        int w = p ? (f->width + 1) / 2 : f->width, h = p ? (f->height + 1) / 2 : f->height;
        for (int y = 0; y < h; ++y) fnv(&t->yuv, f->plane[p] + (size_t)y * f->stride[p], (size_t)w);
    }
    size_t need = (size_t)f->width * f->height * 4;
    if (need > *cap) {
        free(*rgba);
        *rgba = malloc(need);
        *cap = *rgba ? need : 0;
    }
    if (!*rgba || p4mpeg2_to_rgba(f, *rgba)) {
        fprintf(stderr, "movie_hash: RGBA conversion failed\n");
        exit(1);
    }
    fnv(&t->rgba, *rgba, need);
    t->pictures++;
}

static void take_pcm(P4Adx *a, Totals *t) {
    int16_t buf[4096 * 8];
    int ch = p4adx_channels(a);
    if (ch <= 0) return;
    int n;
    while ((n = p4adx_pull(a, buf, 4096)) > 0) {
        fnv(&t->pcm, buf, (size_t)n * (size_t)ch * sizeof *buf);
        t->adx_frames += n;
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: movie_hash FILE.SFD...\n");
        return 2;
    }
    uint64_t all = 0xcbf29ce484222325ull;
    uint8_t *rgba = NULL;
    size_t cap = 0;
    int bad = 0;
    for (int i = 1; i < argc; ++i) {
        Totals t = {0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0xcbf29ce484222325ull, 0, 0};
        SfdDemux *d = sfd_demux_open(argv[i]);
        P4Mpeg2 *v = p4mpeg2_open();
        P4Adx *a = p4adx_open();
        if (!d || !v || !a) {
            fprintf(stderr, "movie_hash: cannot open %s\n", argv[i]);
            return 1;
        }
        p4adx_set_limit(a, 1 << 22);
        SfdPacket pk;
        P4Mpeg2Frame f;
        int errors = 0;
        while (sfd_demux_next(d, &pk) == 1) {
            if (pk.stream_id == SFD_STREAM_VIDEO0) {
                if (p4mpeg2_feed(v, pk.data, pk.size, pk.has_pts ? pk.pts : INT64_MIN) < 0) errors++;
                while (p4mpeg2_receive(v, &f)) take_picture(&f, &t, &rgba, &cap);
            } else if (pk.stream_id == 0xC0) {
                if (p4adx_feed(a, pk.data, pk.size) < 0) errors++;
                take_pcm(a, &t);
            }
        }
        if (sfd_demux_failed(d)) errors++;
        p4mpeg2_flush(v);
        while (p4mpeg2_receive(v, &f)) take_picture(&f, &t, &rgba, &cap);
        take_pcm(a, &t);
        const char *name = strrchr(argv[i], '/');
        name = name ? name + 1 : argv[i];
        printf("%s pictures=%ld yuv=%016" PRIx64 " rgba=%016" PRIx64 " adx_frames=%ld adx_rate=%d adx_ch=%d pcm=%016" PRIx64 "%s\n", name, t.pictures,
               t.yuv, t.rgba, t.adx_frames, p4adx_sample_rate(a), p4adx_channels(a), t.pcm, errors ? " ERRORS" : "");
        uint64_t row[5] = {t.yuv, t.rgba, t.pcm, (uint64_t)t.pictures, (uint64_t)t.adx_frames};
        fnv(&all, row, sizeof row);
        bad |= errors != 0;
        p4adx_close(a);
        p4mpeg2_close(v);
        sfd_demux_close(d);
    }
    printf("ALL %016" PRIx64 "\n", all);
    free(rgba);
    return bad;
}
