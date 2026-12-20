#ifndef P4PC_PLATFORM_FILES_ISO9660_H
#define P4PC_PLATFORM_FILES_ISO9660_H

#include <stdio.h>

/* Called once per file of an ISO 9660 volume. `path` is upper-case, '/'-separated,
 * relative to the volume root, without the ";1" version suffix. `offset` is the
 * absolute byte offset of the file data in the file that was walked. */
typedef void (*iso_visit_fn)(void *ctx, const char *path, long long offset, long long size);

/* Walks the ISO 9660 volume that starts at byte `base` of `fp`. Returns 0, or -1 if
 * there is no ISO 9660 primary volume descriptor there or a directory cannot be read. */
int iso_walk(FILE *fp, long long base, iso_visit_fn visit, void *ctx);
/* iso_walk, but only the files of the root directory are visited (no subdirectory is read): `path` is the bare name. -1 also for a root directory over 16 MB. */
int iso_walk_root(FILE *fp, long long base, iso_visit_fn visit, void *ctx);

/* What the primary volume descriptor says about the volume (the disc check, disc_check.h). */
typedef struct {
    long long volume_bytes; /* volume space size (blocks) times the block size: how long the image should be */
    unsigned block_size;
} IsoVolumeInfo;
/* Reads the descriptor at `base`. Returns 0 with `info` set, or -1 when there is no ISO 9660 primary volume descriptor there or its block size is not 2048. */
int iso_volume_info(FILE *fp, long long base, IsoVolumeInfo *info);
/* Reads exactly n bytes at offset: interrupted and partial transfers continue. Returns 0, or -1
 * (errno set) on an I/O error or an end of file inside the requested range. Every disc and
 * container read goes through it, so a short host transfer never looks like the end of a file. */
int iso_read_at(FILE *fp, long long offset, void *dst, size_t n);
/* Installs the positioned read iso_read_at uses (p4_os_pread: 0, -1 with errno, or -2 for a stream it cannot read through, which then goes through fseeko and
 * fread as before). A hook, not a call, because several unit tests link this file without the OS layer. */
void iso_set_pread(int (*pread_fn)(FILE *, void *, size_t, long long));
/* The calls of iso_read_at and the bytes they asked for, on every thread, since the start (diagnostics: p4diag's hitch waits). */
void iso_read_counters(unsigned long long *reads, unsigned long long *bytes);

#endif
