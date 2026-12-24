/*
 * libcdvd entry points on the boot path. sceCdInit (cdvd000.o, retail 0x00510460) mounts
 * the disc named by P4PC_ISO and the loose-file override directory named by
 * P4PC_OVERRIDE_DIR (see docs/platform/disc_cri.md). sceCdMmode (cdvd036.o, retail 0x00511040) only selects
 * the drive's media mode, which the host does not have.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/platform.h"
#include "vfs.h"
#include "mods_folder.h"
#include "io_worker.h"
#include "p4pc/vfs_source.h"
#include "p4pc/profile_trace.h"

/* Referenced by the decomp as func_00510460. Returns 1 when the tree is mounted, 0 on
 * failure. With P4PC_ISO unset the tree is mounted with overrides only and every disc
 * file is missing. */
int func_00510460(int mode)
{
    const char *iso = vfs_source_selected_iso();

    (void)mode;
    if (!iso) {
        fprintf(stderr, "p4pc: sceCdInit: P4PC_ISO is unset, no disc files will be found\n");
    }
    /* The mods folder (P4PC_MODS_DIR, docs/p3/MODS-FILES.md) joins before the mount; unset, nothing is registered and the tree is the disc's.
     * With the mods gate the planned layers join all or none and the gate checks the mounted set (it stops the game on a difference); a set
     * that cannot be mounted whole is never played as a subset: the mount fails. */
    if (p4mods_register() != 0) {
        fprintf(stderr, "p4pc: sceCdInit: the mod layers could not be mounted as planned; the file system is not mounted\n");
        return 0;
    }
    if (vfs_source_mount_selected() != 0) {
        fprintf(stderr, "p4pc: sceCdInit: mount failed (P4PC_ISO=%s)\n", iso);
        return 0;
    }
    p4mods_report();
    return 1;
}

int sceCdMmode(int mode)
{
    (void)mode;
    return 1;
}

/* Layout of libcdvd's sceCdlFILE (the decomp's include/cri/ps2/libcdvd.h). */
typedef struct {
    unsigned int lsn;
    unsigned int size;
    char name[16];
    unsigned char date[8];
} sceCdlFILE;

/* Returns 1 and fills *fp when the file is on the disc, 0 otherwise. The LSN is the
 * file's byte offset in the disc image divided by the 2048-byte sector. A file that does
 * not start on a sector boundary has no LSN, so it is reported as not found. */
int sceCdSearchFile(sceCdlFILE *fp, const char *name)
{
    long long offset;
    long long size;
    const char *base = name;
    size_t n;

    if (!fp || !name || vfs_disc_locate(name, &offset, &size) != 0) {
        return 0;
    }
    if (offset % CD_SECTOR != 0 || offset / CD_SECTOR > 0xffffffffLL || size > 0xffffffffLL) {
        return 0;
    }
    fp->lsn = (unsigned int)(offset / CD_SECTOR);
    fp->size = (unsigned int)size;
    for (const char *p = name; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':') {
            base = p + 1;
        }
    }
    memset(fp->name, 0, sizeof fp->name);
    n = strlen(base);
    if (n > sizeof fp->name - 1) {
        n = sizeof fp->name - 1;
    }
    memcpy(fp->name, base, n);
    return 1;
}

/* An accepted read remains busy until the next scheduler frame boundary, and at
 * the host's pace until the host has its bytes. This is an ordering fence, not PS2 pacing. */
static int32_t sReadAlarm;
/* A read that runs on the I/O thread (io_worker.h) while its alarm is pending: the staging buffer's bytes are copied into the guest's buffer when the alarm
 * fires, the frame boundary at which the synchronous read's bytes were published too. */
static struct {
    P4IoJob *job;
    void *dst;
    unsigned int lsn, sectors;
    uint64_t traceStart;
} sAsync;

static void async_finish(int deliver)
{
    if (sAsync.job == NULL) {
        return;
    }
    if (!deliver) {
        p4_io_free(sAsync.job);
    } else if (p4_io_finish(sAsync.job, sAsync.dst) == 0) {
        vfs_disc_read_delivered(sAsync.lsn, sAsync.sectors, sAsync.dst, sAsync.traceStart);
    } else {
        (void)vfs_disc_read_sectors(sAsync.lsn, sAsync.sectors, sAsync.dst); /* the I/O thread's read failed: once more here, as the call used to */
    }
    sAsync.job = NULL;
}

static uint32_t read_complete(int32_t id, void *arg)
{
    uint64_t trace_start = p4pc_prof_span_begin();
    const unsigned again = sAsync.job != NULL ? p4_io_look_again(sAsync.job) : 0;

    (void)arg;
    if (again != 0) {
        return again;
    }
    async_finish(1);
    sReadAlarm = 0;
    p4pc_prof_span_end(trace_start, "scecd.async.complete", 0, 0, (uint32_t)id, "disc");
    return 0;
}

