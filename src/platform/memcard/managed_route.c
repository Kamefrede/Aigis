/* Routing of the game's memory-card operations into the managed namespace (order 1 lane C1a; docs/p3/MANAGED-SAVES.md).
 * Compiled only with -DP3_MODSAVE_INTERNAL=ON. ps2_memcard.c hands every libmc2 operation here first when p4_mcm_active().
 *
 * Active when this run's plan is an ARMED dev or proof one (p3gate_armed() and the admitted P4PC_MODS_PROFILE: Off, a refusal and
 * safe mode clear it), so an ordinary start, a player run and a safe-mode run never come here. Then the game sees ONLY the
 * managed card: <save root>/orpheus-managed/v1/<key>/mc0 (key = P4PC_MODS_MANAGED_SAVE when it is a canonical key, else the
 * profile). The ordinary card is not read, created, recovered or written (dev/proof runs never write ordinary slots).
 *
 * Route by intent: the game's MKDIR of a slot folder opens the transaction (recovery, then the pending journal, then the private
 * generation folder: staging exists BEFORE the folder the game asked for); CREATE and WRITE of the data file and both icons go
 * into it; the write that completes the exact file set seals and publishes, and only then does that write's completion (the game's
 * final poll) report success. A routing miss is a refused operation, never a raw fallback. SaveG (Answer), the alternate ids and
 * other games' folders are refused. Reads are served from a verified generation only; a full read of the data file is the load
 * (participants validated first, committed only when everything verified). */
#include "managed_pair.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MCM_FAIL(e) ((int32_t)(0x81010000u | ((unsigned)(e) & 0xFFFFu)))

static int sDecided, sActive, sOpen;
static Mpr sMpr;
static char sKey[MPR_PROFILE_MAX + 1];
static unsigned sSaves, sLoads, sRefusals;

/* ---- the dummy participants (test records; internal builds only) ---- */
typedef struct Witness { uint64_t base, saved; } Witness;
static Witness sWitness;
static int w_capture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    Witness *w = self;
    uint64_t v = w->base + w->saved + 1;
    (void)use;
    if (cap < 12) return -1;
    memcpy(out, "SAV1", 4);
    for (unsigned i = 0; i < 8; i++) out[4 + i] = (uint8_t)(v >> (8 * i));
    *len = 12;
    return 0;
}
static const char *w_validate(void *self, const char *use, const uint8_t *in, size_t n)
{
    (void)self; (void)use;
    return n == 12 && !memcmp(in, "SAV1", 4) ? NULL : "PART_INVALID";
}
static void w_commit(void *self, const uint8_t *in, size_t n)
{
    Witness *w = self;
    uint64_t v = 0;
    (void)n;
    for (unsigned i = 0; i < 8; i++) v |= (uint64_t)in[4 + i] << (8 * i);
    w->base = v;
    w->saved = 0;
}
static int b_capture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    static const char text[] = "orpheus c1a internal build";
    (void)self; (void)use;
    if (cap < sizeof text - 1) return -1;
    memcpy(out, text, sizeof text - 1);
    *len = sizeof text - 1;
    return 0;
}
static const char *b_validate(void *self, const char *use, const uint8_t *in, size_t n) { (void)self; (void)use; (void)in; return n <= 256 ? NULL : "PART_INVALID"; }
static void b_commit(void *self, const uint8_t *in, size_t n) { (void)self; (void)in; (void)n; }

static PcParticipant prec(const char *owner, int required, uint64_t budget)
{
    PcParticipant p;
    memset(&p, 0, sizeof p);
    snprintf(p.owner, sizeof p.owner, "%s", owner);
    p.version = 1;
    p.required = required;
    p.uses = 2;
    snprintf(p.use[0], sizeof p.use[0], "exact_load");
    p.maxBytes[0] = budget;
    snprintf(p.use[1], sizeof p.use[1], "managed_save");
    p.maxBytes[1] = budget;
    return p;
}

static uint64_t native_nonce(void *u)
{
    static uint64_t counter;
    (void)u;
    return (p4_os_now_ns() & ~(uint64_t)0xfff) | (++counter & 0xfff);
}

static void say(const char *fmt, const char *a, unsigned x, unsigned y)
{
    fprintf(stderr, "p3pc: managed save: ");
    fprintf(stderr, fmt, a, x, y);
    fputc('\n', stderr);
}
static void refused(const char *op, const P3Refusal *r)
{
    char t[300], adv[600];
    sRefusals++;
    p3_refusal_text(r, t, sizeof t);
    fprintf(stderr, "p3pc: managed save: %s %s\n", op, t);
    if (!strcmp(op, "load") || !strcmp(op, "list")) {
        mpr_refusal_advice(r, adv, sizeof adv);
        fprintf(stderr, "p3pc: managed save: %s\n", adv);
    }
}

