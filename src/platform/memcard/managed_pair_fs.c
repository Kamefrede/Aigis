/* The native durable primitives of the managed pair (managed_pair.h MprFs), over include/p4pc/os.h and hostpath.h.
 *
 * Durability per OS (REVIEW §7.1 item 3 "adapt and prove durable primitives per OS"):
 *   file bytes      p4_os_sync_file (fsync / FlushFileBuffers)
 *   folder entries  POSIX (Linux, Android): fsync of the folder; Windows: NTFS journals its metadata and the one switch that decides
 *                   anything (`current`, `journal`) goes through p4_os_replace_file_durable (MoveFileEx MOVEFILE_WRITE_THROUGH)
 *   the switch      p4_os_replace_file_durable: rename over the old file, then the folder flushed (POSIX) / write-through (Windows)
 * Nothing here deletes a folder that is not empty or follows a link. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "managed_pair.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

static int n_kind(void *self, const char *path)
{
    P4HostStat st;
    (void)self;
    if (p4_os_is_dir_nofollow(path)) return MPR_DIR;
    if (p4_os_is_file_nofollow(path)) return MPR_FILE;
    if (p4_host_stat(path, &st) != 0) return errno == ENOENT || errno == ENOTDIR ? MPR_ABSENT : -1;
    return -1;                                   /* a link, a device or something else: never ours */
}
static int n_mkdir(void *self, const char *path) { (void)self; return p4_os_mkdir(path); }
static int n_create(void *self, const char *path)
{
    FILE *f;
    (void)self;
    f = p4_host_fopen(path, "wbx");
    if (!f) return -1;
    return fclose(f) ? -1 : 0;
}
static int n_write_at(void *self, const char *path, uint64_t off, const void *p, size_t n)
{
    FILE *f;
    int bad;
    (void)self;
    if (!p4_os_is_file_nofollow(path)) { errno = ENOENT; return -1; }
    f = p4_host_fopen(path, "r+b");
    if (!f) return -1;
    bad = fseek(f, (long)off, SEEK_SET) != 0 || (n && fwrite(p, 1, n, f) != n);
    if (fflush(f)) bad = 1;
    if (fclose(f)) bad = 1;
    if (bad && !errno) errno = EIO;
    return bad ? -1 : 0;
}
static int n_read(void *self, const char *path, void *buf, size_t cap, size_t *n)
{
    FILE *f;
    size_t got;
    int c, bad;
    (void)self;
    *n = 0;
    if (!p4_os_is_file_nofollow(path)) { errno = ENOENT; return -1; }
    f = p4_os_fopen_rb(path);
    if (!f) return -1;
    got = fread(buf, 1, cap, f);
    c = fgetc(f);
    bad = ferror(f) || c != EOF;
    if (fclose(f)) bad = 1;
    if (c != EOF) errno = EFBIG;
    if (bad) { if (!errno) errno = EIO; return -1; }
    *n = got;
    return 0;
}
static int n_sync_file(void *self, const char *path)
{
    FILE *f;
    int bad;
    (void)self;
    if (!p4_os_is_file_nofollow(path)) { errno = ENOENT; return -1; }
    f = p4_host_fopen(path, "r+b");
    if (!f) return -1;
    bad = p4_os_sync_file(f) != 0;
    if (fclose(f)) bad = 1;
    return bad ? -1 : 0;
}
static int n_sync_dir(void *self, const char *path)
{
    (void)self;
#ifdef _WIN32
    (void)path;
    return 0;
#else
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW), r;
    if (fd < 0) return -1;
    r = fsync(fd);
    if (r && (errno == EINVAL || errno == EROFS)) r = 0;     /* a file system without folder sync */
    close(fd);
    return r ? -1 : 0;
#endif
}
static int n_replace(void *self, const char *from, const char *to) { (void)self; return p4_os_replace_file_durable(from, to); }
static int n_remove(void *self, const char *path)
{
    (void)self;
    if (!p4_os_is_file_nofollow(path)) { errno = ENOENT; return -1; }
    return p4_host_remove(path);
}
static int n_rmdir(void *self, const char *path) { (void)self; return p4_os_rmdir(path); }
static int n_list(void *self, const char *path, void (*visit)(const char *, void *), void *user) { (void)self; return p4_os_list_dir(path, visit, user); }
static int n_lock(void *self, const char *path, uintptr_t token[2]) { (void)self; return p4_os_directory_lock(path, token); }
static void n_unlock(void *self, uintptr_t token[2]) { (void)self; p4_os_directory_unlock(token); }

static const MprFs kNative = {NULL, n_kind, n_mkdir, n_create, n_write_at, n_read, n_sync_file, n_sync_dir, n_replace, n_remove, n_rmdir, n_list, n_lock, n_unlock};
const MprFs *mpr_fs_native(void) { return &kNative; }
