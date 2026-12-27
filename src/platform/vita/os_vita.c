/* PS Vita implementation of include/p4pc/os.h (the platform layer, compiled by VitaSDK's GCC: cmake/vita-port.cmake). The guest block is a kubridge memory block at the
 * build's fixed base (docs/platform/vita.md); coroutines are an ARM switch. The crash marker and restarting the app are not ported yet: those calls stop (unported.c). */
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL3/SDL_stdinc.h>
#include <psp2/appmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/rtc.h>
#include <pthread.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include "env_vita.h"
#include "heartbeat_vita.h"
#include "import_vita.h"
#include "kept_file_vita.h"
#include "log_vita.h"
#include "memory_vita.h"
#include "message_vita.h"
#include "p4pc/os.h"
#include "power_vita.h"
#include "sleep_clock.h"
#include "pmu_diag_vita.h"
#include "unported.h"

#define CRASH_MARKER "the crash marker"

void (*p4_os_fault_note)(uintptr_t addr);

/* The Vita has no environment: the P4PC_* switches of a development run (docs/platform/settings.md) come from env.txt beside orpheus.ini, one
 * NAME=VALUE a line. A player never has the file. SDL_getenv reads SDL's copy of the environment, taken before main, which a plain setenv does not
 * reach (P4PC_RENDER_THREAD=0 had no effect): SDL_setenv_unsafe sets both. main calls this first: the settings, the log and the video
 * policy are read before p4_os_init runs (P4PC_ASPECT=16:9 left the video policy at 4:3). Its lines reach the tty, not orpheus.log, which
 * opens later: the log's p4diag "environment:" line lists the switches. */
void p3vita_env_load(void)
{
    char line[512];
    FILE *file = fopen("ux0:data/Orpheus/Persona3FES/env.txt", "r");

    if (file == NULL) {
        return;
    }
    while (fgets(line, sizeof line, file) != NULL) {
        char *equals = strchr(line, '=');

        line[strcspn(line, "\r\n")] = '\0';
        if (equals == NULL || line[0] == '#') {
            continue;
        }
        *equals = '\0';
        SDL_setenv_unsafe(line, equals + 1, 1);
        fprintf(stderr, "p3vita: env.txt: %s=%s\n", line, equals + 1);
    }
    fclose(file);
}

/* No crash handler yet: kubridge's exception handlers would give one. */
void p4_os_init(void)
{
    p3vita_heartbeat_start(); /* first: it learns the threads the others make */
    p3vita_power_start();
    p3vita_memory_start();
    p3vita_pmu_start();
    p3vita_log_bench();
}
void p4_os_crash_build_set(const char *id) { (void)id; }
void p4_os_crash_note_set(const char *text) { (void)text; }
void p4_os_crash_detail_set(int slot, const char *text) { (void)slot; (void)text; }
int p4_os_crash_marker_open(const char *path) { (void)path; p4_vita_unported(CRASH_MARKER, __func__); }
int p4_os_crash_marker_set(const char *bytes, size_t length) { (void)bytes; (void)length; p4_vita_unported(CRASH_MARKER, __func__); }
void p4_os_crash_marker_write(void) { p4_vita_unported(CRASH_MARKER, __func__); }
void p4_os_crash_marker_close(void) { p4_vita_unported(CRASH_MARKER, __func__); }

int p4_os_restart_self(int argc, char **argv) { (void)argc; (void)argv; p4_vita_unported("restarting the app", __func__); }

int p4_os_setenv(const char *name, const char *value, int overwrite) { return SDL_setenv_unsafe(name, value, overwrite); }
void p4_os_headless_env(void) {}
void p4_os_console_attach(void) {}

static uint64_t process_time_us(void) { return sceKernelGetProcessTimeWide(); }