/* the gate (modgate.c): 1 when it armed this run's plan; the profile request survives in the environment only when the gate admitted it
 * (a fix branch: a request the launch cannot have refuses the whole set and clears it; proof needs the harness's capability) */
int p3gate_armed(void);

int p4_mcm_active(void)
{
    if (!sDecided) {
        const char *p = getenv("P4PC_MODS_PROFILE"), *k = getenv("P4PC_MODS_MANAGED_SAVE");
        sDecided = 1;
        if (p && (!strcmp(p, "dev") || !strcmp(p, "proof")) && p3gate_armed()) {
            sActive = 1;
            snprintf(sKey, sizeof sKey, "%s", p);
            if (k && *k && mw_key_ok(k, strlen(k)) && strlen(k) <= MPR_PROFILE_MAX) snprintf(sKey, sizeof sKey, "%s", k);
        } else if (k && *k) {
            fprintf(stderr, "p3pc: managed save: P4PC_MODS_MANAGED_SAVE ignored: managed saves exist for dev and proof plans only (internal build)\n");
        }
    }
    return sActive;
}

static const char *saveRoot(void)
{
    const char *env = p4_host_getenv("P4PC_SAVE_DIR");
    return env && *env ? env : "p4pc_save";
}

/* the card: the namespace, the participants, recovery of every slot before any managed access */
int p4_mcm_open(int port)
{
    char root[MPR_PATH_CAP];
    P3Refusal why;
    if (port != 0) return -1;                       /* the managed namespace has one card (mc0) */
    if (!sOpen) {
        MprOps w = {w_capture, w_validate, w_commit, &sWitness}, b = {b_capture, b_validate, b_commit, NULL};
        PcParticipant pw = prec("orpheus.test.saves", 1, 64), pb = prec("orpheus.test.build", 0, 256);
        /* not p4_os_extended_path: the pair joins its paths with '/', which a Windows \\?\ path does not accept */
        if (snprintf(root, sizeof root, "%s", saveRoot()) >= (int)sizeof root) return -1;
        p4_os_mkdir(root);
        if (mpr_init(&sMpr, mpr_fs_native(), root, sKey, native_nonce, NULL, &why) || mpr_register(&sMpr, &pw, &w, &why) ||
            mpr_register(&sMpr, &pb, &b, &why) || mpr_seal(&sMpr, &why)) {
            refused("open", &why);
            return -1;
        }
        sOpen = 1;
        fprintf(stderr, "p3pc: managed save: namespace %s (internal build; the ordinary card is not used)\n", sMpr.root);
    }
    if (mpr_in_txn(&sMpr)) say("open: the unfinished save -> %s", mpr_abort(&sMpr), 0, 0);
    if (mpr_recover_card(&sMpr, "mc0", &why)) refused("recover", &why);      /* a refused slot stays preserved and refused */
    return 0;
}

/* splits a game path (absolute, or relative to the socket's folder) into the slot folder and the file ("" = the folder) */
static int split(const char *cwd, const char *name, char folder[40], const char **file)
{
    const char *slash;
    size_t n;
    if (!name) return -1;
    if (name[0] != '/' && cwd && *cwd) {
        /* relative to the socket's slot folder */
        if (strlen(cwd) >= 40 || strchr(name, '/')) return -1;
        snprintf(folder, 40, "%s", cwd);
        *file = name;
        return 0;
    }
    if (name[0] == '/') name++;                    /* at the card root: absolute and root-relative names are the same */
    slash = strchr(name, '/');
    n = slash ? (size_t)(slash - name) : strlen(name);
    if (n >= 40) return -1;
    memcpy(folder, name, n);
    folder[n] = '\0';
    *file = slash ? slash + 1 : "";
    if (strchr(*file, '/')) return -1;
    return 0;
}

static int slot_of(const char *folder, unsigned *index, const char *op)
{
    static unsigned told;
    if (!mpr_slot_of(folder, index)) return 0;
    if (folder[0] && told < 8) {
        told++;
        fprintf(stderr, "p3pc: managed save: %s of '%s' refused: only Journey slots (BASLUS-21621Save0..15) are managed in this build\n", op, folder);
    }
    return -1;
}

