/* A file that stays open for reading while the console may suspend.
 *
 * Waking the Vita invalidates the descriptors a homebrew application holds on ux0: calls on one return 0x80010013 (ENODEV) from then on, and only a new
 * sceIoOpen helps. TheFloW's FdFix plugin exists for this, and VitaShell's audio players reopen on that code; a player need not have FdFix. So a call
 * that fails reopens the file by its path and runs again, and while the card is still coming back it tries again for some seconds. */
#ifndef P4PC_VITA_KEPT_FILE_VITA_H
#define P4PC_VITA_KEPT_FILE_VITA_H

#include <pthread.h>

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#define P3VITA_KEPT_FILE_WAIT_US (100 * 1000)
#define P3VITA_KEPT_FILE_WAITS 100 /* 10 s */

typedef struct {
    pthread_mutex_t lock; /* fd and users */
    SceUID fd;
    int users; /* calls running on fd: the game thread and the I/O thread read the disc at the same time */
    char path[];
} P3VitaKeptFile;

/* NULL when the file cannot be opened. */
P3VitaKeptFile *p3vita_kept_file_open(const char *path);
int p3vita_kept_file_close(P3VitaKeptFile *file);
/* As sceIoPread and sceIoGetstatByFd. A negative result means the call kept failing for P3VITA_KEPT_FILE_WAITS waits. */
int p3vita_kept_file_pread(P3VitaKeptFile *file, void *out, SceSize size, SceOff offset);
int p3vita_kept_file_stat(P3VitaKeptFile *file, SceIoStat *out);
/* 1 while a call on any kept file has failed and is being tried again. From any thread. */
int p3vita_kept_file_card_is_away(void);

#endif
