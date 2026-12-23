/* Compiled shaders kept on the memory card (gxm.c compile), with no GXM so a host test reaches them (tools/p3/tests/gxm_shadercache_test.c). A
 * file is the program and the hash of its bytes: one cut short by a full card, a flat battery or a game closed while it was written is
 * compiled again, where the renderer would stop on it at every start. */
#ifndef P3_GXM_SHADERCACHE_H
#define P3_GXM_SHADERCACHE_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static inline uint32_t gxm_cache_hash(const void *data, size_t size)
{
    const uint8_t *at = data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < size; i++) h = (h ^ at[i]) * 16777619u;
    return h;
}

/* The file's program, its size in *size, or NULL when it is missing or not whole. */
static inline void *gxm_cache_read(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    uint32_t hash;
    long whole = -1;
    if (fseek(f, 0, SEEK_END) == 0) whole = ftell(f);
    uint8_t *data = whole > (long)sizeof hash && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)whole) : NULL;
    const int read = data != NULL && fread(data, 1, (size_t)whole, f) == (size_t)whole;
    fclose(f);
    if (read) {
        *size = (size_t)whole - sizeof hash;
        memcpy(&hash, data + *size, sizeof hash);
        if (hash == gxm_cache_hash(data, *size)) return data;
    }
    free(data);
    return NULL;
}

/* 1 when the file now holds the program. It is written under another name first, so what was there stays until the new one is whole. */
static inline int gxm_cache_write(const char *path, const void *data, size_t size)
{
    char part[192];
    if ((size_t)snprintf(part, sizeof part, "%s.part", path) >= sizeof part) return 0;
    FILE *f = fopen(part, "wb");
    if (f == NULL) return 0;
    const uint32_t hash = gxm_cache_hash(data, size);
    int written = fwrite(data, 1, size, f) == size && fwrite(&hash, 1, sizeof hash, f) == sizeof hash && fflush(f) == 0 && fsync(fileno(f)) == 0;
    written = fclose(f) == 0 && written;
    if (written && rename(part, path) == 0) return 1;
    remove(part);
    return 0;
}

#endif
