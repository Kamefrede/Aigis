/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* Native ADXSTM, CRI's stream controller (subsystem "stm", nadx.h): the pool of 40 stream objects that read a file (a CVFS handle) sector by
 * sector into the free line of a stream joint, the input ring of an ADXT handle, and the controller's per-pass steps.
 *
 * A stream is PREP (1, bound but not started), EXEC (2, reading), END (3, every sector of its range is in the joint) or ERROR (4). Two kinds
 * share the pool: real-time streams (mode < 256: slots 0..7 by default) and normal ones (32 slots from 8). Each server pass, ExecServer
 * (under the SVM re-entrancy guard) runs the control step of every used stream; the control step carries out the requests other code left in
 * the object (open the file, release it, pause) and, for a started stream in EXEC, the transfer step:
 *   - a read in flight (rdflg) is polled through the CVFS handle: complete (CVFS state 1) moves the sectors it brought from the chunk taken at
 *     its start to the data line of the joint (the rest of the chunk back to the free line) and advances the position and the byte count; the
 *     end of the range, or the sector limit, ends the stream; the end-of-sector callback fires when the position reaches the end sector
 *     the caller asked for (a looping file seeks back from it); a CVFS error (3) hands the chunk back and counts a retry, the stream fails
 *     once the retry count passes `adxstmf_num_rtry` (-1: never);
 *   - with no read in flight, a started stream whose joint holds less than rd_min bytes beyond its capacity limit takes a chunk of up to rd_max
 *     bytes from the free line, cuts the request to the sectors that remain in the range, the chunk, the per-request limit and the sector limit,
 *     seeks the handle and asks CVFS for the sectors.
 * Object (0x60 bytes) offsets: see NadxStm. */
#include <stdint.h>
#include <string.h>

#include "cri_mem.h"
#include "nadx.h"
#include "p4pc/platform.h"

#define NADX_STM_INITCNT 0x00792BB8u   /* ADXSTM_Init nesting count */
#define NADX_STM_RTIM_OFST 0x00792BBCu /* adxstmf_rtim_ofst, _rtim_num, _nrml_ofst, _nrml_num are consecutive words from here */
#define NADX_STM_RTIM_NUM 0x00792BC0u
#define NADX_STM_NRML_OFST 0x00792BC4u
#define NADX_STM_NRML_NUM 0x00792BC8u
#define NADX_STM_GUARD 0x00792BCCu     /* ExecServer's re-entrancy flag */
#define NADX_STM_NUM_RTRY 0x00792BD0u  /* adxstmf_num_rtry */
#define NADX_STM_POOL 0x00792BD8u      /* adxstmf_obj[40] */
#define NADX_STM_DEBUG_ON 0x00793B08u  /* a debug switch word: when 1 the transfer step records what it started */
#define NADX_STM_DEBUG_A 0x007A0928u
#define NADX_STM_DEBUG_B 0x007A092Cu
#define STM_COUNT 40

enum { STM_PREP = 1, STM_EXEC = 2, STM_END = 3, STM_ERROR = 4 };
enum { CVFS_COMPLETE = 1, CVFS_ERROR = 3 };
#define SJ_FREE 0
#define SJ_DATA 1
#define SECTOR 2048