static void dir_entry(void *result, const char *base, uint32_t size, int isDir)
{
    uint8_t *e = result;
    time_t t = time(NULL);
    const struct tm *tmv = gmtime(&t);
    memset(e, 0, 64);
    if (tmv)
        for (unsigned k = 0; k < 2; k++) {
            e[k * 8 + 1] = (uint8_t)tmv->tm_sec; e[k * 8 + 2] = (uint8_t)tmv->tm_min; e[k * 8 + 3] = (uint8_t)tmv->tm_hour;
            e[k * 8 + 4] = (uint8_t)tmv->tm_mday; e[k * 8 + 5] = (uint8_t)(tmv->tm_mon + 1);
            e[k * 8 + 6] = (uint8_t)((tmv->tm_year + 1900) & 0xFF); e[k * 8 + 7] = (uint8_t)((tmv->tm_year + 1900) >> 8);
        }
    memcpy(e + 0x10, &size, 4);
    {
        uint16_t attr = isDir ? 0x8427 : 0x8497;
        memcpy(e + 0x14, &attr, 2);
    }
    strncpy((char *)e + 0x1E, base, 31);
}

static int file_index(unsigned idx, const char *file)
{
    char data[40];
    snprintf(data, sizeof data, "BASLUS-21621Save%u", idx);
    if (!strcmp(file, data)) return 0;
    if (!strcmp(file, "icon.ico")) return 1;
    if (!strcmp(file, "icon.sys")) return 2;
    return -1;
}

int32_t p4_mcm_search(const char *cwd, const char *name, void *result)
{
    char folder[40];
    const char *file;
    unsigned idx;
    MprPairInfo info;
    P3Refusal why;
    int f;
    if (split(cwd, name, folder, &file) || !folder[0]) return MCM_FAIL(ENOENT);
    if (slot_of(folder, &idx, "search")) return MCM_FAIL(ENOENT);
    if (mpr_in_txn(&sMpr)) return MCM_FAIL(ENOENT);          /* nothing outside the save sequence while it runs */
    if (mpr_status(&sMpr, "mc0", idx, &info, &why)) { refused("list", &why); return MCM_FAIL(ENOENT); }
    if (!info.present) return MCM_FAIL(ENOENT);
    if (!*file) { if (result) dir_entry(result, folder, 0, 1); return 0; }
    f = file_index(idx, file);
    if (f < 0) return MCM_FAIL(ENOENT);
    if (result) dir_entry(result, file, (uint32_t)info.fileLen[f], 0);
    return 0;
}

int32_t p4_mcm_chdir(const char *cwd, const char *name, char *newCwd, size_t cap)
{
    char folder[40];
    const char *file;
    unsigned idx;
    MprPairInfo info;
    P3Refusal why;
    if (!name || !name[0] || !strcmp(name, "/")) { newCwd[0] = '\0'; return 0; }
    if (split(cwd, name, folder, &file) || *file || slot_of(folder, &idx, "chdir")) return MCM_FAIL(ENOENT);
    if (mpr_status(&sMpr, "mc0", idx, &info, &why) || !info.present) return MCM_FAIL(ENOENT);
    snprintf(newCwd, cap, "%s", folder);
    return 0;
}

int32_t p4_mcm_read(const char *cwd, const char *name, void *buf, uint32_t offset, uint32_t size)
{
    char folder[40];
    const char *file;
    unsigned idx;
    MprLoad l;
    P3Refusal why;
    int f, full;
    size_t got;
    if (split(cwd, name, folder, &file) || !*file || slot_of(folder, &idx, "read")) return MCM_FAIL(ENOENT);
    if (mpr_in_txn(&sMpr)) say("read: the unfinished save -> %s", mpr_abort(&sMpr), 0, 0);   /* a declined overwrite etc. */
    f = file_index(idx, file);
    if (f < 0) return MCM_FAIL(ENOENT);
    /* every byte handed to the game comes from a verified pair whose participants validated */
    if (mpr_prepare_load(&sMpr, "mc0", idx, &l, &why)) {
        if (strcmp(why.code, "NO_PAIR")) refused("load", &why);   /* an empty managed slot is just an empty slot to the list */
        return MCM_FAIL(strcmp(why.code, "NO_PAIR") ? EIO : ENOENT);
    }
    full = f == 0 && offset == 0 && size >= l.len[0];
    if (offset >= l.len[f]) got = 0;
    else { got = l.len[f] - offset; if (got > size) got = size; memcpy(buf, l.file[f] + offset, got); }
    if (full) {
        /* the load: the participants are committed once, in sealed order (C1a commits at the verified read; the game-owned apply
         * barrier, datApplySaveImage, is C1b/X22) */
        mpr_apply(&sMpr, &l);
        sLoads++;
        say("loaded slot %s%u generation %u", "", idx, (unsigned)l.info.generation);
    }
    mpr_load_free(&l);
    return (int32_t)got;
}

