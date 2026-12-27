#include "kept_save.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include "save_transaction.h"

#define PART ".part"
#define WHOLE ".new"

static int join(char out[P4_SAVE_PATH_CAP], const char *a, const char *separator, const char *b)
{
    const int length = snprintf(out, P4_SAVE_PATH_CAP, "%s%s%s", a, separator, b);

    return length < 0 || (size_t)length >= P4_SAVE_PATH_CAP || p4_os_extended_path(out, P4_SAVE_PATH_CAP) != 0 ? -1 : 0;
}

/* A write or flush that stops short without a reason is a full card: stdio reports the bytes that did not fit, not why. */
static int write_error(void)
{
    return errno != 0 ? errno : ENOSPC;
}

static int copy_old(FILE *old, FILE *part)
{
    unsigned char buffer[4096];
    size_t got;

    while ((got = fread(buffer, 1, sizeof buffer, old)) > 0) {
        if (fwrite(buffer, 1, got, part) != got) {
            return write_error();
        }
    }
    return ferror(old) ? EIO : 0;
}

static int fill_part(FILE *part, FILE *old, const void *data, uint32_t offset, uint32_t size)
{
    int error = old != NULL ? copy_old(old, part) : 0;

    if (error != 0) {
        return error;
    }
    if (fseek(part, (long)offset, SEEK_SET) != 0 || fwrite(data, 1, size, part) != size || p4_os_sync_file(part) != 0) {
        return write_error();
    }
    return 0;
}

static int write_part(const char *path, const char *part_path, const void *data, uint32_t offset, uint32_t size, int keep_rest)
{
    P4HostStat facts;
    const int exists = p4_host_stat(path, &facts) == 0;
    FILE *old = NULL, *part;
    int error;

    if (!exists && errno != ENOENT) {
        return errno;
    }
    if (exists && keep_rest && (offset > 0 || facts.size > size)) {
        old = p4_host_fopen(path, "rb");
        if (old == NULL) {
            return errno;
        }
    }
    errno = 0;
    part = p4_host_fopen(part_path, "wb");
    if (part == NULL) {
        error = write_error();
    } else {
        error = fill_part(part, old, data, offset, size);
        errno = 0;
        if (fclose(part) != 0 && error == 0) {
            error = write_error();
        }
    }
    if (old != NULL) {
        fclose(old);
    }
    return error;
}

static int finish(const char *path, const char *whole_path)
{
    P4HostStat whole;

    if (p4_host_stat(whole_path, &whole) != 0) {
        return errno == ENOENT ? 0 : -1;
    }
    return p4_os_replace_file_durable(whole_path, path);
}

static int write_kept(const char *path, const void *data, uint32_t offset, uint32_t size, int keep_rest)
{
    char part_path[P4_SAVE_PATH_CAP], whole_path[P4_SAVE_PATH_CAP];
    P4HostStat old;
    int error;

    if (join(part_path, path, "", PART) != 0 || join(whole_path, path, "", WHOLE) != 0) {
        return ENAMETOOLONG;
    }
    if (finish(path, whole_path) != 0) {
        return EIO; /* the only good save may be the .new: nothing may be written over it */
    }
    error = write_part(path, part_path, data, offset, size, keep_rest);
    if (error == 0 && p4_os_rename(part_path, whole_path) != 0) {
        error = errno;
    }
    if (error != 0) {
        p4_host_remove(part_path);
        return error;
    }
    if (p4_os_replace_file_durable(whole_path, path) != 0) {
        error = errno != 0 ? errno : EIO;
        if (p4_host_stat(path, &old) == 0) {
            p4_host_remove(whole_path);
        }
        return error;
    }
    return 0;
}

int p4_kept_save_write(const char *path, const void *data, uint32_t offset, uint32_t size)
{
    return write_kept(path, data, offset, size, 1);
}

int p4_kept_save_replace(const char *path, const void *data, uint32_t size)
{
    return write_kept(path, data, 0, size, 0);
}

int p4_kept_save_finish(const char *path)
{
    char whole_path[P4_SAVE_PATH_CAP];

    return join(whole_path, path, "", WHOLE) != 0 ? -1 : finish(path, whole_path);
}

typedef struct Folder {
    const char *path;
    int failed;
} Folder;

static int ends_with(const char *name, const char *suffix)
{
    const size_t length = strlen(name), tail = strlen(suffix);

    return length > tail && strcmp(name + length - tail, suffix) == 0;
}

static void recover_file(const char *name, void *user)
{
    Folder *folder = user;
    char left[P4_SAVE_PATH_CAP], path[P4_SAVE_PATH_CAP];

    if (!ends_with(name, PART) && !ends_with(name, WHOLE)) {
        return;
    }
    if (join(left, folder->path, "/", name) != 0) {
        folder->failed = 1;
        return;
    }
    if (ends_with(name, PART)) {
        p4_host_remove(left); /* one that stays harms nothing: the next write starts it anew */
        return;
    }
    strcpy(path, left);
    path[strlen(path) - strlen(WHOLE)] = '\0';
    if (finish(path, left) != 0) {
        folder->failed = 1;
    }
}

static void recover_folder(const char *name, void *user)
{
    Folder *card = user;
    char path[P4_SAVE_PATH_CAP];
    Folder folder = {.path = path};

    if (name[0] == '.' || join(path, card->path, "/", name) != 0 || !p4_os_is_dir_nofollow(path)) {
        return;
    }
    if (p4_os_list_dir(path, recover_file, &folder) != 0 || folder.failed) {
        card->failed = 1;
    }
}

int p4_kept_save_recover(const char *card)
{
    Folder root = {.path = card};

    return p4_os_list_dir(card, recover_folder, &root) != 0 || root.failed ? -1 : 0;
}