uint64_t p4_os_now_ns(void)
{
    static SleepClock clock = {.lock = PTHREAD_MUTEX_INITIALIZER};
    uint64_t gap;
    const uint64_t now = sleep_clock_us(&clock, process_time_us, &gap);

    if (gap != 0) {
        fprintf(stderr, "p3vita: clock: no thread ran for %llu ms (the console slept?): left out\n", (unsigned long long)(gap / 1000u));
    }
    return now * 1000u;
}
int p4_os_thread_cycles(uint64_t *cycles, uint64_t *tsc) { (void)cycles; (void)tsc; return -1; }
/* The kernel's runClocks of a thread are microseconds of CPU time (heartbeat_vita.c reads them the same way). */
int p4_os_thread_cpu_ns(uint64_t *out)
{
    SceKernelThreadInfo info = {.size = sizeof info};

    if (out == NULL || sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) {
        return -1;
    }
    *out = (uint64_t)info.runClocks * 1000u;
    return 0;
}
int p4_os_thread_cpu_resolution_ns(uint64_t *out)
{
    if (out == NULL) {
        return -1;
    }
    *out = 1000u;
    return 0;
}

int p4_os_virtual_clock(void) {
    static int v = -1;

    if (v < 0) {
        const char *e = getenv("P4PC_VIRTUAL_CLOCK");
        const char *t = getenv("P4PC_TURBO");

        v = (e != NULL && e[0] == '1') || (t != NULL && (t[0] == '1' || t[0] == '2'));
    }
    return v;
}

/* A counted thread's span ends where it gives up the core and the next one starts when it has it back (pmu_diag_vita.h): another thread may run on the
 * core in between. */
void p4_os_sleep_ns(uint64_t ns)
{
    p3vita_pmu_mark();
    sceKernelDelayThread((SceUInt)((ns + 999u) / 1000u));
    p3vita_pmu_mark();
}
void p4_os_usleep(unsigned us)
{
    p3vita_pmu_mark();
    sceKernelDelayThread(us);
    p3vita_pmu_mark();
}

/* The executable's own segments, which the loader places in one run from 0x81000000: host pointers into them have guest addresses through the image window. */
extern char __executable_start[], _end[];

/* The game's threads run as coroutines on stacks in the guest block (p4_coro_create), so the main thread's own stack only carries startup and the
 * switches: 17 KiB of it was ever written in Vita3K, shader compiles from a cold cache included. */
const SceSize sceUserMainThreadStackSize = 1024 * 1024;

/* newlib's heap, taken before main, from the same 256 MiB budget as the executable, the stacks, the guest block and the GPU's pools
 * (docs/platform/vita.md). It holds the game's state only: movie pictures live in mpeg2_dec.c's frame pool (a memblock), geometry
 * copies in gxm.c's blocks, and every block of 1 MiB and up in a memblock of its own (memory_vita.c). Measured on rooftop in Vita3K
 * (P3VITA_DIAG=memory, to the end of the fight): sbrk peak 6,476 KiB, large blocks peak 10.9 MiB. Before the large blocks moved out, the
 * packet streams' growing buffers split the heap until its top passed 17 MiB with 11-13 MiB in use. When it runs out, memory_vita.c
 * stops the game with a line (the _sbrk_r wrap). */
int _newlib_heap_size_user = 18 * 1024 * 1024;

static unsigned free_user_kib(void) {
    SceKernelFreeMemorySizeInfo info = {.size = sizeof info};
    return sceKernelGetFreeMemorySize(&info) < 0 ? 0u : (unsigned)info.size_user / 1024u;
}

/* kubridge's one call (kubridge.yml): ksceKernelAllocMemBlock for user code. It passes the options on to the kernel, whose record this is. */
typedef struct KernelBlockOptions {
    SceSize size;
    SceUInt32 unused04;
    SceUInt32 attr;
    SceUInt32 vbase;
    SceUInt32 unused10[18]; /* the physical address, the alignment and what the other attributes ask for */
} KernelBlockOptions;
_Static_assert(sizeof(KernelBlockOptions) == 0x58, "the kernel checks the record's size");
#define KERNEL_BLOCK_HAS_VBASE 0x1u
SceUID kuKernelAllocMemBlock(const char *name, SceKernelMemBlockType type, SceSize size, KernelBlockOptions *options);

