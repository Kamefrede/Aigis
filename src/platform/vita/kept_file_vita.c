/* See kept_file_vita.h. tools/p3vita/kept-file-test compiles this file on the host against a file layer that fails on demand. */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/threadmgr.h>

#include "kept_file_vita.h"

typedef struct {
    void *out;
    SceSize size;
    SceOff offset;
    SceIoStat *stat; /* set: a stat; NULL: a read */
} Call;

static atomic_int sRetrying; /* calls */

static int run(SceUID fd, const Call *call)
{
    return call->stat != NULL ? sceIoGetstatByFd(fd, call->stat) : sceIoPread(fd, call->out, call->size, call->offset);
}

/* Puts a new descriptor in the place of `failed`, unless another thread already has. An old descriptor another thread is still in a call on is left
 * open: closing it could hand its number to a file opened next, and that thread would read that file. */
static void reopen(P3VitaKeptFile *file, SceUID failed)
{
    pthread_mutex_lock(&file->lock);
    if (file->fd == failed) {
        const SceUID fresh = sceIoOpen(file->path, SCE_O_RDONLY, 0);

        if (fresh >= 0) {
            if (file->users == 0) {
                sceIoClose(failed);
            }
            file->fd = fresh;
        }
    }
    pthread_mutex_unlock(&file->lock);
}

static int call_until_it_works(P3VitaKeptFile *file, const Call *call)
{
    int first_error = 0;

    for (int attempt = 0;; attempt++) {
        SceUID fd;
        int result;

        pthread_mutex_lock(&file->lock);
        fd = file->fd;
        file->users++;
        pthread_mutex_unlock(&file->lock);
        result = run(fd, call);
        pthread_mutex_lock(&file->lock);
        file->users--;
        pthread_mutex_unlock(&file->lock);

        if (result >= 0) {
            if (attempt > 0) {
                atomic_fetch_sub(&sRetrying, 1);
                fprintf(stderr, "p3vita: %s: failed with 0x%08x, works again after %d tries\n", file->path, (unsigned)first_error, attempt);
            }
            return result;
        }
        if (attempt == 0) {
            first_error = result;
            atomic_fetch_add(&sRetrying, 1);
        } else if (attempt > P3VITA_KEPT_FILE_WAITS) {
            atomic_fetch_sub(&sRetrying, 1);
            fprintf(stderr, "p3vita: %s: failed with 0x%08x and still does (0x%08x) after %d tries\n", file->path, (unsigned)first_error, (unsigned)result, attempt);
            return result;
        } else {
            sceKernelDelayThread(P3VITA_KEPT_FILE_WAIT_US);
        }
        reopen(file, fd);
    }
}

P3VitaKeptFile *p3vita_kept_file_open(const char *path)
{
    const size_t length = strlen(path) + 1;
    P3VitaKeptFile *file = calloc(1, sizeof *file + length);

    if (file == NULL) {
        return NULL;
    }
    file->fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file->fd < 0) {
        free(file);
        return NULL;
    }
    pthread_mutex_init(&file->lock, NULL);
    memcpy(file->path, path, length);
    return file;
}

int p3vita_kept_file_close(P3VitaKeptFile *file)
{
    const int result = sceIoClose(file->fd);

    pthread_mutex_destroy(&file->lock);
    free(file);
    return result;
}

int p3vita_kept_file_pread(P3VitaKeptFile *file, void *out, SceSize size, SceOff offset)
{
    return call_until_it_works(file, &(Call){.out = out, .size = size, .offset = offset});
}

int p3vita_kept_file_stat(P3VitaKeptFile *file, SceIoStat *out)
{
    return call_until_it_works(file, &(Call){.stat = out});
}

int p3vita_kept_file_card_is_away(void)
{
    return atomic_load(&sRetrying) > 0;
}
