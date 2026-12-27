/* Host test of a whole save and load: the game's own steps (H_Memcard_StepSave, StepLoad, StepSlotScan, StepBootAreaCheck and datVerifySaveImage, taken from the
 * decomp by run.sh) on the port's card (ps2_memcard.c, kept_save.c, save_transaction.c), on a card that fails at the n-th operation, for each n:
 *   CUT       the console loses power or the game is closed; then a new start
 *   FULL      no space left, from that operation on
 *   READONLY  the card takes no change, from that operation on
 *   WAKE      the console slept: that operation and the next ones fail, then the card is back, and the game goes on without a new start
 * After each, the slot loads whole, as the old or the new save, and the other slot is untouched. A step that never answers counts as a hang.
 * The renames are the Vita's: the target goes first, then the rename. The saves are made here. */
#include <dirent.h>
#include <errno.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "p4pc/os.h"

#define SAVE_BYTES 36182
#define BUFFER_BYTES 0x20000 /* McSaveBuffer.storage, mc.c */
#define GUARD_BYTES 0x40000
#define STEPS_LIMIT 2000
#define WAKE_LENGTHS 12

/* The game's side. */
enum { DONE = 100, OVERWRITE = 1, NO_CARD = -5, IO_ERROR = -3, NO_SPACE = -6, NOT_FOUND = -8, HANG = -1000 };
void H_Memcard_Init(void);
void H_Memcard_BeginSave(int slot, void *image, int size);
int H_Memcard_StepSave(void);
void H_Memcard_SetSeqMode9(void);
void H_Memcard_BeginLoad(int slot, void *image, int *size);
int H_Memcard_StepLoad(void);
void H_Memcard_BeginSlotScan(unsigned *table);
int H_Memcard_StepSlotScan(void);
void H_Memcard_Reset(void);
int H_Memcard_StepBootAreaCheck(void);
_Bool datVerifySaveImage(unsigned type, const void *stream, int size);
int func_005130e8(int flag);
int func_00513368(void *params, void *extra);
int func_00514900(int *kind, int *result);

int gMcOtherGameSaveMode, gMcAllowBootCheckShortcuts;
static int scenario;
int datGetScenarioMode(void) { return scenario; }
int datGetFlag(int flag) { (void)flag; return 0; }
void sceDbcInit(void) {}
int sceMc2Init(int mode) { return func_005130e8(mode); }
int sceMc2CreateSocket(void *params, void *extra) { return func_00513368(params, extra); }
void *test_alloc(unsigned size, unsigned hint) { (void)hint; return calloc(1, size); }
void test_free(void *memory) { free(memory); }
unsigned char gMemcardIconSys[1024];
static unsigned char icon[2000];
void *H_Cdvd_CacheFindFile(const char *name, unsigned *size) { (void)name; *size = sizeof icon; return icon; }
int quiet_printf(const char *format, ...) { (void)format; return 0; }

/* The card. */
enum Trouble { NONE, CUT, FULL, READONLY, WAKE };
static const char *const trouble_names[] = {"none", "cut", "full", "read-only", "wake"};
static enum Trouble trouble;
static int trouble_step, trouble_length, step;
static jmp_buf cut;
static char root[256], card[300], dirty[600];
static FILE *writing;
static const char *doing = "";

FILE *__real_fopen(const char *path, const char *mode);
size_t __real_fwrite(const void *data, size_t size, size_t count, FILE *file);
size_t __real_fread(void *data, size_t size, size_t count, FILE *file);
int __real_fclose(FILE *file);
int __real_remove(const char *path);
int __real_stat(const char *path, struct stat *st);

static void bad(const char *what)
{
    fprintf(stderr, "card_flow_test: %s: %s (%s at operation %d, length %d)\n", doing, what, trouble_names[trouble], trouble_step, trouble_length);
    exit(1);
}

static void lose_power(void)
{
    if (writing != NULL) __real_fclose(writing);
    writing = NULL;
    if (dirty[0] != '\0' && truncate(dirty, 0) != 0 && errno != ENOENT) bad("truncate");
    dirty[0] = '\0';
    longjmp(cut, 1);
}