/* The guest block (src/platform/guest.c): kubridge maps it at exactly `addr` (HAS_VBASE). Vita3K answers 0 when kubridge is not loaded (the import is missing), hardware a
 * negative error when the kernel refuses the block, so anything <= 0 failed. On hardware a call without the plugin would jump to address 0: import_vita.h. The guest block, newlib's heap, the executable and the stacks share the app's 256 MiB physical budget. */
int p4_os_map_fixed(uint32_t addr, size_t size, const char **why) {
    SceKernelMemBlockInfo heap = {.size = sizeof heap};
    void *probe = malloc(1);
    sceKernelGetMemBlockInfoByAddr(probe, &heap);
    free(probe);
    const unsigned before = free_user_kib();

    KernelBlockOptions opt = {.size = sizeof opt, .attr = KERNEL_BLOCK_HAS_VBASE, .vbase = addr};
    const int missing = p3vita_import_missing((const uint32_t *)(uintptr_t)kuKernelAllocMemBlock);
    const SceUID block = missing ? -1 : kuKernelAllocMemBlock("p3vita guest", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, size, &opt);
    fprintf(stderr, "p3vita: memory: executable 0x%08x-0x%08x, newlib heap 0x%08x-0x%08x (%u MiB), free user RW %u KiB\n", (unsigned)(uintptr_t)__executable_start,
            (unsigned)(uintptr_t)_end, (unsigned)(uintptr_t)heap.mappedBase, (unsigned)((uintptr_t)heap.mappedBase + heap.mappedSize), (unsigned)(heap.mappedSize >> 20), before);
    if (block <= 0) {
        fprintf(stderr, "p3vita: kuKernelAllocMemBlock at 0x%08x: 0x%08x (is kubridge.skprx under *KERNEL in config.txt? another base: -DP4_GUEST_FIXED_BASE=0xA0000000)\n",
                (unsigned)addr, (unsigned)block);
        *why = "kubridge could not map the guest block at the fixed base";
        if (block == 0 || block == -1) { /* no kubridge is loaded: Vita3K's call answers 0 */
            p3vita_message("The kubridge plugin is not running. The game can't start without it.\n\nThe file goes here:\nux0:tai/kubridge.skprx\n\nAdd this line under *KERNEL in "
                           "ux0:tai/config.txt (or ur0:tai/config.txt, if that is the one your Vita uses), then restart the console:\nux0:tai/kubridge.skprx");
        }
        return -1;
    }
    fprintf(stderr, "p3vita: memory: guest block 0x%08x-0x%08x (%u MiB) through kubridge, free user RW %u KiB\n", (unsigned)addr, (unsigned)(addr + size),
            (unsigned)(size >> 20), free_user_kib());
    memset((void *)(uintptr_t)addr, 0, size);
    return 0;
}

void *p4_os_map_anywhere(size_t size) {
    void *m = memalign(4096, size);
    if (m) memset(m, 0, size);
    return m;
}

/* Only the guest block of the 64-bit hosts is reserved this way; the fixed base maps it (p4_os_map_fixed). */
void *p4_os_reserve_anywhere(size_t reserve, size_t commit) { (void)reserve; (void)commit; return NULL; }
void *p4_os_reserve_aligned(size_t reserve, size_t commit, size_t align) { (void)reserve; (void)commit; (void)align; return NULL; }

int p4_os_image_range(uintptr_t *lo, uintptr_t *hi) {
    *lo = (uintptr_t)__executable_start;
    *hi = (uintptr_t)_end;
    return 0;
}

/* No guard pages: kubridge v0.1 has no call that protects user pages. */
int p4_os_protect_pages(void *addr, size_t size, int access) { (void)addr; (void)size; (void)access; return -1; }

/* newlib's file offsets are 32-bit (off_t is long) and the disc image is 4.6 GB. The streams p4_os_fopen_rb opens (the disc, and the files the diagnostics size) read
 * through sceIo, whose offsets are 64-bit: p4_os_pread and p4_os_file_identity find them in this list. Only their stdio position stays below 2 GiB. */