typedef struct {
    int8_t used;       /* 0x00 */
    int8_t stat;       /* 0x01 */
    int8_t rdflg;      /* 0x02 a read is in flight */
    int8_t realtime;   /* 0x03 */
    uint32_t sj;       /* 0x04 the joint, guest address */
    uint32_t fp;       /* 0x08 the CVFS handle (0: not open) */
    int32_t fofst;     /* 0x0c first sector of the range in the file */
    int32_t fsize;     /* 0x10 bytes in the range */
    int32_t nsct;      /* 0x14 sectors in the range */
    int32_t rd_max;    /* 0x18 the most bytes one chunk takes from the free line */
    int32_t rd_min;    /* 0x1c a read starts while the joint holds fewer than this beyond cap - ... (see exec) */
    int32_t nread;     /* 0x20 sectors the read in flight asked for (result of CVFS's request) */
    Ck ck;             /* 0x24 the chunk the read in flight fills */
    int32_t reqsct;    /* 0x2c the most sectors in one request */
    int32_t esct;      /* 0x30 the sector where the end-of-sector callback fires */
    int32_t stpos;     /* 0x34 bytes read so far */
    uint32_t eosfunc;  /* 0x38 guest code address: (object, esct) */
    uint32_t eosobj;   /* 0x3c */
    int32_t cap;       /* 0x40 the joint's capacity in bytes at bind time */
    int8_t stopreq;    /* 0x44 */
    int8_t startreq;   /* 0x45 */
    int8_t relreq;     /* 0x46 */
    int8_t flag47;     /* 0x47 */
    int8_t seekreq;    /* 0x48 */
    int8_t started;    /* 0x49 */
    int8_t pad4a[2];
    int32_t retry;     /* 0x4c failed reads in a row */
    uint32_t fname;    /* 0x50 the file to open when started: name, guest address */
    uint32_t dir;      /* 0x54 its directory list, guest address (0: the name is a device path) */
    int32_t pos;       /* 0x58 the next sector of the range to read */
    int32_t maxsct;    /* 0x5c the sector limit of the stream (0xfffff: none) */
} NadxStm;

_Static_assert(sizeof(NadxStm) == 0x60, "ADXSTM layout");

extern void func_00539818(void);   /* ADXCRS_Lock */
extern void func_00539830(void);   /* ADXCRS_Unlock */
extern void func_00545bf0(void);   /* the SVM lock around the controller's state */
extern void func_00545c08(void);   /* and its unlock */
extern int32_t func_00545c20(uint32_t flag);   /* test-and-set: 1 when the flag was clear */
extern void func_005465a0(void *stm);   /* ADXSTM_StopNw */
extern void func_0053e0b8(void);   /* ADXT_ExecFsSvr: one pass of the file servers */
extern void func_005463a8(void *stm, int32_t pos);   /* the locked position setter */
extern void func_00546770(void);   /* a controller error */
extern void func_0053ae60(const char *what, const char *why);
extern void SJ_SplitChunk(Ck *src, int32_t nbyte, Ck *a, Ck *b);

extern int32_t func_00556668(void *fp);                                    /* cvFsGetStat */
extern int32_t func_00556478(void *fp, int32_t off, int32_t whence);      /* cvFsSeek */
extern int32_t func_00556410(void *fp);                                    /* cvFsTell */
extern int32_t func_005564e0(void *fp, int32_t nsct, void *buf);          /* cvFsReqRd */
extern int32_t func_00556398(void *fp);                                    /* cvFsClose */
extern int32_t func_00556048(const char *name, void *dir, int32_t mode);  /* cvFsOpen */
extern int32_t func_005566d0(const char *name);                            /* the byte size of a file by name */

static NadxStm *pool(void)
{
    return P4_GPTR(NadxStm, NADX_STM_POOL);
}