/* An operation of the card: 1 when it fails. A sleeping card fails reads too. */
static int reach(int changes, int needs_room)
{
    if (trouble == NONE || (!changes && trouble != WAKE)) return 0;
    const int now = step++;
    if (now < trouble_step) return 0;
    switch (trouble) {
    case CUT: if (now == trouble_step) lose_power(); return 0;
    case FULL: errno = ENOSPC; return needs_room;
    case READONLY: errno = EROFS; return 1;
    default: errno = ENODEV; return now < trouble_step + trouble_length;
    }
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
    const int writes = mode[0] != 'r';
    if (reach(writes, 1)) return NULL;
    FILE *file = __real_fopen(path, mode);
    if (writes && file != NULL) {
        snprintf(dirty, sizeof dirty, "%s", path);
        writing = file;
    }
    return file;
}
/* half of the bytes reach the card before the operation stops */
size_t __wrap_fwrite(const void *data, size_t size, size_t count, FILE *file)
{
    if (trouble != NONE && step == trouble_step) {
        __real_fwrite(data, 1, size * count / 2, file);
        fflush(file);
    }
    return reach(1, 1) ? 0 : __real_fwrite(data, size, count, file);
}
size_t __wrap_fread(void *data, size_t size, size_t count, FILE *file) { return reach(0, 0) ? 0 : __real_fread(data, size, count, file); }
int __wrap_fclose(FILE *file)
{
    const int failed = file == writing && reach(1, 1);
    if (file == writing) writing = NULL;
    return __real_fclose(file) != 0 || failed ? -1 : 0;
}
int __wrap_remove(const char *path) { return access(path, F_OK) != 0 || reach(1, 0) ? -1 : __real_remove(path); }
int __wrap_stat(const char *path, struct stat *st) { return reach(0, 0) ? -1 : __real_stat(path, st); }

int p4_os_mkdir(const char *path)
{
    struct stat st;
    if (__real_stat(path, &st) == 0 && trouble != WAKE) { errno = EEXIST; return -1; }
    return reach(1, 1) ? -1 : mkdir(path, 0777);
}
int p4_os_sync_file(FILE *file)
{
    if (reach(1, 1)) return -1;
    dirty[0] = '\0';
    return fflush(file);
}
int p4_os_rename(const char *from, const char *to)
{
    if (__wrap_remove(to) != 0 && errno != ENOENT) return -1;
    if (reach(1, 0)) return -1;
    return rename(from, to);
}
int p4_os_replace_file(const char *from, const char *to) { return p4_os_rename(from, to); }
int p4_os_replace_file_durable(const char *from, const char *to) { return p4_os_rename(from, to); }
FILE *p4_os_fopen_rb(const char *path) { return __wrap_fopen(path, "rb"); }
/* What only a staged save uses, and the port stages none. */
uint64_t p4_os_now_ns(void) { abort(); }
int p4_os_file_identity(FILE *file, P4OSFileIdentity *out) { (void)file; (void)out; abort(); }
int p4_os_resolved_path(const char *path, char *out, size_t capacity) { (void)path; (void)out; (void)capacity; abort(); }
int p4_os_rmdir(const char *path) { return reach(1, 0) ? -1 : rmdir(path); }
int p4_os_extended_path(char *path, size_t capacity) { (void)path; (void)capacity; return 0; }
int p4_os_is_dir_nofollow(const char *path) { struct stat st; return !reach(0, 0) && lstat(path, &st) == 0 && S_ISDIR(st.st_mode); }
int p4_os_is_file_nofollow(const char *path) { struct stat st; return !reach(0, 0) && lstat(path, &st) == 0 && S_ISREG(st.st_mode); }
int p4_os_directory_lock(const char *path, uintptr_t token[2])
{
    if (!p4_os_is_dir_nofollow(path)) { errno = ENOENT; return -1; }
    token[0] = 1;
    return 0;
}
void p4_os_directory_unlock(uintptr_t token[2]) { token[0] = token[1] = 0; }
int p4_os_free_bytes(const char *path, uint64_t *out) { (void)path; *out = trouble == FULL ? 0 : 1u << 30; return 0; }
int p4_os_list_dir(const char *path, void (*visit)(const char *name, void *user), void *user)
{
    static char names[3][64][256];
    static int depth;
    int count = 0;
    DIR *directory = reach(0, 0) ? NULL : opendir(path);
    if (directory == NULL) return -1;
    char (*list)[256] = names[depth++];
    for (struct dirent *entry; (entry = readdir(directory)) != NULL && count < 64;) snprintf(list[count++], 256, "%s", entry->d_name);
    closedir(directory);
    for (int i = 0; i < count; i++) visit(list[i], user);
    depth--;
    return 0;
}

