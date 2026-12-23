/* Host test of src/platform/memcard/kept_save.c: a save over an old one is cut at every step it takes on the card (every open, write, flush, close, rename and
 * removal) and at every byte of its last write, and meets a full card, a failing flush and a failing close at the same places. After each, and the recovery of the
 * next start, the old or the new save must be there whole. The linker's --wrap (run.sh) brings the file calls here; the renames are the Vita's: the target goes
 * first, then the rename. A file cut before its flush loses its bytes, whatever name it has by then. */
#include <errno.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kept_save.h"
#include "p4pc/os.h"

#define DATA_BYTES 9000
#define STEPS_MAX 200

enum Trouble { NONE, CUT, FULL, FAILS };

FILE *__real_fopen(const char *path, const char *mode);
size_t __real_fwrite(const void *data, size_t size, size_t count, FILE *file);
int __real_fclose(FILE *file);
int __real_remove(const char *path);

static char card[256], slot[300], paths[2][400];
static unsigned char old_bytes[2][DATA_BYTES], new_bytes[2][DATA_BYTES], buffer[2 * DATA_BYTES];
static const size_t old_sizes[2] = {DATA_BYTES, 700}, new_sizes[2] = {DATA_BYTES, 1400};

static jmp_buf cut;
static enum Trouble trouble;
static int trouble_step, step, cuts_before;
static size_t trouble_bytes;
static FILE *open_file, *reading;
static char dirty[500]; /* the file whose bytes are not on the card yet */
static size_t last_write;
static int last_write_step;

_Noreturn static void fail(const char *what)
{
    fprintf(stderr, "kept_save_test: %s (trouble %d at step %d, byte %zu)\n", what, trouble, trouble_step, trouble_bytes);
    exit(1);
}

static void lose_power(void)
{
    if (open_file != NULL) __real_fclose(open_file);
    if (reading != NULL) __real_fclose(reading);
    open_file = reading = NULL;
    if (dirty[0] != '\0' && truncate(dirty, 0) != 0 && errno != ENOENT) fail("truncate");
    dirty[0] = '\0';
    longjmp(cut, 1);
}

/* 1 when this step is the one that fails. */
static int reach(void)
{
    if (trouble == NONE || step++ != trouble_step) return 0;
    if (trouble == CUT) lose_power();
    errno = trouble == FULL ? ENOSPC : EIO;
    return 1;
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (mode[0] == 'r') return reading = __real_fopen(path, mode);
    if (reach()) return NULL;
    snprintf(dirty, sizeof dirty, "%s", path);
    return open_file = __real_fopen(path, mode);
}

size_t __wrap_fwrite(const void *data, size_t size, size_t count, FILE *file)
{
    last_write = size * count;
    last_write_step = step;
    if (trouble != NONE && step == trouble_step && trouble_bytes <= last_write) {
        __real_fwrite(data, 1, trouble_bytes, file);
        fflush(file);
        if (trouble == FULL && trouble_bytes % 2 != 0) {
            step++;
            errno = 0; /* a short write that gives no reason */
            return trouble_bytes;
        }
        reach();
        return trouble_bytes;
    }
    return reach() ? 0 : __real_fwrite(data, size, count, file);
}

int __wrap_fclose(FILE *file)
{
    if (file == reading) {
        reading = NULL;
        return __real_fclose(file);
    }
    const int bad = reach();
    open_file = NULL;
    return __real_fclose(file) != 0 || bad ? -1 : 0;
}

int __wrap_remove(const char *path)
{
    if (access(path, F_OK) != 0) return -1;
    return reach() ? -1 : __real_remove(path);
}

int p4_os_sync_file(FILE *file)
{
    if (reach()) return -1;
    dirty[0] = '\0';
    return fflush(file);
}

int p4_os_rename(const char *from, const char *to)
{
    if (__wrap_remove(to) != 0 && errno != ENOENT) return -1;
    if (reach()) return -1;
    if (strcmp(dirty, from) == 0) snprintf(dirty, sizeof dirty, "%s", to);
    return rename(from, to);
}