typedef struct SceStream {
    P3VitaKeptFile *file;
    SceOff pos;
    FILE *stream;
    struct SceStream *next;
} SceStream;

static SceStream *sce_streams;
static pthread_mutex_t sce_streams_lock = PTHREAD_MUTEX_INITIALIZER;

/* A read of the game's disc that keeps failing ends the game: most of its readers never look at the result (the PS2's disc drive had no such failure), so
 * the game would go on with stale bytes. Any other file's reader handles the failure. */
static int sce_stream_pread(const SceStream *s, void *out, SceSize size, SceOff offset) {
    const int got = p3vita_kept_file_pread(s->file, out, size, offset);
    const char *disc = getenv("P4PC_ISO");
    if (got < 0 && disc != NULL && strcmp(disc, s->file->path) == 0) {
        char text[1200];
        snprintf(text, sizeof text, "The game's disc image can't be read any more (error 0x%08x).\n\nThe file: %s\n\nCheck that the memory card is in place and that the file is still "
                 "there, then start the game again. Progress since your last save is lost.", (unsigned)got, disc);
        p3vita_message(text);
        sceKernelExitProcess(1);
    }
    return got;
}

static int sce_stream_read(void *cookie, char *buf, _READ_WRITE_BUFSIZE_TYPE n) {
    SceStream *s = cookie;
    const int got = sce_stream_pread(s, buf, (SceSize)n, s->pos);
    if (got < 0) { errno = EIO; return -1; }
    s->pos += got;
    return got;
}

static fpos_t sce_stream_seek(void *cookie, fpos_t offset, int whence) {
    SceStream *s = cookie;
    SceIoStat st = {0};
    if (whence == SEEK_END && p3vita_kept_file_stat(s->file, &st) < 0) { errno = EIO; return -1; }
    const SceOff base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? s->pos : st.st_size;
    const SceOff to = base + offset;
    if (to < 0) { errno = EINVAL; return -1; }
    if (to > LONG_MAX) { errno = EOVERFLOW; return -1; }
    s->pos = to;
    return (fpos_t)to;
}

static int sce_stream_close(void *cookie) {
    SceStream *s = cookie;
    pthread_mutex_lock(&sce_streams_lock);
    for (SceStream **at = &sce_streams; *at != NULL; at = &(*at)->next) {
        if (*at == s) { *at = s->next; break; }
    }
    pthread_mutex_unlock(&sce_streams_lock);
    const int bad = p3vita_kept_file_close(s->file) < 0;
    free(s);
    return bad ? -1 : 0;
}

static SceStream *sce_stream_of(FILE *stream) {
    pthread_mutex_lock(&sce_streams_lock);
    SceStream *s = sce_streams;
    while (s != NULL && s->stream != stream) s = s->next;
    pthread_mutex_unlock(&sce_streams_lock);
    return s;
}

FILE *p4_os_fopen_rb(const char *path) {
    SceStream *s = calloc(1, sizeof *s);
    if (s == NULL) return NULL;
    s->file = p3vita_kept_file_open(path);
    if (s->file == NULL) {
        free(s);
        errno = ENOENT;
        return NULL;
    }
    s->stream = funopen(s, sce_stream_read, NULL, sce_stream_seek, sce_stream_close);
    if (s->stream == NULL) {
        p3vita_kept_file_close(s->file);
        free(s);
        return NULL;
    }
    pthread_mutex_lock(&sce_streams_lock);
    s->next = sce_streams;
    sce_streams = s;
    pthread_mutex_unlock(&sce_streams_lock);
    return s->stream;
}