/* The saves. */
static unsigned char old_save[SAVE_BYTES], new_save[SAVE_BYTES], other_save[SAVE_BYTES];
static struct { int size; unsigned char data[BUFFER_BYTES + GUARD_BYTES]; } loaded;
static struct { unsigned used[16]; unsigned char record[16][0x34]; } slots;

static void put32(unsigned char *out, unsigned value) { memcpy(out, &value, 4); }

/* The type, the slot list's record with its sum, one chunk of data, then the chunk with the body's sum (datBuildSaveImage). */
static void make_save(unsigned char *out, int seed)
{
    unsigned char *record = out + 4, *body = record + 0x34;
    const int data = SAVE_BYTES - 4 - 0x34 - 8 - 9 - 4;
    unsigned char sum = 0;
    unsigned short record_sum = 0;

    put32(out, 3);
    for (int i = 0; i < 0x32; i++) record_sum += record[i] = (unsigned char)(seed + i);
    record_sum &= 0xff;
    memcpy(record + 0x32, &record_sum, 2);
    put32(body, 0x100);
    put32(body + 4, (unsigned)data);
    for (int i = 0; i < data; i++) body[8 + i] = (unsigned char)(i * 7 + seed);
    for (int i = 0; i < data + 8; i++) sum += body[i];
    put32(body + data + 8, 0x2000);
    put32(body + data + 12, 1);
    body[data + 16] = sum;
    put32(body + data + 17, 0xffffffffu);
}

static int run_step(int (*next)(void))
{
    for (int i = 0; i < STEPS_LIMIT; i++) {
        const int result = next();
        if (result != 0 && result != 5) return result;
    }
    return HANG;
}

static int asked;
static int save(int slot, void *image)
{
    asked = 0;
    H_Memcard_BeginSave(slot, image, SAVE_BYTES);
    int result = run_step(H_Memcard_StepSave);
    if (result == OVERWRITE) {
        asked = 1;
        H_Memcard_SetSeqMode9();
        result = run_step(H_Memcard_StepSave);
    }
    return result;
}

/* As mcStepLoadOperation: a load that ends is applied only when the game's own check passes. 1 loaded, 0 "corrupted", else the failure. */
static int load(int slot)
{
    memset(&loaded, 0xEE, sizeof loaded);
    memset(loaded.data, 0, BUFFER_BYTES);
    loaded.size = 0;
    H_Memcard_BeginLoad(slot, loaded.data, &loaded.size);
    const int result = run_step(H_Memcard_StepLoad);
    for (int i = 0; i < GUARD_BYTES; i++) if (loaded.data[BUFFER_BYTES + i] != 0xEE) bad("a load wrote past the game's buffer");
    if (result != DONE) return result;
    unsigned type;
    memcpy(&type, loaded.data, 4);
    return datVerifySaveImage(type, loaded.data + 4, loaded.size - 4);
}
static int loads(int slot, const unsigned char *image) { return load(slot) == 1 && loaded.size == SAVE_BYTES && memcmp(loaded.data, image, SAVE_BYTES) == 0; }

static int scan(void)
{
    memset(&slots, 0, sizeof slots);
    H_Memcard_BeginSlotScan(slots.used);
    return run_step(H_Memcard_StepSlotScan);
}
static int boot_check(void) { H_Memcard_Reset(); return run_step(H_Memcard_StepBootAreaCheck); }

static void start_game(void)
{
    int kind, result;
    while (func_00514900(&kind, &result) == 1) {}
    H_Memcard_Init();
}

static void empty(const char *path)
{
    DIR *directory = opendir(path);
    char name[700];
    if (directory == NULL) return;
    for (struct dirent *entry; (entry = readdir(directory)) != NULL;) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        snprintf(name, sizeof name, "%s/%s", path, entry->d_name);
        if (unlink(name) != 0) { empty(name); rmdir(name); }
    }
    closedir(directory);
}

