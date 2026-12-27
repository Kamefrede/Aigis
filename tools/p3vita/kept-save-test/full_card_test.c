/* Host test of the memory card calls (src/platform/memcard/ps2_memcard.c with kept_save.c) on a card that is really full: KEPT_SAVE_CARD is a tmpfs of 128 KB. The game must
 * read the free space there is, be told "no space" (0x1C, H_MEMCARD_IO_NO_SPACE) by the write, and still have its old save. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <dirent.h>

#include "p4pc/os.h"
#include "save_transaction.h"

#define SAVE_BYTES 36182
#define NO_SPACE (int32_t)0x8101001Cu
#define ALREADY_EXISTS (int32_t)0x81010011u

int32_t func_005130e8(int32_t flag);
int32_t func_00513368(void *params, void *extra);
int32_t func_005136f8(int32_t socket, int32_t *status);
int32_t func_00513968(int32_t socket, const char *name, void *buf, uint32_t offset, uint32_t size);
int32_t func_00513cc8(int32_t socket, const char *name, const void *data, uint32_t offset, uint32_t size);
int32_t func_00513de8(int32_t socket, const char *name);
int32_t func_005140f8(int32_t socket, const char *name);
int32_t func_00514900(int32_t *cmd, int32_t *result);

/* What the card code takes from the rest of the port. */
int p4_save_slot_index(const char *name) { (void)name; return -1; }
int p4_save_transactions_recover(const char *card, char *error, size_t capacity) { (void)card; (void)error; (void)capacity; return 0; }
int p4_save_transaction_begin(P4SaveTransaction *t, const char *card, unsigned preferred, int replace, int choose_free, char *error, size_t capacity)
{ (void)t; (void)card; (void)preferred; (void)replace; (void)choose_free; (void)error; (void)capacity; return -1; }
void p4_save_transaction_abort(P4SaveTransaction *t) { (void)t; }
int p4_os_extended_path(char *path, size_t capacity) { (void)path; (void)capacity; return 0; }
int p4_os_mkdir(const char *path) { return mkdir(path, 0777); }
int p4_os_rmdir(const char *path) { return rmdir(path); }
int p4_os_rename(const char *from, const char *to) { return rename(from, to); }
int p4_os_replace_file_durable(const char *from, const char *to) { return rename(from, to); }
int p4_os_sync_file(FILE *file) { return fflush(file) || fsync(fileno(file)) ? -1 : 0; }
int p4_os_is_dir_nofollow(const char *path) { struct stat st; return lstat(path, &st) == 0 && S_ISDIR(st.st_mode); }
int p4_os_free_bytes(const char *path, uint64_t *out)
{
    struct statvfs fs;
    if (statvfs(path, &fs) != 0) return -1;
    *out = (uint64_t)fs.f_bavail * fs.f_frsize;
    return 0;
}
int p4_os_list_dir(const char *path, void (*visit)(const char *name, void *user), void *user)
{
    DIR *directory = opendir(path);
    if (directory == NULL) return -1;
    for (struct dirent *entry; (entry = readdir(directory)) != NULL;) visit(entry->d_name, user);
    closedir(directory);
    return 0;
}

static unsigned char old_save[SAVE_BYTES], new_save[SAVE_BYTES], got[SAVE_BYTES];

static void check(int good, const char *what)
{
    if (good) return;
    fprintf(stderr, "full_card_test: %s\n", what);
    exit(1);
}

static int32_t result(void)
{
    int32_t kind, value;
    check(func_00514900(&kind, &value) == 1, "a command gave no result");
    return value;
}

static int32_t write_file(const char *name, const void *data) { func_00513cc8(0, name, data, 0, SAVE_BYTES); return result(); }
static int32_t create(const char *name) { func_00513de8(0, name); return result(); }
static int32_t free_kb(void) { int32_t status[4] = {0}; func_005136f8(0, status); result(); return status[2]; }
static int is_old(const char *name)
{
    memset(got, 0, sizeof got);
    /* not from the start: a whole read is checked as a save, and these bytes are none */
    func_00513968(0, name, got, 4, SAVE_BYTES - 4);
    return result() == SAVE_BYTES - 4 && memcmp(got, old_save, SAVE_BYTES - 4) == 0;
}

int main(void)
{
    static const char save0[] = "/BASLUS-21621Save0/BASLUS-21621Save0", save1[] = "/BASLUS-21621Save1/BASLUS-21621Save1";
    const int32_t params[3] = {0, 2, 0};
    char filler[512];

    memset(old_save, 1, sizeof old_save);
    memset(new_save, 2, sizeof new_save);
    setenv("P4PC_SAVE_DIR", getenv("KEPT_SAVE_CARD"), 1);
    func_005130e8(0);
    check(func_00513368((void *)params, NULL) == 0, "no card");
    check(free_kb() >= 78 && free_kb() <= 128, "the free space is not the card's");
    func_005140f8(0, "/BASLUS-21621Save0");
    check(result() == 0 && create(save0) == 0, "a new slot cannot be made");
    check(write_file(save0, old_save) == SAVE_BYTES && is_old(save0), "a save with room failed");
    check(create(save0) == ALREADY_EXISTS, "an existing file is made again");

    snprintf(filler, sizeof filler, "%s/filler", getenv("KEPT_SAVE_CARD"));
    FILE *file = fopen(filler, "wb");
    for (int left = free_kb() - 20; left > 0; left--) check(fwrite(new_save, 1, 1024, file) == 1024, "filler");
    fclose(file);
    check(free_kb() < 36, "the full card still shows room");
    check(write_file(save0, new_save) == NO_SPACE, "the game is not told the card is full");
    check(is_old(save0), "the old save is gone");
    func_005140f8(0, "/BASLUS-21621Save1");
    if (result() == 0) {
        create(save1);
        check(write_file(save1, new_save) == NO_SPACE, "the game is not told the card is full for a new slot");
        func_00513968(0, save1, got, 0, 56);
        check(result() < 0, "a save that did not fit shows in the slot list");
    }
    remove(filler);
    check(write_file(save0, new_save) == SAVE_BYTES && !is_old(save0), "the save after making room failed");
    puts("full_card_test: a full card is \"no space\" and the old save stays");
    return 0;
}