int sceCdRead(unsigned int lsn, unsigned int sectors, void *buf, const void *mode)
{
    (void)mode;
    uint64_t trace_start = p4pc_prof_span_begin();
    if (sReadAlarm != 0)
        p4pc_poll_devices();
    if (sReadAlarm != 0) {
        p4pc_prof_span_end(trace_start, "scecd.async.submit", (uint64_t)sectors * CD_SECTOR, 0, (uint32_t)sReadAlarm, "disc");
        return 0;
    }
    {
        FILE *fp = NULL;
        long long offset = 0;
        size_t bytes = 0;

        if (vfs_disc_sector_extent(lsn, sectors, &fp, &offset, &bytes) == 0 && p4_io_available(fp)) {
            sAsync.job = p4_io_submit(fp, offset, bytes);
        }
    }
    if (sAsync.job != NULL) {
        sAsync.dst = buf;
        sAsync.lsn = lsn;
        sAsync.sectors = sectors;
        sAsync.traceStart = p4pc_prof_span_begin();
    } else if (vfs_disc_read_sectors(lsn, sectors, buf) != 0) {
        p4pc_prof_span_end(trace_start, "scecd.async.submit", (uint64_t)sectors * CD_SECTOR, 0, (uint32_t)sReadAlarm, "disc");
        return 0;
    }
    sReadAlarm = p4pc_set_next_frame_alarm(read_complete, NULL);
    if (sReadAlarm < 0) {
        async_finish(1); /* no alarm: the bytes are in the buffer when the call returns, as a synchronous read leaves them */
        sReadAlarm = 0;
        p4pc_prof_span_end(trace_start, "scecd.async.submit", (uint64_t)sectors * CD_SECTOR, 0, 0, "disc");
        return 0;
    }
    p4pc_prof_span_end(trace_start, "scecd.async.submit", (uint64_t)sectors * CD_SECTOR, 1, (uint32_t)sReadAlarm, "disc");
    return 1;
}

/* Mode1 polls; mode0 waits through the deferred publication boundary. */
int sceCdSync(int mode)
{
    uint64_t trace_start = p4pc_prof_span_begin();
    if (sReadAlarm != 0)
        p4pc_poll_devices();
    while (sReadAlarm != 0 && mode == 0)
        p4pc_wait_frame_boundary();
    p4pc_prof_span_end(trace_start, mode == 0 ? "scecd.sync.wait" : "scecd.sync.poll", 0, sReadAlarm != 0, mode, "disc");
    return sReadAlarm != 0;
}

int sceCdGetError(void)
{
    return 0;
}

int sceCdBreak(void)
{
    if (sReadAlarm != 0) {
        p4pc_cancel_alarm(sReadAlarm);
        sReadAlarm = 0;
    }
    async_finish(1); /* the synchronous read had put its bytes into the buffer before the break: so does this one */
    return 1;
}

/* The CRI SRD and H_Cdvd units call these retail addresses by their m2c names; the decomp gives
 * them no libcdvd name. 0x00510148 is sceCdSync, 0x00510B80 is sceCdRead (lsn, sectors, buf,
 * mode) and 0x0042F548 is sceCdBreak. */
int func_00510148(int mode)
{
    return sceCdSync(mode);
}

int func_00510b80(unsigned int lsn, unsigned int sectors, void *buf, const void *mode)
{
    return sceCdRead(lsn, sectors, buf, mode);
}

int func_00510f88(void)
{
    return sceCdBreak();
}

/* func_00510960 is sceCdDiskReady (H_Cdvd calls it with mode 0 and ignores the result). Retail
 * issues an IOP command and returns the drive status, SCECdComplete (2) when ready and
 * SCECdNotReady (6) otherwise. The host disc image is always ready. */
/* func_0050fc38 is the layer-aware file search behind sceCdSearchFile (func_0050ff38 calls it with
 * layer 0; the CRI file layer passes the disc layer from 0x007A1D7C). The disc image is one
 * tree whose LSNs already include the second layer, so the layer only selects a search on retail
 * and the port ignores it. */
int func_0050fc38(sceCdlFILE *fp, const char *name, int layer)
{
    (void)layer;
    return sceCdSearchFile(fp, name);
}

int func_00510960(int mode)
{
    (void)mode;
    return 2;
}

/* func_00566b08 is ROFS_SetDir(volume, dirlist) (rofs_if.c). Retail hands the "#DirLst#"
 * directory blob to the ROFS driver (the function table at 0x007B26F8, slot +0x40), which
 * installs it as that volume's file list, and returns 0 on success; with no driver it reports
 * error -203 through the ROFS error hook. The host VFS (vfs.c) already holds the complete disc
 * and override tree, so there is no per-volume list to install and the call always succeeds.
 * H_Cdvd_SelectDirectory spins until this returns 0, and the kwln init calls ignore the result. */
int func_00566b08(void *volume, const void *dirlist)
{
    (void)volume;
    (void)dirlist;
    return 0;
}


/* sceCdSeek (cdvd010.o, retail 0x00510D60): queues a seek to a sector and returns 1 when the drive took
 * the command. The host reads by LSN with no head to move, so the command always succeeds. */
int func_00510d60(unsigned int lsn)
{
    (void)lsn;
    return 1;
}

/* sceCdGetError (cdvd015.o, retail 0x0042F4B0): the same as sceCdGetError above, under the retail name
 * the CRI cd layer links to. */
int func_00510ef0(void)
{
    return sceCdGetError();
}