static const char *slot_name(int slot)
{
    static char name[40];
    snprintf(name, sizeof name, "BASLUS-21621Save%s%d", scenario ? "G" : "", slot);
    return name;
}
static const char *slot_path(int slot, const char *end)
{
    static char path[600];
    char name[40];
    snprintf(name, sizeof name, "%s", slot_name(slot));
    snprintf(path, sizeof path, "%s/%s/%s%s", card, name, name, end);
    return path;
}
static void put(int slot, const void *bytes, size_t size)
{
    char folder[400];
    snprintf(folder, sizeof folder, "%s/%s", card, slot_name(slot));
    mkdir(folder, 0777);
    FILE *file = __real_fopen(slot_path(slot, ""), "wb");
    if (file == NULL || __real_fwrite(bytes, 1, size, file) != size || __real_fclose(file) != 0) bad("cannot prepare the card");
}

static void prepare(int had_old)
{
    trouble = NONE;
    empty(root);
    mkdir(card, 0777);
    put(1, other_save, SAVE_BYTES);
    if (had_old) put(0, old_save, SAVE_BYTES);
    start_game();
}

static void arm(enum Trouble kind, int at, int length) { trouble = kind; trouble_step = at; trouble_length = length; step = 0; }

/* 0 when the save ended before the trouble came. */
static int save_case(enum Trouble kind, int had_old, int at, int length)
{
    volatile int result = 0;

    prepare(had_old);
    arm(kind, at, length);
    if (setjmp(cut) == 0) {
        result = save(0, new_save);
        if (result == HANG) bad("the save never answers");
    }
    const int reached = step > at, was = trouble;
    trouble = NONE;
    if (was == CUT && reached) start_game();
    if (result == DONE && !loads(0, new_save)) bad("the game says the save worked, but it does not load");
    if (result == DONE && had_old && !asked) bad("an old save was replaced without the overwrite question");
    if (was != CUT && reached && was != WAKE && result == DONE && was != FULL) bad("a card that takes no change took a save");
    for (int again = 0; again < 2; again++) { /* in the same run, then after a new start */
        const int old_there = had_old && loads(0, old_save);
        const int nothing = !had_old && load(0) == NOT_FOUND;
        if (!old_there && !nothing && !loads(0, new_save)) bad(again ? "neither save loads after a new start" : "neither save loads before a new start");
        if (scan() != DONE || slots.used[1] != 1) bad("the slot list fails");
        if (had_old && slots.used[0] != 1) bad("the slot list shows the save as an empty slot");
        if (!loads(1, other_save)) bad("the other slot changed");
        start_game();
    }
    if (save(0, new_save) != DONE || !loads(0, new_save)) bad("a later save fails");
    return reached;
}

static void damaged(const char *what, const void *bytes, size_t size)
{
    doing = what;
    for (scenario = 0; scenario < 2; scenario++) {
        prepare(1);
        put(0, bytes, size);
        const int result = load(0);
        if (result == HANG) bad("the load never answers");
        if (result == 1) bad("a damaged save is taken as good");
        if (scan() != DONE || slots.used[1] != 1 || !loads(1, other_save)) bad("the other save is not usable");
        if (save(0, new_save) != DONE || !asked || !loads(0, new_save)) bad("the damaged slot cannot be saved over");
        printf("  %s, %s: %s\n", scenario ? "The Answer" : "The Journey", what, result == 0 ? "\"corrupted\"" : result == IO_ERROR ? "\"load failed\"" : "other failure");
    }
    scenario = 0;
}

