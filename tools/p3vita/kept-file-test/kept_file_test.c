/* kept_file_vita.c against a card that suspends: a wake invalidates every open descriptor, and the card may stay away for a while (run.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kept_file_vita.h"

#define ENODEV_VITA ((int)0x80010013)
#define ENOENT_VITA ((int)0x80010002)
#define DESCRIPTORS 256

static const char DISC[] = "the bytes of the disc";
static pthread_mutex_t sCard = PTHREAD_MUTEX_INITIALIZER;
static enum { FREE, VALID, DEAD } sDescriptor[DESCRIPTORS];
static int sOpens, sWaits, sAwayWaits, sReadsToFail;
static int sFailures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            sFailures++;                                                     \
        }                                                                    \
    } while (0)

static void wake(int away_waits)
{
    pthread_mutex_lock(&sCard);
    for (int i = 0; i < DESCRIPTORS; i++) {
        if (sDescriptor[i] == VALID) {
            sDescriptor[i] = DEAD;
        }
    }
    sAwayWaits = away_waits;
    pthread_mutex_unlock(&sCard);
}

static int open_descriptors(void)
{
    int count = 0;

    for (int i = 0; i < DESCRIPTORS; i++) {
        count += sDescriptor[i] != FREE;
    }
    return count;
}

SceUID sceIoOpen(const char *path, int flags, int mode)
{
    SceUID fd = ENOENT_VITA;

    (void)flags;
    (void)mode;
    pthread_mutex_lock(&sCard);
    sOpens++;
    if (sAwayWaits == 0 && strcmp(path, "ux0:disc.iso") == 0) {
        for (fd = 0; sDescriptor[fd] != FREE; fd++) {
        }
        sDescriptor[fd] = VALID;
    }
    pthread_mutex_unlock(&sCard);
    return fd;
}

int sceIoClose(SceUID fd)
{
    pthread_mutex_lock(&sCard);
    sDescriptor[fd] = FREE;
    pthread_mutex_unlock(&sCard);
    return 0;
}

static int usable(SceUID fd)
{
    int ok;

    pthread_mutex_lock(&sCard);
    ok = sDescriptor[fd] == VALID && sReadsToFail == 0;
    if (sReadsToFail > 0) {
        sReadsToFail--;
    }
    pthread_mutex_unlock(&sCard);
    return ok;
}

int sceIoPread(SceUID fd, void *out, SceSize size, SceOff offset)
{
    const SceSize left = (SceSize)(sizeof DISC - (size_t)offset);

    if (!usable(fd)) {
        return ENODEV_VITA;
    }
    if (size > left) {
        size = left;
    }
    memcpy(out, DISC + offset, size);
    return (int)size;
}

int sceIoGetstatByFd(SceUID fd, SceIoStat *stat)
{
    if (!usable(fd)) {
        return ENODEV_VITA;
    }
    stat->st_size = sizeof DISC;
    return 0;
}

int sceKernelDelayThread(unsigned us)
{
    (void)us;
    pthread_mutex_lock(&sCard);
    sWaits++;
    if (sAwayWaits > 0) {
        sAwayWaits--;
    }
    pthread_mutex_unlock(&sCard);
    return 0;
}

static int reads_the_disc(P3VitaKeptFile *file)
{
    char out[8] = {0};

    return p3vita_kept_file_pread(file, out, 5, 4) == 5 && memcmp(out, "bytes", 5) == 0;
}

static void *read_many(void *file)
{
    intptr_t bad = 0;

    for (int i = 0; i < 20000; i++) {
        bad += !reads_the_disc(file);
    }
    return (void *)bad;
}

int main(void)
{
    SceIoStat stat = {0};
    pthread_t threads[2];
    P3VitaKeptFile *file;

    CHECK(p3vita_kept_file_open("ux0:none.iso") == NULL);
    file = p3vita_kept_file_open("ux0:disc.iso");
    if (file == NULL) {
        return 1;
    }

    sOpens = 0;
    CHECK(reads_the_disc(file) && sOpens == 0); /* a read that works opens nothing */

    wake(0);
    CHECK(reads_the_disc(file) && sOpens == 1 && sWaits == 0); /* the first read after a wake costs one open and no wait */
    CHECK(reads_the_disc(file) && sOpens == 1);                /* the next none */
    CHECK(open_descriptors() == 1);                            /* the dead one is closed */

    wake(0);
    CHECK(p3vita_kept_file_stat(file, &stat) == 0 && stat.st_size == sizeof DISC);

    wake(30); /* the card is away for 3 s */
    CHECK(reads_the_disc(file) && sWaits >= 30 && open_descriptors() == 1);

    sReadsToFail = 3; /* fresh descriptors that fail too */
    CHECK(reads_the_disc(file) && open_descriptors() == 1);

    sWaits = 0;
    wake(1000000); /* the card never comes back: an error in the end, no hang */
    CHECK(!reads_the_disc(file) && sWaits == P3VITA_KEPT_FILE_WAITS);
    sAwayWaits = 0;
    CHECK(reads_the_disc(file)); /* and a later read may still work */

    CHECK(p3vita_kept_file_pread(file, &stat, 4, sizeof DISC) == 0); /* the end of the file is no failure */

    for (int i = 0; i < 2; i++) { /* the game thread and the I/O thread, through 50 wakes */
        pthread_create(&threads[i], NULL, read_many, file);
    }
    for (int i = 0; i < 50; i++) {
        wake(0);
    }
    for (int i = 0; i < 2; i++) {
        void *bad = NULL;

        pthread_join(threads[i], &bad);
        CHECK(bad == NULL);
    }
    CHECK(p3vita_kept_file_close(file) == 0);
    if (sFailures == 0) {
        puts("kept_file_test: ok");
    }
    return sFailures != 0;
}
