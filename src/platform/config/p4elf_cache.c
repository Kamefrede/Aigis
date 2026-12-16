/* See p4elf_cache.h. */
#include "p4elf_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/hostpath.h"

/* The disc is larger than 2 GB and the executable is near its end. */
static int seek64(FILE *f, long long off)
{
#ifdef _WIN32
    return _fseeki64(f, off, SEEK_SET);
#else
    return fseeko(f, (off_t)off, SEEK_SET);
#endif
}

static int (*disc_read)(const char *iso, long long offset, void *dst, size_t n);

void p4elf_cache_set_disc_read(int (*read_fn)(const char *iso, long long offset, void *dst, size_t n))
{
    disc_read = read_fn;
}

static int read_disc(const char *iso, long long offset, void *dst, size_t n)
{
    FILE *in;
    int rc;

    if (disc_read != NULL) {
        return disc_read(iso, offset, dst, n);
    }
    in = p4_host_fopen(iso, "rb");
    rc = in != NULL && seek64(in, offset) == 0 && fread(dst, 1, n, in) == n ? 0 : -1;
    if (in != NULL) {
        fclose(in);
    }
    return rc;
}

/* True when the file at `path` has exactly `size` bytes and their SHA-256 is `digest`. */
static int copy_matches(const char *path, long long size, const char *digest)
{
    unsigned char chunk[16384];
    char have[P4_CONTENT_DIGEST_HEX + 1];
    P4ContentDigest state;
    long long left = size;
    FILE *f = p4_host_fopen(path, "rb");

    if (f == NULL) {
        return 0;
    }
    p4_content_digest_begin(&state);
    while (left > 0) {
        size_t want = left < (long long)sizeof chunk ? (size_t)left : sizeof chunk;

        if (fread(chunk, 1, want, f) != want) {
            fclose(f);
            return 0; /* shorter than the disc's file */
        }
        p4_content_digest_update(&state, chunk, want);
        left -= (long long)want;
    }
    if (fgetc(f) != EOF) {
        fclose(f);
        return 0; /* longer than the disc's file */
    }
    fclose(f);
    p4_content_digest_end(&state, have);
    return strcmp(have, digest) == 0;
}

int p4elf_cache_sync(const char *iso, long long offset, long long size, const char *cache, char digest[P4_CONTENT_DIGEST_HEX + 1], int *rewrote)
{
    FILE *out;
    char *buf;

    if (rewrote != NULL) {
        *rewrote = 0;
    }
    buf = size > 0 ? malloc((size_t)size) : NULL;
    if (buf == NULL || read_disc(iso, offset, buf, (size_t)size) != 0) {
        free(buf);
        return P4ELF_CACHE_READ_ERROR;
    }
    p4_content_digest(buf, (size_t)size, digest);
    if (copy_matches(cache, size, digest)) {
        free(buf);
        return 0; /* the copy of this disc's executable, as before */
    }
    out = p4_host_fopen(cache, "wb");
    if (out == NULL || fwrite(buf, 1, (size_t)size, out) != (size_t)size) {
        if (out != NULL) {
            fclose(out);
        }
        free(buf);
        return P4ELF_CACHE_WRITE_ERROR;
    }
    if (fclose(out) != 0) {
        free(buf);
        return P4ELF_CACHE_WRITE_ERROR;
    }
    free(buf);
    if (rewrote != NULL) {
        *rewrote = 1;
    }
    return 0;
}