int p4_os_replace_file_durable(const char *from, const char *to) { return p4_os_rename(from, to) != 0 || reach() ? -1 : 0; }
int p4_os_extended_path(char *path, size_t capacity) { (void)path; (void)capacity; return 0; }

int p4_os_is_dir_nofollow(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* The names first: the visitor may be cut, and changes the folder. */
int p4_os_list_dir(const char *path, void (*visit)(const char *name, void *user), void *user)
{
    static char names[2][16][256];
    int count = 0;
    DIR *directory = opendir(path);
    if (directory == NULL) return -1;
    const int level = strcmp(path, card) != 0;
    for (struct dirent *entry; (entry = readdir(directory)) != NULL && count < 16;) snprintf(names[level][count++], 256, "%s", entry->d_name);
    closedir(directory);
    for (int i = 0; i < count; i++) visit(names[level][i], user);
    return 0;
}

static void put(const char *path, const void *bytes, size_t size)
{
    FILE *file = __real_fopen(path, "wb");
    if (file == NULL || __real_fwrite(bytes, 1, size, file) != size || __real_fclose(file) != 0) fail("cannot prepare the card");
}

static int holds(const char *path, const void *bytes, size_t size)
{
    FILE *file = __real_fopen(path, "rb");
    if (file == NULL) return 0;
    const size_t got = fread(buffer, 1, sizeof buffer, file);
    __real_fclose(file);
    return got == size && memcmp(buffer, bytes, size) == 0;
}

static void clean(void)
{
    char path[600];
    for (int i = 0; i < 2; i++) {
        unlink(paths[i]);
        snprintf(path, sizeof path, "%s.part", paths[i]);
        unlink(path);
        snprintf(path, sizeof path, "%s.new", paths[i]);
        unlink(path);
    }
}

static int leftovers(void)
{
    char path[600];
    int count = 0;
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof path, "%s.part", paths[i]);
        count += access(path, F_OK) == 0;
        snprintf(path, sizeof path, "%s.new", paths[i]);
        count += access(path, F_OK) == 0;
    }
    return count;
}

/* The game's order: the data, then the next file, stopping at the first error. */
static int save(void)
{
    for (int i = 0; i < 2; i++) {
        const int error = p4_kept_save_write(paths[i], new_bytes[i], 0, (uint32_t)new_sizes[i]);
        if (error != 0) return error;
    }
    return 0;
}

static void arm(enum Trouble kind, int at, size_t bytes) { trouble = kind; trouble_step = at; trouble_bytes = bytes; step = 0; }

static void check_whole(int had_old)
{
    for (int i = 0; i < 2; i++) {
        const int is_old = had_old ? holds(paths[i], old_bytes[i], old_sizes[i]) : access(paths[i], F_OK) != 0;
        if (!is_old && !holds(paths[i], new_bytes[i], new_sizes[i])) fail("neither the old nor the new save is whole");
    }
}

static void prepare(int had_old)
{
    clean();
    for (int i = 0; i < 2 && had_old; i++) put(paths[i], old_bytes[i], old_sizes[i]);
}

/* A save cut at (at, bytes): 1, or 0 when it ended before. */
static int save_cut(int had_old, int at, size_t bytes)
{
    prepare(had_old);
    arm(CUT, at, bytes);
    if (setjmp(cut) != 0) return 1;
    if (save() != 0) fail("a save without an error failed");
    return 0;
}

static void recover_cut(int at)
{
    arm(CUT, at, 0);
    if (setjmp(cut) == 0) p4_kept_save_recover(card);
}

/* The bytes of the write that is step `at` of a save, or -1 when that step is something else. */
static long write_size(int had_old, int at)
{
    last_write_step = -1;
    save_cut(had_old, at, SIZE_MAX);
    return last_write_step == at ? (long)last_write : -1;
}

/* A cut at (at, bytes), then a next start that is itself cut at `again` (-1: not), then one that is not. 1 when the save got that far. */
static int cut_case(int had_old, int at, size_t bytes, int again)
{
    const int was_cut = save_cut(had_old, at, bytes);
    if (again >= 0) recover_cut(again);
    arm(NONE, 0, 0);
    if (p4_kept_save_recover(card) != 0) fail("the recovery failed");
    if (leftovers() != 0) fail("a leftover stays after the recovery");
    check_whole(had_old);
    if (!was_cut && !holds(paths[1], new_bytes[1], new_sizes[1])) fail("the finished save is not there");
    cuts_before += was_cut;
    return was_cut;
}