/* The host file system: newlib maps the POSIX calls onto sceIo, so they take ux0: paths as they are (os_posix.c's, less what the Vita has no use for). */
int p4_os_is_dir_nofollow(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int p4_os_is_file_nofollow(const char *path) {
    struct stat st;
    return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int p4_os_file_identity(FILE *stream, P4OSFileIdentity *out) {
    if (!stream || !out) return -1;
    const SceStream *s = sce_stream_of(stream);
    if (s != NULL) {
        SceIoStat st;
        if (p3vita_kept_file_stat(s->file, &st) < 0 || !SCE_S_ISREG(st.st_mode) || st.st_size < 0) return -1;
        const SceDateTime *m = &st.st_mtime;
        *out = (P4OSFileIdentity){0};
        out->size = (uint64_t)st.st_size;
        out->tokens[2] = (uint64_t)m->year << 40 | (uint64_t)m->month << 32 | (uint64_t)m->day << 24 | (uint64_t)m->hour << 16 | (uint64_t)m->minute << 8 | m->second;
        out->tokens[3] = m->microsecond;
        return 0;
    }
    struct stat st;
    if (fstat(fileno(stream), &st) || !S_ISREG(st.st_mode) || st.st_size < 0) return -1;
    *out = (P4OSFileIdentity){0};
    out->size = (uint64_t)st.st_size;
    out->tokens[0] = (uint64_t)st.st_dev;
    out->tokens[1] = (uint64_t)st.st_ino;
    out->tokens[2] = (uint64_t)st.st_mtime;
    out->tokens[4] = (uint64_t)st.st_ctime;
    return 0;
}

int p4_os_extended_path(char *path, size_t capacity) { (void)path; (void)capacity; return 0; }

int p4_os_resolved_path(const char *path, char *out, size_t capacity) {
    if (!path || !out || !capacity) { errno = EINVAL; return -1; }
    char resolved[PATH_MAX];
    if (!realpath(path, resolved)) return -1;
    size_t length = strlen(resolved);
    if (length >= capacity) { errno = ENAMETOOLONG; return -1; }
    memcpy(out, resolved, length + 1);
    return 0;
}

int p4_os_mkdir(const char *path) { return mkdir(path, 0777); }
FILE *p4_os_fopen_utf8(const char *path, const char *mode) { return fopen(path, mode); }
int p4_os_mkdir_utf8(const char *path) { if (!path) { errno = EINVAL; return -1; } return mkdir(path, 0777); }
int p4_os_remove_utf8(const char *path) { return remove(path); }
int p4_os_list_dir_utf8(const char *path, void (*visit)(const char *name, void *user), void *user) {
    if (!path || !visit) { errno = EINVAL; return -1; }
    return p4_os_list_dir(path, visit, user);
}

/* One app runs at a time on the Vita, so no other process can hold a folder: the lock only checks that the folder is there. */
int p4_os_directory_lock(const char *path, uintptr_t token[2]) {
    if (!path || !token || token[0] || token[1]) { errno = EINVAL; return -1; }
    if (!p4_os_is_dir_nofollow(path)) { errno = ENOENT; return -1; }
    token[0] = 1;
    return 0;
}
void p4_os_directory_unlock(uintptr_t token[2]) { if (token) token[0] = token[1] = 0; }

int p4_os_rmdir(const char *path) { return rmdir(path); }
int p4_os_rename(const char *from, const char *to) { return rename(from, to); }
int p4_os_replace_file(const char *from, const char *to) { return rename(from, to); }
/* The device part of a path, "ux0:", as the calls about a whole device want it. */
static int path_device(const char *path, char out[16]) {
    const char *colon = strchr(path, ':');
    if (colon == NULL || colon - path > 14) { errno = EINVAL; return -1; }
    memcpy(out, path, (size_t)(colon - path) + 1);
    out[colon - path + 1] = '\0';
    return 0;
}

/* newlib's rename removes `to` first: a cut in between leaves only `from`. Once it is done the new file is in place, so a failing flush of the device is
 * a line in the log and no failed replace: the caller would report a file as lost that is there. */
int p4_os_replace_file_durable(const char *from, const char *to) {
    char device[16];
    if (path_device(to, device) != 0 || rename(from, to) != 0) return -1;
    const int synced = sceIoSync(device, 0);
    if (synced < 0) fprintf(stderr, "p3vita: sceIoSync(%s): 0x%08x\n", device, (unsigned)synced);
    return 0;
}

int p4_os_free_bytes(const char *path, uint64_t *out) {
    char device[16];
    uint64_t total;
    return path_device(path, device) == 0 && sceAppMgrGetDevInfo(device, &total, out) >= 0 ? 0 : -1;
}

int p4_os_list_dir(const char *path, void (*visit)(const char *name, void *user), void *user) {
    DIR *directory = opendir(path);
    if (directory == NULL) return -1;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(directory);
        if (entry != NULL) {
            visit(entry->d_name, user);
            continue;
        }
        int error = errno;
        closedir(directory);
        if (error != 0) {
            errno = error;
            return -1;
        }
        return 0;
    }
}

static P4OSEntryFacts facts_of(const SceIoStat *st) {
    time_t modified = 0, created = 0;
    sceRtcGetTime_t(&st->st_mtime, &modified);
    sceRtcGetTime_t(&st->st_ctime, &created);
    return (P4OSEntryFacts){.size = (uint64_t)st->st_size, .mtime = modified, .ctime = created,
                            .is_dir = SCE_S_ISDIR(st->st_mode) != 0, .is_file = SCE_S_ISREG(st->st_mode) != 0};
}

int p4_os_entry_facts(const char *path, P4OSEntryFacts *out) {
    SceIoStat st = {0};
    if (!path || !out) { errno = EINVAL; return -1; }
    if (sceIoGetstat(path, &st) < 0) { errno = ENOENT; return -1; }
    *out = facts_of(&st);
    return 0;
}

/* The facts come with the listing, so no entry is looked up by its name. */
int p4_os_list_dir_facts(const char *path, void (*visit)(const char *name, const P4OSEntryFacts *facts, void *user), void *user) {
    if (!path || !visit) { errno = EINVAL; return -1; }
    const SceUID directory = sceIoDopen(path);
    if (directory < 0) { errno = ENOENT; return -1; }
    SceIoDirent entry;
    int got;
    while (memset(&entry, 0, sizeof entry), (got = sceIoDread(directory, &entry)) > 0) {
        if (!strcmp(entry.d_name, ".") || !strcmp(entry.d_name, "..")) continue;
        const P4OSEntryFacts facts = facts_of(&entry.d_stat);
        visit(entry.d_name, &facts, user);
    }
    sceIoDclose(directory);
    if (got < 0) { errno = EIO; return -1; }
    return 0;
}

int p4_os_pread(FILE *stream, void *dst, size_t n, long long offset) {
    unsigned char *out = dst;
    const SceStream *s = stream != NULL ? sce_stream_of(stream) : NULL;
    if (s != NULL) {
        while (n != 0) {
            const int got = sce_stream_pread(s, out, n, offset);
            if (got <= 0) { errno = EIO; return -1; }
            out += got; n -= (size_t)got; offset += got;
        }
        return 0;
    }
    const int fd = stream != NULL ? fileno(stream) : -1;
    if (fd < 0) return -2;
    while (n != 0) {
        const ssize_t got = pread(fd, out, n, (off_t)offset);
        if (got < 0) {
            if (errno == 0) errno = EIO;
            return -1;
        }
        if (got == 0) { errno = EIO; return -1; }
        out += got; n -= (size_t)got; offset += got;
    }
    return 0;
}

int p4_os_sync_file(FILE *stream) { return fflush(stream) || fsync(fileno(stream)) ? -1 : 0; }


/* No sampling profiler and no module list yet. */
int p4_os_profile_start(int hz, void (*cb)(uintptr_t pc, uintptr_t sp, uintptr_t fp, uintptr_t stack_end)) { (void)hz; (void)cb; return -1; }
int p4_os_code_readable(uintptr_t addr) { (void)addr; return 0; }
void p4_os_list_modules(void (*cb)(uintptr_t base, uintptr_t size, const char *name)) { (void)cb; }
