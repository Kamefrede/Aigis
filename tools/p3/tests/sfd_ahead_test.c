/* The demuxer hands out the same packets whether its chunks are read ahead, read on the spot, or read again after a failed read. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../src/movie/sfd_demux.h"
#include "../../../src/platform/files/io_worker.h"
#include "../../../src/platform/files/vfs.h"

#define CHUNK (256 * 1024)

static uint8_t *file;
static long long file_size, file_pos;
static int available, fail_every, submitted, finished, freed, sync_reads;

struct P4IoJob {
    long long offset;
    size_t n;
    int failed;
};

int vfs_open(const char *path, int flags) {
    (void)path;
    (void)flags;
    file_pos = 0;
    return 3;
}
int vfs_close(int fd) {
    (void)fd;
    return 0;
}
long long vfs_seek(int fd, long long offset, int whence) {
    (void)fd;
    return file_pos = offset + (whence == 1 ? file_pos : whence == 2 ? file_size : 0);
}
int vfs_read(int fd, void *dst, int n) {
    (void)fd;
    if (n > file_size - file_pos) n = (int)(file_size - file_pos);
    memcpy(dst, file + file_pos, (size_t)n);
    file_pos += n;
    sync_reads++;
    return n;
}
int vfs_read_extent(int fd, int n, FILE **fp, long long *offset, long long *pos) {
    (void)fd;
    if (n <= 0 || n > file_size - file_pos) return -1;
    *fp = stdin;
    *offset = *pos = file_pos;
    file_pos += n;
    return 0;
}
void vfs_read_delivered(int fd, const void *dst, int n, long long pos, uint64_t start) {
    (void)fd;
    (void)start;
    assert(memcmp(dst, file + pos, (size_t)n) == 0);
}
int p4_io_available(FILE *fp) {
    (void)fp;
    return available;
}
P4IoJob *p4_io_submit(FILE *fp, long long offset, size_t n) {
    P4IoJob *job = malloc(sizeof *job);
    (void)fp;
    job->offset = offset;
    job->n = n;
    job->failed = fail_every && ++submitted % fail_every == 0;
    return job;
}
int p4_io_finish(P4IoJob *job, void *dst) {
    const int rc = job->failed ? -1 : 0;
    if (!rc) memcpy(dst, file + job->offset, job->n);
    free(job);
    finished++;
    return rc;
}
void p4_io_free(P4IoJob *job) {
    free(job);
    freed++;
}

static uint64_t walk(int packets) {
    uint64_t h = 14695981039346656037u;
    SfdDemux *d = sfd_demux_open("X");
    SfdPacket pk;
    int n = 0;
    while (n < packets && sfd_demux_next(d, &pk)) {
        n++;
        h = (h ^ (uint64_t)pk.offset ^ (uint64_t)pk.stream_id << 40) * 1099511628211u;
        for (int i = 0; i < pk.size; i++) h = (h ^ pk.data[i]) * 1099511628211u;
    }
    assert(!sfd_demux_failed(d));
    sfd_demux_close(d);
    return h ^ (uint64_t)n;
}

static void build(long long want) {
    file = malloc((size_t)want + 70000);
    file_size = 0;
    srand(7);
    while (file_size < want) {
        const int len = 1 + rand() % (rand() % 9 ? 2000 : 65000);
        const uint8_t head[] = {0, 0, 1, rand() % 3 ? 0xE0 : 0xC0, (uint8_t)(len >> 8), (uint8_t)len};
        uint8_t *p = file + file_size;
        memcpy(p, head, sizeof head);
        for (int i = 0; i < len; i++) p[6 + i] = (uint8_t)(1 + rand() % 0x3F);
        file_size += 6 + len;
    }
}

int main(void) {
    static const long long sizes[] = {900, CHUNK - 4000, CHUNK, 4 * CHUNK, 3000000, 28 * CHUNK};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        build(sizes[i]);
        available = 0;
        const uint64_t whole = walk(1 << 30), part = walk(9);
        available = 1;
        fail_every = 0;
        finished = sync_reads = 0;
        assert(walk(1 << 30) == whole);
        assert(finished == (file_size + CHUNK - 1) / CHUNK);
        assert(sync_reads <= 1); /* the one that finds the end of the file */
        assert(walk(9) == part);
        fail_every = 3;
        assert(walk(1 << 30) == whole);
        free(file);
    }
    assert(freed > 0);
    puts("sfd read ahead ok");
    return 0;
}