static int error_case(enum Trouble kind, int at, size_t bytes)
{
    prepare(1);
    arm(kind, at, bytes);
    const int error = save();
    const int reached = step > at;
    arm(NONE, 0, 0);
    if (reached && error == 0) fail("the game is told a failed save worked");
    if (reached && kind == FULL && error != ENOSPC) fail("a full card is not reported as one");
    if (p4_kept_save_recover(card) != 0 || leftovers() != 0) fail("a leftover stays after an error");
    check_whole(1);
    /* and with room again the save works */
    if (save() != 0 || !holds(paths[0], new_bytes[0], new_sizes[0]) || !holds(paths[1], new_bytes[1], new_sizes[1])) fail("the save after an error failed");
    return reached;
}

int main(void)
{
    const char *base = getenv("KEPT_SAVE_CARD");
    int steps = 0;

    snprintf(card, sizeof card, "%s/card.XXXXXX", base != NULL ? base : "/tmp");
    if (mkdtemp(card) == NULL) fail("mkdtemp");
    snprintf(slot, sizeof slot, "%s/BASLUS-21621Save0", card);
    mkdir(slot, 0777);
    snprintf(paths[0], sizeof paths[0], "%s/BASLUS-21621Save0", slot);
    snprintf(paths[1], sizeof paths[1], "%s/icon.ico", slot);
    for (int i = 0; i < DATA_BYTES; i++) {
        for (int f = 0; f < 2; f++) {
            old_bytes[f][i] = (unsigned char)(i * 7 + f);
            new_bytes[f][i] = (unsigned char)(i * 7 + f + 100);
        }
    }

    for (int had_old = 0; had_old < 2; had_old++) {
        for (int again = -1; again < 5; again++) {
            for (steps = 0; cut_case(had_old, steps, 0, again); steps++) if (steps > STEPS_MAX) fail("the save never ends");
        }
        /* every byte of the write of each file */
        for (int at = 0; at < steps; at++) {
            const long bytes = write_size(had_old, at);
            for (long b = 0; b <= bytes; b++) cut_case(had_old, at, (size_t)b, -1);
        }
    }
    for (int at = 0; error_case(FAILS, at, SIZE_MAX); at++) if (at > STEPS_MAX) fail("the save never ends");

    /* a full card: every open, write, flush and close of both files (a rename needs no room) */
    int full = 0;
    for (int at = 0; at < steps; at++) {
        const long bytes = write_size(1, at);
        if (bytes < 0) continue;
        error_case(FULL, at - 1, SIZE_MAX);
        error_case(FULL, at + 1, SIZE_MAX);
        error_case(FULL, at + 2, SIZE_MAX);
        for (long b = 0; b < bytes; b += 97) error_case(FULL, at, (size_t)b);
        full++;
    }
    if (full != 2) fail("the two writes of a save were not found");

    /* an update in place keeps the bytes around it, and a shorter write the old tail, as the memory card's own write does */
    prepare(1);
    memcpy(buffer + DATA_BYTES, old_bytes[0], DATA_BYTES);
    memcpy(buffer + DATA_BYTES + 5000, new_bytes[0], 100);
    memcpy(buffer + DATA_BYTES, new_bytes[0], 10);
    static unsigned char expected[DATA_BYTES];
    memcpy(expected, buffer + DATA_BYTES, DATA_BYTES);
    if (p4_kept_save_write(paths[0], new_bytes[0], 5000, 100) != 0 || p4_kept_save_write(paths[0], new_bytes[0], 0, 10) != 0 ||
        !holds(paths[0], expected, DATA_BYTES)) fail("an update in place changed other bytes");

    clean();
    rmdir(slot);
    rmdir(card);
    printf("kept_save_test: %d steps in a save, %d cuts: the old or the new save is always whole\n", steps, cuts_before);
    return 0;
}