int32_t p4_mcm_mkdir(const char *cwd, const char *name)
{
    char folder[40];
    const char *file;
    unsigned idx;
    P3Refusal why;
    if (split(cwd, name, folder, &file) || *file || slot_of(folder, &idx, "save")) return MCM_FAIL(EIO);
    if (mpr_in_txn(&sMpr)) {
        if (sMpr.index == idx) return sMpr.old.present ? MCM_FAIL(EEXIST) : 0;      /* a retried MKDIR of the same save */
        say("mkdir: the unfinished save -> %s", mpr_abort(&sMpr), 0, 0);
    }
    if (mpr_begin(&sMpr, "mc0", idx, MPR_ANY_GENERATION, &why)) { refused("save", &why); return MCM_FAIL(strcmp(why.code, "NOSPACE") ? EIO : ENOSPC); }
    return sMpr.old.present ? MCM_FAIL(EEXIST) : 0;
}

static int in_save(const char *cwd, const char *name, unsigned *idx, const char **file, char folder[40])
{
    if (split(cwd, name, folder, file) || !**file || slot_of(folder, idx, "save")) return -1;
    if (!mpr_in_txn(&sMpr) || sMpr.index != *idx) return -1;
    return 0;
}

int32_t p4_mcm_create(const char *cwd, const char *name)
{
    char folder[40];
    const char *file;
    unsigned idx;
    P3Refusal why;
    int r;
    if (in_save(cwd, name, &idx, &file, folder)) {
        P3Refusal miss;
        p3_refuse(&miss, "ROUTE_MISS", "state", "create", "", "an open managed save", "none");
        refused("save", &miss);
        return MCM_FAIL(EIO);
    }
    r = mpr_route_create(&sMpr, file, &why);
    if (r < 0) { refused("save", &why); mpr_abort(&sMpr); return MCM_FAIL(strcmp(why.code, "NOSPACE") ? EIO : ENOSPC); }
    return r ? MCM_FAIL(EEXIST) : 0;
}

int32_t p4_mcm_write(const char *cwd, const char *name, const void *data, uint32_t offset, uint32_t size)
{
    char folder[40];
    const char *file;
    unsigned idx;
    P3Refusal why;
    int r;
    if (in_save(cwd, name, &idx, &file, folder)) {
        P3Refusal miss;
        p3_refuse(&miss, "ROUTE_MISS", "state", "write", "", "an open managed save", "none");
        refused("save", &miss);
        return MCM_FAIL(EIO);
    }
    if (mpr_route_write(&sMpr, file, offset, data, size, &why)) {
        refused("save", &why);
        mpr_abort(&sMpr);
        return MCM_FAIL(strcmp(why.code, "NOSPACE") ? EIO : ENOSPC);
    }
    if (!mpr_complete(&sMpr)) return (int32_t)size;
    /* the last file of the set: publish now; this write's completion is the game's final poll */
    r = mpr_publish(&sMpr, getenv("P4PC_MODS_MANAGED_SAVE_TEST_STOP"), &why);
    if (r == 0) {
        sWitness.saved++;
        sSaves++;
        {
            char m[17];
            static const char hx[] = "0123456789abcdef";
            for (unsigned i = 0; i < 8; i++) { m[2 * i] = hx[sMpr.old.manifest[i] >> 4]; m[2 * i + 1] = hx[sMpr.old.manifest[i] & 15]; }
            m[16] = '\0';
            fprintf(stderr, "p3pc: managed save: published slot %u generation %u manifest %s (pair + %u participant parts)\n", idx,
                    (unsigned)sMpr.old.generation, m, sMpr.nreg);
        }
        return (int32_t)size;
    }
    if (r == 1) {
        /* test hook (P4PC_MODS_MANAGED_SAVE_TEST_STOP=<edge>): the process dies right after that edge */
        fprintf(stderr, "p3pc: managed save: test stop after the %s edge: exiting now\n", getenv("P4PC_MODS_MANAGED_SAVE_TEST_STOP"));
        fflush(stderr);
        _Exit(3);
    }
    refused("save", &why);
    if (r == -2) {
        fprintf(stderr, "p3pc: managed save: the save was decided but not confirmed; the next card access finishes it\n");
        mpr_abort(&sMpr);
    }
    return MCM_FAIL(strcmp(why.code, "NOSPACE") ? EIO : ENOSPC);
}

int32_t p4_mcm_format(void)
{
    P3Refusal r;
    p3_refuse(&r, "UNSUPPORTED", "state", "format", "", "", "");
    refused("format", &r);
    return MCM_FAIL(EIO);
}

void p4_mcm_report(void)
{
    if (sActive) fprintf(stderr, "p3pc: managed save: %u published, %u loaded, %u refused\n", sSaves, sLoads, sRefusals);
}