static void damaged_saves(void)
{
    static unsigned char bytes[BUFFER_BYTES + 5000];
    damaged("an empty file", bytes, 0);
    damaged("a file of 100 bytes", new_save, 100);
    damaged("a file cut in half", new_save, SAVE_BYTES / 2);
    damaged("a file one byte into its last chunk", new_save, SAVE_BYTES - 12);
    damaged("a file of zeros", bytes, SAVE_BYTES);
    memcpy(bytes, new_save, SAVE_BYTES);
    bytes[SAVE_BYTES / 2] ^= 0x10;
    damaged("a wrong checksum", bytes, SAVE_BYTES);
    memcpy(bytes, new_save, SAVE_BYTES);
    put32(bytes + 0x38 + 4, 0xfffffff8u);
    damaged("a chunk of length -8", bytes, SAVE_BYTES);
    memset(bytes, 0xff, SAVE_BYTES);
    damaged("a file of FF", bytes, SAVE_BYTES);
    memcpy(bytes, new_save, SAVE_BYTES);
    bytes[SAVE_BYTES / 2] ^= 0x10;
    damaged("a file longer than the game's buffer", bytes, sizeof bytes);

    doing = "a slot folder without its data file";
    prepare(1);
    unlink(slot_path(0, ""));
    if (load(0) != NOT_FOUND || scan() != DONE || slots.used[0] != 0 || !loads(1, other_save)) bad("it is not an empty slot");
    if (save(0, new_save) != DONE || !loads(0, new_save)) bad("it cannot be saved to");
    doing = "a save with a damaged summary and end mark, which the original loads";
    prepare(1);
    memcpy(bytes, new_save, SAVE_BYTES);
    bytes[10] ^= 1;
    bytes[SAVE_BYTES - 1] = 0;
    put(0, bytes, SAVE_BYTES);
    if (!loads(0, bytes)) bad("it does not load");
    doing = "a save without its icons";
    prepare(1);
    if (!loads(0, old_save) || scan() != DONE || slots.used[0] != 1) bad("it does not load"); /* put() makes none */
}

/* The card's folder cannot be made or read at the start. */
static void bad_starts(void)
{
    static const enum Trouble kinds[] = {FULL, READONLY};
    for (int i = 0; i < 2; i++) {
        doing = "a first start";
        trouble = NONE;
        empty(root);
        rmdir(root);
        arm(kinds[i], 0, 0);
        start_game();
        const int check = boot_check(), list = scan(), saved = save(0, new_save);
        if (check == HANG || list == HANG || saved == HANG) bad("the memory card check never ends");
        if (check == DONE && kinds[i] == READONLY) bad("a card without a folder is called good");
        if (kinds[i] == FULL && check != NO_SPACE) bad("a full card is not reported as one");
        if (saved == DONE) bad("a save without a folder is said to work");
        trouble = NONE; /* room again, in the same run */
        if (boot_check() != DONE || save(0, new_save) != DONE || !loads(0, new_save)) bad("the card stays unusable after it is back");
    }
}

static int all(enum Trouble kind, int had_old, int length)
{
    int at = 0;
    while (save_case(kind, had_old, at, length)) if (++at > 400) bad("the save never ends");
    return at;
}

int main(int argc, char **argv)
{
    const char *base = getenv("CARD_FLOW_DIR");
    const char *only = argc > 1 ? argv[1] : "";

    snprintf(root, sizeof root, "%s/card-flow.XXXXXX", base != NULL ? base : "/tmp");
    if (mkdtemp(root) == NULL) bad("mkdtemp");
    snprintf(card, sizeof card, "%s/mc0", root);
    setenv("P4PC_SAVE_DIR", root, 1);
    make_save(old_save, 1);
    make_save(new_save, 2);
    make_save(other_save, 3);

    if (*only == '\0' || strcmp(only, "save") == 0) {
        for (int had_old = 0; had_old < 2; had_old++) {
            doing = had_old ? "a save over an old one" : "a save to an empty slot";
            printf("%s: %d operations cut", doing, all(CUT, had_old, 0));
            printf(", %d full", all(FULL, had_old, 0));
            printf(", %d read-only\n", all(READONLY, had_old, 0));
        }
    }
    if (*only == '\0' || strcmp(only, "wake") == 0) {
        for (int had_old = 0; had_old < 2; had_old++) {
            doing = had_old ? "a save over an old one" : "a save to an empty slot";
            int cases = 0;
            for (int length = 1; length <= WAKE_LENGTHS; length++) cases += all(WAKE, had_old, length);
            printf("%s: %d wakes\n", doing, cases);
        }
    }
    if (*only == '\0' || strcmp(only, "start") == 0) bad_starts();
    if (*only == '\0' || strcmp(only, "damaged") == 0) damaged_saves();
    empty(root);
    rmdir(root);
    puts("card_flow_test: ok");
    return 0;
}