static int32_t min32(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

/* ---------------------------------------------------------------- pool, creation, small setters */

/* ADXSTM_Init: the first caller clears the pool. */
int32_t func_00545c78(void)
{
    if (++P4_G32(NADX_STM_INITCNT) == 1)
        memset(pool(), 0, STM_COUNT * sizeof(NadxStm));
    return 1;
}

/* ADXSTMF_SetupHandleMember(stm, fp, fofst, fsize, sj): a stream over `fsize` bytes of an open file starting at sector fofst, into the joint.
 * rd_min, rd_max and the capacity are what the joint can hold (its free and its data bytes). */
int32_t func_00545d18(void *stm_, void *fp, int32_t fofst, int32_t fsize, void *sj)
{
    NadxStm *s = stm_;
    int32_t nsct = (fsize + SECTOR - 1) / SECTOR;

    func_00539818();
    if (fsize % SECTOR > 0)
        nsct = fsize / SECTOR + 1;
    else
        nsct = fsize / SECTOR;
    s->fp = P4_H2G(fp);
    s->fofst = fofst;
    s->reqsct = 512;
    s->maxsct = 0xfffff;
    s->esct = nsct;
    s->stat = STM_PREP;
    s->rdflg = 0;
    s->sj = P4_H2G(sj);
    s->fsize = fsize;
    s->nsct = nsct;
    s->pos = 0;
    if (sj != NULL) {
        int32_t cap = sj_num(sj, SJ_FREE) + sj_num(sj, SJ_DATA);

        s->rd_min = cap;
        s->cap = cap;
        s->rd_max = cap;
    }
    s->used = 1;
    s->stopreq = 0;
    func_00539830();
    return 0;
}

/* The first free stream of a range of the pool, set up over (fp, fofst, fsize, sj); NULL when the range is full. */
static NadxStm *create_in(uint32_t ofst_addr, uint32_t num_addr, void *fp, int32_t fofst, int32_t fsize, void *sj, int realtime)
{
    int32_t num = (int32_t)P4_G32(num_addr), i;
    NadxStm *s = NULL;

    if (num <= 0)
        return NULL;
    for (i = 0; i < num; i++) {
        s = pool() + (int32_t)P4_G32(ofst_addr) + i;
        if (s->used == 0)
            break;
    }
    if (i == num)
        return NULL;
    func_00545d18(s, fp, fofst, fsize, sj);
    s->realtime = (int8_t)realtime;
    return s;
}

int32_t func_00545e20(void *fp, int32_t fofst, int32_t fsize, void *sj)   /* ADXSTMF_CreateCvfsRt */
{
    return (int32_t)P4_H2G(create_in(NADX_STM_RTIM_OFST, NADX_STM_RTIM_NUM, fp, fofst, fsize, sj, 1));
}

int32_t func_00545ef8(void *fp, int32_t fofst, int32_t fsize, void *sj)   /* ADXSTMF_CreateCvfs */
{
    return (int32_t)P4_H2G(create_in(NADX_STM_NRML_OFST, NADX_STM_NRML_NUM, fp, fofst, fsize, sj, 0));
}

/* adxstm_Create(sj, mode): a real-time stream for modes below 256, else a normal one; the file is bound later. */
int32_t func_00546010(void *sj, int32_t mode)
{
    return mode < 256 ? func_00545e20(NULL, 0, 0, sj) : func_00545ef8(NULL, 0, 0, sj);
}

/* The next sector to read, no later than the end of the range. */
int32_t func_005463f0(void *stm, int32_t pos)
{
    NadxStm *s = stm;

    s->pos = pos < s->nsct ? pos : s->nsct;
    return s->pos;
}

/* adxstm_Stop: ask the stream to stop, then run the file servers until it is idle in PREP with no chunk in flight. A read in flight
 * completes at a timer (the next frame boundary), so between two passes the clock goes to the next timer: retail's spin, one pass per
 * timer instead of one per polled microsecond. */
int32_t func_00546668(void *stm)
{
    NadxStm *s = stm;

    func_005465a0(s);
    for (;;) {
        func_0053e0b8();
        if (s->stat == STM_PREP && s->ck.data == 0)
            return 0;
        p4pc_poll_until_next_timer();
    }
}

/* adxstm_SetEos(stm, nsct): the end-of-sector callback's sector (a negative number: the end of the range). */
int32_t func_00546758(void *stm, int32_t nsct)
{
    NadxStm *s = stm;

    s->esct = nsct < 0 ? s->nsct : nsct;
    return s->esct;
}

/* adxstm_SetBufSize(stm, rd_min, rd_max) */
int32_t func_00546ff8(void *stm, int32_t rd_min, int32_t rd_max)
{
    NadxStm *s = stm;

    s->rd_max = rd_max;
    s->rd_min = rd_min;
    return 1;
}

/* ---------------------------------------------------------------- a pass */

/* A failed read: count it; past adxstmf_num_rtry (negative: never) the stream is in ERROR. */
static void count_retry(NadxStm *s)
{
    int32_t limit = (int32_t)P4_G32(NADX_STM_NUM_RTRY);

    p3nat_cover("ADXSTM: a failed read counted");
    if (limit >= 0 && limit < s->retry) {
        p3nat_cover("ADXSTM: retries exhausted, stream in error");
        s->stat = STM_ERROR;
        return;
    }
    if (s->retry <= 0x7ffffffe)
        s->retry++;
}

/* Start the next read of a started stream in EXEC with none in flight. */
static void start_read(NadxStm *s)
{
    void *sj = P4_G2H(s->sj);
    void *fp = P4_G2H(s->fp);
    Ck ck;
    int32_t n;

    s->ck.data = 0;
    s->rdflg = 1;
    s->ck.len = 0;
    func_00545c08();
    if (s->stopreq == 1 || s->seekreq == 1) {
        p3nat_cover("ADXSTM: read not started, a stop or seek is pending");
        s->rdflg = 0;
        return;
    }
    if (s->nsct == 0) {
        p3nat_cover("ADXSTM: empty range ends at once");
        s->rdflg = 0;
        s->stat = STM_END;
        s->nread = 0;
        return;
    }
    if (s->sj == 0 || *(uint32_t *)sj == 0) {
        p3nat_cover("ADXSTM: no joint, controller error");
        s->rdflg = 0;
        func_00546770();
        return;
    }
    if (!(s->cap - sj_num(sj, SJ_FREE) < s->rd_min)) {
        s->rdflg = 0;
        return;
    }
    sj_get(sj, SJ_FREE, s->rd_max, &ck);
    n = min32(ck.len / SECTOR, s->esct - s->pos);
    n = min32(n, s->nsct - s->pos);
    n = n < s->reqsct ? n : s->reqsct;
    func_00556478(fp, s->fofst + s->pos, 0);
    if (P4_G32(NADX_STM_DEBUG_ON) == 1) {
        P4_G32(NADX_STM_DEBUG_A) = 1;
        P4_G8(NADX_STM_DEBUG_B) = s->realtime == 1 ? 0 : 1;
    }
    if (s->maxsct != 0xfffff) {
        p3nat_cover("ADXSTM: read cut to the sector limit");
        n = min32(n, s->maxsct - s->stpos / SECTOR);
    }
    n = func_005564e0(fp, n, P4_G2H(ck.data));
    s->ck.len = ck.len;
    s->ck.data = ck.data;
    s->nread = n;
    if (n > 0)
        return;
    p3nat_cover("ADXSTM: nothing requested, the chunk goes back");
    /* nothing could be requested: the chunk goes back */
    sj_unget(sj, SJ_FREE, &s->ck);
    s->ck.data = 0;
    s->ck.len = 0;
    s->rdflg = 0;
    if (func_00556668(fp) == CVFS_ERROR)
        count_retry(s);
}

/* The per-stream step of the transfer: poll the read in flight, else start the next. */
static void exec(NadxStm *s)
{
    void *sj = P4_G2H(s->sj);
    void *fp = P4_G2H(s->fp);
    int32_t cvstat = func_00556668(fp);

    func_00545bf0();
    if (s->rdflg == 1) {
        if (cvstat == CVFS_COMPLETE) {
            Ck done, rest;
            int32_t bytes = s->nread << 11, nsct = s->nsct;

            s->rdflg = 0;
            func_00545c08();
            SJ_SplitChunk(&s->ck, bytes, &done, &rest);
            sj_put(sj, SJ_DATA, &done);
            sj_unget(sj, SJ_FREE, &rest);
            s->stpos += bytes;
            s->ck.data = 0;
            s->pos += s->nread;
            s->ck.len = 0;
            if (s->pos == s->esct && s->eosfunc != 0) {
                void (*eos)(void *, int32_t) = p4_fn_g2h_sig(s->eosfunc, P4_SIG(2, 0, 1, 0, 0, 0, 0, 0));

                p3nat_cover("ADXSTM: end-of-sector callback");
                eos(P4_G2H(s->eosobj), s->esct);
            }
            if (!(s->pos < nsct)) {
                p3nat_cover("ADXSTM: end of the range");
                s->stat = STM_END;
            } else if ((uint32_t)s->stpos >> 11 >= (uint32_t)s->maxsct && (uint32_t)s->maxsct <= 0xffffeu) {
                p3nat_cover("ADXSTM: end at the sector limit");
                s->stat = STM_END;
            }
            s->retry = 0;
        } else if (cvstat == CVFS_ERROR) {
            p3nat_cover("ADXSTM: CVFS read error");
            s->rdflg = 0;
            func_00545c08();
            sj_unget(sj, SJ_FREE, &s->ck);
            s->ck.data = 0;
            s->ck.len = 0;
            count_retry(s);
        } else {
            func_00545c08();
        }
    }
    if (s->stat == STM_ERROR)
        return;
    if (s->rdflg != 0)
        return;
    start_read(s);
}

/* adxstmf_stat_exec: one control step of a stream. While a read is in flight only the transfer step runs. Otherwise the requests left in the
 * object are carried out: a seek request (seekreq) puts a stream that was ended back in PREP (unless flag47); a release request closes the
 * file; a start request opens the file the stream was bound to (a failure is ERROR), measures it, clips the range to the file and rewinds. A
 * started stream in EXEC then takes its transfer step. */
int32_t func_00546bb0(void *stm)
{
    NadxStm *s = stm;

    if (s->rdflg == 0) {
        if (s->seekreq == 1) {
            int8_t keep = s->flag47;

            s->seekreq = 0;
            p3nat_cover("ADXSTM: seek request");
            if (keep == 0)
                s->stat = STM_PREP;
        }
        if (s->relreq == 1) {
            if (s->fp != 0) {
                void *fp = P4_G2H(s->fp);

                p3nat_cover("ADXSTM: file released");
                s->fp = 0;
                func_00556398(fp);
            }
            s->relreq = 0;
            s->started = 0;
        }
        func_00545bf0();
        if (s->startreq == 1) {
            s->started = 1;
            func_00545c08();
            if (s->fp == 0) {
                uint32_t gfp = (uint32_t)func_00556048(P4_G2H(s->fname), P4_G2H(s->dir), 0);
                void *fp = P4_G2H(gfp);

                s->fp = gfp;
                if (gfp == 0) {
                    p3nat_cover("ADXSTM: the file could not be opened");
                    func_0053ae60((const char *)P4_G2H(0x007C26C0u), (const char *)P4_G2H(s->fname));
                    s->stat = STM_ERROR;
                    s->startreq = 0;
                    s->started = 0;
                    return STM_ERROR;
                }
                {
                    int32_t nsct, bytes;

                    func_00556478(fp, 0, 2);
                    nsct = func_00556410(fp);
                    bytes = nsct << 11;
                    p3nat_cover("ADXSTM: file opened and measured");
                    if (s->dir == 0)
                        bytes = func_005566d0(P4_G2H(s->fname));
                    func_00556478(fp, 0, 0);
                    if (s->fsize == 0x7ffff800) {
                        s->fsize = bytes;
                        s->nsct = nsct;
                    }
                    if (nsct < s->fofst)
                        s->fofst = nsct;
                    if (nsct < s->nsct + s->fofst) {
                        p3nat_cover("ADXSTM: range clipped to the file");
                        s->nsct = nsct - s->fofst;
                        s->fsize = s->nsct << 11;
                    }
                    func_005463a8(s, 0);
                    s->startreq = 0;
                }
            }
        } else {
            func_00545c08();
        }
        if (s->flag47 == 1)
            s->flag47 = 0;
    }
    if (s->stat == STM_EXEC && s->started == 1)
        exec(s);
    return s->stat;
}

/* ADXSTM_ExecServer: the control step of every used stream, once at a time (the SVM test-and-set guards re-entry). */
int32_t func_00546db8(void)
{
    int i;

    if (!func_00545c20(NADX_STM_GUARD))
        return 0;
    for (i = 0; i < STM_COUNT; i++) {
        NadxStm *s = pool() + i;

        if (s->used == 1)
            func_00546bb0(s);
    }
    P4_G32(NADX_STM_GUARD) = 0;
    return 0;
}

/* The per-stream exec as its own retail entry (0x00546788). */
int32_t func_00546788(void *stm)
{
    exec(stm);
    return 0;
}
