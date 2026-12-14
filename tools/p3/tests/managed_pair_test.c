/* Host test of the managed save pair (src/platform/memcard/managed_pair.c; docs/p3/MANAGED-SAVES.md): the crash matrix of REVIEW
 * §7.1 on the real file system of the target, through a fault-injecting wrapper of the native primitives.
 *
 *   managed_pair_test [workdir]      prints a deterministic transcript (compared across targets and with the golden file) and
 *                                    "managed_pair_test: ok (N checks, 0 failed)" or a FAIL line per failed check; exit 0 = ok.
 *
 * Faults: a KILL (the process dies: the op is not done, nothing after it runs, the lock dies with it), a TORN kill (a write puts
 * half its bytes down, then the process dies), NOSPC (the op fails with ENOSPC, a write after half its bytes), EIO (the op fails,
 * nothing done) and FULL (the disk is full from that op on: every op that needs space fails, removals work), injected at EVERY mutating operation (mkdir, create, write, file flush, folder flush, replace, remove, rmdir) of
 * a save, with and without an old pair; kills also at every operation of the recovery that follows. Invariant after recovery:
 * the slot holds exactly the old pair or exactly the new pair (every byte of the image, both icons and every participant part, and
 * the generation), never a mix, nothing else in the slot folder, and the ordinary card is byte-identical. A save the game was told
 * succeeded is always the new pair; a save that failed before its decision is always the old pair. */
#include "managed_pair.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned g_checks, g_failed;
static FILE *g_tx;                      /* the transcript (stdout) */
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static void tx(const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    vfprintf(g_tx, fmt, a);
    va_end(a);
    fputc('\n', g_tx);
}

/* ------------------------------------------------------------------ the fault-injecting file system */
enum { F_NONE, F_KILL, F_TORN, F_NOSPC, F_EIO, F_FULL };
static const char *const kModes[] = {"none", "kill", "torn", "nospc", "eio", "full"};
typedef struct Fault {
    const MprFs *base;
    int mode;
    unsigned at;            /* the mutating op that fails (1-based); 0 = none */
    unsigned count;         /* mutating ops seen */
    int killed, fired;
} Fault;
static Fault g_fault;
static int f_dead(void) { if (g_fault.killed) { errno = EIO; return 1; } return 0; }
/* 1 = this mutating op is the faulted one (errno set); the op decides what part of itself still happens */
static int f_hit_kind(int grows)
{
    g_fault.count++;
    /* FULL: the disk is full from op `at` on: everything that needs space fails, removals still work */
    if (g_fault.mode == F_FULL) {
        if (g_fault.count < g_fault.at || !grows) return 0;
        g_fault.fired = 1;
        errno = ENOSPC;
        return 1;
    }
    if (g_fault.mode == F_NONE || g_fault.count != g_fault.at) return 0;
    g_fault.fired = 1;
    if (g_fault.mode == F_KILL || g_fault.mode == F_TORN) g_fault.killed = 1;
    errno = g_fault.mode == F_NOSPC ? ENOSPC : EIO;
    return 1;
}
static int f_hit(void) { return f_hit_kind(1); }
static int w_kind(void *s, const char *p) { (void)s; if (f_dead()) return -1; return g_fault.base->kind(g_fault.base->self, p); }
static int w_mkdir(void *s, const char *p) { (void)s; if (f_dead() || f_hit()) return -1; return g_fault.base->mkdir(g_fault.base->self, p); }
static int w_create(void *s, const char *p) { (void)s; if (f_dead() || f_hit()) return -1; return g_fault.base->create(g_fault.base->self, p); }
static int w_write_at(void *s, const char *p, uint64_t off, const void *b, size_t n)
{
    (void)s;
    if (f_dead()) return -1;
    if (f_hit()) {
        int e = errno;
        if ((g_fault.mode == F_TORN || g_fault.mode == F_NOSPC || (g_fault.mode == F_FULL && g_fault.count == g_fault.at)) && n > 1) g_fault.base->write_at(g_fault.base->self, p, off, b, n / 2);
        errno = e;
        return -1;
    }
    return g_fault.base->write_at(g_fault.base->self, p, off, b, n);
}
static int w_read(void *s, const char *p, void *b, size_t c, size_t *n) { (void)s; if (f_dead()) return -1; return g_fault.base->read(g_fault.base->self, p, b, c, n); }
static int w_sync_file(void *s, const char *p) { (void)s; if (f_dead() || f_hit()) return -1; return g_fault.base->sync_file(g_fault.base->self, p); }
static int w_sync_dir(void *s, const char *p) { (void)s; if (f_dead() || f_hit()) return -1; return g_fault.base->sync_dir(g_fault.base->self, p); }
static int w_replace(void *s, const char *a, const char *b) { (void)s; if (f_dead() || f_hit()) return -1; return g_fault.base->replace(g_fault.base->self, a, b); }
static int w_remove(void *s, const char *p) { (void)s; if (f_dead() || f_hit_kind(0)) return -1; return g_fault.base->remove(g_fault.base->self, p); }
static int w_rmdir(void *s, const char *p) { (void)s; if (f_dead() || f_hit_kind(0)) return -1; return g_fault.base->rmdir(g_fault.base->self, p); }
static int w_list(void *s, const char *p, void (*v)(const char *, void *), void *u) { (void)s; if (f_dead()) return -1; return g_fault.base->list(g_fault.base->self, p, v, u); }
static int w_lock(void *s, const char *p, uintptr_t t[2]) { (void)s; if (f_dead()) return -1; return g_fault.base->lock(g_fault.base->self, p, t); }
static void w_unlock(void *s, uintptr_t t[2]) { (void)s; g_fault.base->unlock(g_fault.base->self, t); }
static const MprFs kFaultFs = {NULL, w_kind, w_mkdir, w_create, w_write_at, w_read, w_sync_file, w_sync_dir, w_replace, w_remove, w_rmdir, w_list, w_lock, w_unlock};
static void fault_set(int mode, unsigned at) { g_fault.base = mpr_fs_native(); g_fault.mode = mode; g_fault.at = at; g_fault.count = 0; g_fault.killed = g_fault.fired = 0; }

/* ------------------------------------------------------------------ test file helpers (only inside the test's own work folder) */
static char g_work[1024];
static const char *g_argv0;
typedef struct Names { char name[64][128]; unsigned n; } Names;
static void collect(const char *name, void *user)
{
    Names *s = user;
    if (!strcmp(name, ".") || !strcmp(name, "..") || s->n >= 64) return;
    snprintf(s->name[s->n++], sizeof s->name[0], "%s", name);
}
static void sort_names(Names *s)
{
    for (unsigned a = 1; a < s->n; a++)
        for (unsigned b = a; b > 0 && strcmp(s->name[b - 1], s->name[b]) > 0; b--) {
            char t[128];
            memcpy(t, s->name[b - 1], sizeof t); memcpy(s->name[b - 1], s->name[b], sizeof t); memcpy(s->name[b], t, sizeof t);
        }
}
static void rm_tree(const char *path)
{
    Names s;
    memset(&s, 0, sizeof s);
    if (p4_os_is_dir_nofollow(path)) {
        p4_os_list_dir(path, collect, &s);
        for (unsigned i = 0; i < s.n; i++) {
            char c[1024];
            snprintf(c, sizeof c, "%s/%s", path, s.name[i]);
            rm_tree(c);
        }
        p4_os_rmdir(path);
    } else if (p4_os_is_file_nofollow(path)) {
        p4_host_remove(path);
    }
}
static void mkdirs(const char *path)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", path);
    for (char *q = p + 1; *q; q++) if (*q == '/') { *q = '\0'; p4_os_mkdir(p); *q = '/'; }
    p4_os_mkdir(p);
}
static int put_file(const char *path, const void *b, size_t n)
{
    FILE *f = p4_host_fopen(path, "wb");
    int bad;
    if (!f) return -1;
    bad = fwrite(b, 1, n, f) != n;
    if (fclose(f)) bad = 1;
    return bad ? -1 : 0;
}
static size_t get_file(const char *path, uint8_t *b, size_t cap)
{
    FILE *f = p4_os_fopen_rb(path);
    size_t n;
    if (!f) return (size_t)-1;
    n = fread(b, 1, cap, f);
    fclose(f);
    return n;
}
/* a digest of a whole tree: names, kinds and bytes, sorted */
static void tree_hash_into(MwWriter *w, const char *path, uint8_t *buf)
{
    Names s;
    memset(&s, 0, sizeof s);
    p4_os_list_dir(path, collect, &s);
    sort_names(&s);
    for (unsigned i = 0; i < s.n; i++) {
        char c[1024], k[64];
        uint8_t h[32];
        snprintf(c, sizeof c, "%s/%s", path, s.name[i]);
        mw_rec_begin(w);
        if (p4_os_is_dir_nofollow(c)) {
            mw_fk(w, "kind", "dir");
            mw_key(w, "sub");
            mw_seq_begin(w);
            tree_hash_into(w, c, buf);
            mw_seq_end(w);
        } else {
            size_t n = get_file(c, buf, 1u << 20);
            mw_digest(buf, n == (size_t)-1 ? 0 : n, h);
            mw_fhash(w, "hash", h);
            mw_fk(w, "kind", "file");
        }
        /* names are hashed, not keyed (game names have upper case) */
        mw_digest(s.name[i], strlen(s.name[i]), h);
        snprintf(k, sizeof k, "name");
        mw_fhash(w, k, h);
        mw_rec_end(w);
    }
}
static void tree_hash(const char *path, uint8_t out[32])
{
    static uint8_t doc[1u << 20];
    uint8_t *buf = malloc(1u << 20);
    MwWriter w;
    size_t len = 0;
    mw_begin(&w, doc, sizeof doc, "test.tree", 1);
    mw_key(&w, "entries");
    mw_seq_begin(&w);
    tree_hash_into(&w, path, buf);
    mw_seq_end(&w);
    if (mw_end(&w, &len)) memset(out, 0xee, 32);
    else mw_digest(doc, len, out);
    free(buf);
}

/* ------------------------------------------------------------------ dummy participants (test records) */
typedef struct Counter { uint64_t value; uint64_t committed; unsigned commits; } Counter;
static int ctr_capture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    Counter *c = self;
    (void)use;
    if (cap < 12) return -1;
    memcpy(out, "CTR1", 4);
    for (unsigned i = 0; i < 8; i++) out[4 + i] = (uint8_t)(c->value >> (8 * i));
    *len = 12;
    return 0;
}
static uint64_t ctr_value(const uint8_t *in) { uint64_t v = 0; for (unsigned i = 0; i < 8; i++) v |= (uint64_t)in[4 + i] << (8 * i); return v; }
static const char *ctr_validate(void *self, const char *use, const uint8_t *in, size_t n)
{
    (void)self; (void)use;
    if (n != 12 || memcmp(in, "CTR1", 4)) return "PART_INVALID";
    if (ctr_value(in) == 0xbad) return "PART_INVALID";      /* a record this participant refuses on load */
    return NULL;
}
static void ctr_commit(void *self, const uint8_t *in, size_t n) { Counter *c = self; (void)n; c->committed = ctr_value(in); c->commits++; }

typedef struct Note { char text[64]; char committed[64]; size_t big; } Note;
static int note_capture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    Note *t = self;
    size_t n = t->big ? t->big : strlen(t->text);
    (void)use;
    if (n > cap) return -1;
    if (t->big) memset(out, 'x', n); else memcpy(out, t->text, n);
    *len = n;
    return 0;
}
static const char *note_validate(void *self, const char *use, const uint8_t *in, size_t n) { (void)self; (void)use; (void)in; return n > 63 ? "PART_INVALID" : NULL; }
static void note_commit(void *self, const uint8_t *in, size_t n) { Note *t = self; memcpy(t->committed, in, n); t->committed[n] = '\0'; }

/* the game's dummy participants (managed_route.c), for fixture provisioning: the save counter starts at 0 */
static int fx_capture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    (void)self; (void)use;
    if (cap < 12) return -1;
    memcpy(out, "SAV1", 4);
    memset(out + 4, 0, 8);
    *len = 12;
    return 0;
}
static const char *fx_validate(void *self, const char *use, const uint8_t *in, size_t n) { (void)self; (void)use; return n == 12 && !memcmp(in, "SAV1", 4) ? NULL : "PART_INVALID"; }
static void fx_commit(void *self, const uint8_t *in, size_t n) { (void)self; (void)in; (void)n; }
static int fx_bcapture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    static const char text[] = "orpheus c1a internal build";
    (void)self; (void)use;
    if (cap < sizeof text - 1) return -1;
    memcpy(out, text, sizeof text - 1);
    *len = sizeof text - 1;
    return 0;
}
static const char *fx_bvalidate(void *self, const char *use, const uint8_t *in, size_t n) { (void)self; (void)use; (void)in; return n <= 256 ? NULL : "PART_INVALID"; }
static void fx_bcommit(void *self, const uint8_t *in, size_t n) { (void)self; (void)in; (void)n; }

static Counter g_ctr;
static Note g_note;
static Counter g_extra;
static PcParticipant part_rec(const char *owner, uint64_t version, int required, uint64_t budget, const char *after)
{
    PcParticipant p;
    memset(&p, 0, sizeof p);
    snprintf(p.owner, sizeof p.owner, "%s", owner);
    p.version = version;
    p.required = required;
    p.uses = 2;
    snprintf(p.use[0], sizeof p.use[0], "exact_load");
    p.maxBytes[0] = budget;
    snprintf(p.use[1], sizeof p.use[1], "managed_save");
    p.maxBytes[1] = budget;
    if (after) { p.after = 1; snprintf(p.afterOwner[0], sizeof p.afterOwner[0], "%s", after); }
    return p;
}
static uint64_t g_nonce;
static uint64_t test_nonce(void *u) { (void)u; return ++g_nonce; }

/* registries: 0 = counter (required) + note (optional, after counter); 1 = + extra (required); 2 = counter only;
 * 3 = counter v2; 4 = counter + note with a 64-byte budget */
static int open_mpr(Mpr *m, const MprFs *fs, const char *saveRoot, int registry)
{
    P3Refusal why;
    MprOps c = {ctr_capture, ctr_validate, ctr_commit, &g_ctr}, t = {note_capture, note_validate, note_commit, &g_note},
           x = {ctr_capture, ctr_validate, ctr_commit, &g_extra};
    PcParticipant pc = part_rec("orpheus.test.counter", registry == 3 ? 2 : 1, 1, 64, NULL);
    PcParticipant pn = part_rec("orpheus.test.note", 1, 0, registry == 4 ? 64 : 4096, "orpheus.test.counter");
    PcParticipant px = part_rec("orpheus.test.extra", 1, 1, 64, NULL);
    if (mpr_init(m, fs, saveRoot, "proof", test_nonce, NULL, &why)) return -1;
    /* registration order differs from the sealed order on purpose */
    if (registry != 2 && registry != 3 && mpr_register(m, &pn, &t, &why)) return -1;
    if (mpr_register(m, &pc, &c, &why)) return -1;
    if (registry == 1 && mpr_register(m, &px, &x, &why)) return -1;
    return mpr_seal(m, &why);
}

/* ------------------------------------------------------------------ a save image, icons */
typedef struct Pair { uint8_t image[4200]; size_t imageLen; uint8_t ico[700]; uint8_t sys[964]; uint64_t counter; char note[32]; } Pair;
static void make_pair(Pair *p, unsigned seed)
{
    unsigned sum = 0;
    size_t off = 56, len = 4200 - 56 - 8 - 13;
    memset(p, 0, sizeof *p);
    for (size_t i = 0; i < sizeof p->image; i++) p->image[i] = (uint8_t)(i * 7 + seed * 13);
    p->image[0] = 1; p->image[1] = 0; p->image[2] = 0; p->image[3] = 0;
    for (size_t i = 4; i < 54; i++) sum = (sum + p->image[i]) & 255u;
    p->image[54] = (uint8_t)sum; p->image[55] = 0;
    /* one record (tag 1, len), then the end tag 0x2000 with the record sum */
    p->image[off] = 1; p->image[off + 1] = p->image[off + 2] = p->image[off + 3] = 0;
    p->image[off + 4] = (uint8_t)len; p->image[off + 5] = (uint8_t)(len >> 8); p->image[off + 6] = p->image[off + 7] = 0;
    sum = 0;
    for (size_t i = 0; i < len + 8; i++) sum = (sum + p->image[off + i]) & 255u;
    off += len + 8;
    p->image[off] = 0x00; p->image[off + 1] = 0x20; p->image[off + 2] = p->image[off + 3] = 0;
    p->image[off + 4] = 1; p->image[off + 5] = p->image[off + 6] = p->image[off + 7] = 0;
    p->image[off + 8] = (uint8_t)sum;
    memset(p->image + off + 9, 0xff, 4);
    p->imageLen = off + 13;
    for (size_t i = 0; i < sizeof p->ico; i++) p->ico[i] = (uint8_t)(i ^ (seed * 31));
    for (size_t i = 0; i < sizeof p->sys; i++) p->sys[i] = (uint8_t)(i + seed);
    p->counter = 1000 + seed;
    snprintf(p->note, sizeof p->note, "note-%u", seed);
}

/* the game's own sequence (h_memcard.c): mkdir (begin), create + write data, create + write icon.ico, create + write icon.sys,
 * the final poll (publish). Returns 0 told success, -1 failed before the decision, -2 failed after it, 1 killed (stopAfter or a KILL) */
static int game_save(Mpr *m, unsigned idx, const Pair *p, const char *stopAfter, P3Refusal *why)
{
    char data[40];
    int r;
    g_ctr.value = p->counter;
    snprintf(g_note.text, sizeof g_note.text, "%s", p->note);
    snprintf(data, sizeof data, "BASLUS-21621Save%u", idx);
    if (mpr_begin(m, "mc0", idx, MPR_ANY_GENERATION, why)) {
        if (getenv("MPT_DEBUG")) fprintf(stderr, "DBG begin %s %s %s %s %s\n", why->code, why->owner, why->phase, why->key, why->actual);
        return g_fault.killed ? 1 : -1;
    }
    if (mpr_route_create(m, data, why) < 0 || mpr_route_write(m, data, 0, p->image, p->imageLen, why) ||
        mpr_route_create(m, "icon.ico", why) < 0 || mpr_route_write(m, "icon.ico", 0, p->ico, sizeof p->ico, why) ||
        mpr_route_create(m, "icon.sys", why) < 0 || mpr_route_write(m, "icon.sys", 0, p->sys, sizeof p->sys, why)) {
        if (g_fault.killed) { mpr_forget(m); return 1; }
        mpr_abort(m);                       /* the game's error path (H_Memcard_SetAbort) */
        return -1;
    }
    r = mpr_publish(m, stopAfter, why);
    if (getenv("MPT_DEBUG") && r < 0) fprintf(stderr, "DBG publish %d %s %s %s %s %s\n", r, why->code, why->owner, why->phase, why->key, why->actual);
    if (g_fault.killed || r == 1) { mpr_forget(m); return 1; }
    if (r == -2) { mpr_abort(m); return -2; }
    return r;
}

/* what a fresh process sees after recovery: 1 = exactly a, 2 = exactly b, 0 = no pair, -1 = neither (a mix or a refusal) */
static int observe(const char *saveRoot, unsigned idx, const Pair *a, const Pair *b, uint64_t genA, uint64_t genB, char *slotListing, size_t cap)
{
    Mpr m;
    MprLoad l;
    P3Refusal why;
    int res = -1;
    Counter keepC = g_ctr;
    Note keepN = g_note;
    if (open_mpr(&m, mpr_fs_native(), saveRoot, 0)) return -1;
    if (mpr_recover_card(&m, "mc0", &why)) { mpr_free(&m); return -1; }
    if (mpr_prepare_load(&m, "mc0", idx, &l, &why)) {
        res = !strcmp(why.code, "NO_PAIR") ? 0 : -1;
    } else {
        for (int k = 0; k < 2; k++) {
            const Pair *p = k ? b : a;
            uint64_t g = k ? genB : genA;
            if (!p) continue;
            if (l.info.generation == g && l.len[0] == p->imageLen && !memcmp(l.file[0], p->image, p->imageLen) && l.len[1] == sizeof p->ico &&
                !memcmp(l.file[1], p->ico, sizeof p->ico) && l.len[2] == sizeof p->sys && !memcmp(l.file[2], p->sys, sizeof p->sys)) {
                mpr_apply(&m, &l);
                if (g_ctr.committed == p->counter && !strcmp(g_note.committed, p->note)) res = k + 1;
            }
        }
        mpr_load_free(&l);
    }
    if (slotListing) {
        char sd[1100];
        Names s;
        size_t used = 0;
        memset(&s, 0, sizeof s);
        snprintf(sd, sizeof sd, "%s/orpheus-managed/v1/proof/mc0/journey-%02u", saveRoot, idx);
        p4_os_list_dir(sd, collect, &s);
        sort_names(&s);
        slotListing[0] = '\0';
        for (unsigned i = 0; i < s.n; i++) {
            const char *n = s.name[i];
            used += (size_t)snprintf(slotListing + used, cap > used ? cap - used : 0, "%s%s", i ? "," : "", n[0] == 'g' ? "g*" : n);
        }
    }
    mpr_free(&m);
    g_ctr = keepC; g_note = keepN;
    return res;
}

static void fresh(const char *name, char *saveRoot, size_t cap)
{
    char ord[1200];
    uint8_t junk[3000];
    snprintf(saveRoot, cap, "%s/%s", g_work, name);
    rm_tree(saveRoot);
    mkdirs(saveRoot);
    /* the ordinary card: a real-looking slot the managed path must never touch */
    snprintf(ord, sizeof ord, "%s/mc0/BASLUS-21621Save0", saveRoot);
    mkdirs(ord);
    for (size_t i = 0; i < sizeof junk; i++) junk[i] = (uint8_t)(i * 3);
    snprintf(ord, sizeof ord, "%s/mc0/BASLUS-21621Save0/BASLUS-21621Save0", saveRoot);
    put_file(ord, junk, sizeof junk);
    snprintf(ord, sizeof ord, "%s/mc0/BASLUS-21621Save0/icon.sys", saveRoot);
    put_file(ord, junk, 964);
}
static void ordinary_hash(const char *saveRoot, uint8_t h[32])
{
    char p[1200];
    snprintf(p, sizeof p, "%s/mc0", saveRoot);
    tree_hash(p, h);
}

/* ------------------------------------------------------------------ the crash matrix */
static void crash_matrix(void)
{
    char root[1100], listing[512];
    Pair A, B, C;
    unsigned total[6] = {0}, outcomes[6][3] = {{0}}, recKills = 0;
    make_pair(&A, 1); make_pair(&B, 2); make_pair(&C, 3);
    for (int withOld = 0; withOld <= 1; withOld++) {
        unsigned nops;
        /* count the mutating ops of a clean save */
        {
            Mpr m;
            P3Refusal why;
            fresh("count", root, sizeof root);
            fault_set(F_NONE, 0);
            CHECK(!open_mpr(&m, &kFaultFs, root, 0), "open");
            if (withOld) CHECK(game_save(&m, 3, &A, "", &why) == 0, "old save: %s", why.code);
            fault_set(F_NONE, 0);
            CHECK(game_save(&m, 3, &B, "", &why) == 0, "clean save: %s", why.code);
            nops = g_fault.count;
            mpr_free(&m);
            tx("matrix %s: a save is %u mutating operations", withOld ? "with an old pair" : "without an old pair", nops);
        }
        for (int mode = F_KILL; mode <= F_FULL; mode++)
            for (unsigned at = 1; at <= nops; at++) {
                Mpr m;
                P3Refusal why;
                uint8_t ordBefore[32], ordAfter[32];
                int r, o, recOutcome;
                fresh("it", root, sizeof root);
                ordinary_hash(root, ordBefore);
                fault_set(F_NONE, 0);
                if (open_mpr(&m, &kFaultFs, root, 0)) { CHECK(0, "open"); continue; }
                if (withOld && game_save(&m, 3, &A, "", &why)) { CHECK(0, "old save"); mpr_free(&m); continue; }
                fault_set(mode, at);
                r = game_save(&m, 3, &B, "", &why);
                total[mode]++;
                mpr_free(&m);                                       /* the process ends (killed or not) */
                if (mode == F_KILL || mode == F_TORN) {
                    /* kill the recovery too, at every one of its operations, then recover cleanly */
                    unsigned rops;
                    /* count the recovery's ops on a twin made by redoing the same faulted save */
                    {
                        char root2[1100];
                        Mpr m2;
                        P3Refusal w2;
                        fresh("twin", root2, sizeof root2);
                        fault_set(F_NONE, 0);
                        open_mpr(&m2, &kFaultFs, root2, 0);
                        if (withOld) game_save(&m2, 3, &A, "", &w2);
                        fault_set(mode, at);
                        game_save(&m2, 3, &B, "", &w2);
                        mpr_free(&m2);
                        fault_set(F_NONE, 0);
                        open_mpr(&m2, &kFaultFs, root2, 0);
                        mpr_recover_card(&m2, "mc0", &w2);
                        rops = g_fault.count;
                        mpr_free(&m2);
                        recOutcome = observe(root2, 3, withOld ? &A : NULL, &B, 1, withOld ? 2 : 1, NULL, 0);
                        rm_tree(root2);
                    }
                    for (unsigned rk = 1; rk <= rops; rk++) {
                        char root3[1100];
                        Mpr m3;
                        P3Refusal w3;
                        int o3;
                        fresh("twin", root3, sizeof root3);
                        fault_set(F_NONE, 0);
                        open_mpr(&m3, &kFaultFs, root3, 0);
                        if (withOld) game_save(&m3, 3, &A, "", &w3);
                        fault_set(mode, at);
                        game_save(&m3, 3, &B, "", &w3);
                        mpr_free(&m3);
                        fault_set(F_KILL, rk);
                        open_mpr(&m3, &kFaultFs, root3, 0);
                        mpr_recover_card(&m3, "mc0", &w3);
                        mpr_free(&m3);
                        fault_set(F_NONE, 0);
                        o3 = observe(root3, 3, withOld ? &A : NULL, &B, 1, withOld ? 2 : 1, NULL, 0);
                        recKills++;
                        CHECK(o3 == recOutcome, "%s at %u, recovery killed at %u: outcome %d, the uninterrupted recovery gives %d", kModes[mode], at, rk, o3, recOutcome);
                        rm_tree(root3);
                    }
                }
                fault_set(F_NONE, 0);
                o = observe(root, 3, withOld ? &A : NULL, &B, 1, withOld ? 2 : 1, listing, sizeof listing);
                ordinary_hash(root, ordAfter);
                CHECK(!memcmp(ordBefore, ordAfter, 32), "%s at %u: the ordinary card changed", kModes[mode], at);
                CHECK(o == (withOld ? 1 : 0) || o == 2, "%s at %u: neither the old nor the new pair (%d)", kModes[mode], at, o);
                if (r == 0) CHECK(o == 2, "%s at %u: told success but the pair is not the new one (%d)", kModes[mode], at, o);
                if (r == -1) CHECK(o == (withOld ? 1 : 0), "%s at %u: failed before the decision but the pair changed (%d)", kModes[mode], at, o);
                CHECK(!strcmp(listing, o == 0 ? "" : "current,g*"), "%s at %u: slot folder after recovery holds [%s]", kModes[mode], at, listing);
                outcomes[mode][o == 2 ? 2 : o == 1 ? 1 : 0]++;
                /* the next save (the player retries) works and is the newest */
                {
                    Mpr m4;
                    P3Refusal w4;
                    int o4;
                    open_mpr(&m4, &kFaultFs, root, 0);
                    CHECK(game_save(&m4, 3, &C, "", &w4) == 0, "%s at %u: the retry failed: %s", kModes[mode], at, w4.code);
                    mpr_free(&m4);
                    o4 = observe(root, 3, &C, NULL, o == 2 ? (withOld ? 3 : 2) : (withOld ? 2 : 1), 0, listing, sizeof listing);
                    CHECK(o4 == 1, "%s at %u: the retry's pair is not loaded (%d)", kModes[mode], at, o4);
                }
            }
    }
    for (int mode = F_KILL; mode <= F_FULL; mode++)
        tx("matrix %s: %u injections, outcome old/absent %u, new %u, other 0", kModes[mode], total[mode], outcomes[mode][0] + outcomes[mode][1], outcomes[mode][2]);
    tx("matrix recovery: %u kills inside recovery, each the same outcome as the uninterrupted recovery", recKills);
    rm_tree(root);
}

/* ------------------------------------------------------------------ edges, cancellation, retries */
static void edges_and_cancel(void)
{
    static const char *const stops[] = {"verified", "decision", "installed", "acknowledged"};
    char root[1100], listing[256];
    Pair A, B;
    P3Refusal why;
    make_pair(&A, 11); make_pair(&B, 12);
    for (unsigned i = 0; i < 4; i++) {
        Mpr m;
        const char *rec;
        int o;
        fresh("edge", root, sizeof root);
        fault_set(F_NONE, 0);
        open_mpr(&m, mpr_fs_native(), root, 0);
        game_save(&m, 1, &A, "", &why);
        CHECK(game_save(&m, 1, &B, stops[i], &why) == 1, "stop");
        mpr_free(&m);
        /* a fresh process: recovery first */
        open_mpr(&m, mpr_fs_native(), root, 0);
        rec = mpr_recover(&m, "mc0", 1, &why);
        mpr_free(&m);
        o = observe(root, 1, &A, &B, 1, 2, listing, sizeof listing);
        tx("killed after %s: recover -> %s, slot holds %s", stops[i], rec ? rec : why.code, o == 1 ? "the old pair" : o == 2 ? "the new pair" : "OTHER");
        CHECK(o == (i == 0 ? 1 : 2), "edge %s outcome %d", stops[i], o);
    }
    /* recovery is what a begin does first: a begin after a kill before the decision finds the old pair */
    {
        Mpr m;
        fresh("edge2", root, sizeof root);
        open_mpr(&m, mpr_fs_native(), root, 0);
        game_save(&m, 1, &A, "", &why);
        game_save(&m, 1, &B, "verified", &why);
        mpr_free(&m);
        open_mpr(&m, mpr_fs_native(), root, 0);
        CHECK(mpr_begin(&m, "mc0", 1, 2, &why) == -1 && !strcmp(why.code, "GENERATION"), "stale expected generation refused: %s", why.code);
        tx("begin expecting generation 2 after a kill before the decision: %s expected=%s actual=%s", why.code, why.expected, why.actual);
        CHECK(mpr_begin(&m, "mc0", 1, 1, &why) == 0, "begin on the restored old pair");
        {
            const char *a1 = mpr_abort(&m), *a2 = mpr_abort(&m);
            tx("abort before the decision -> %s; again -> %s", a1, a2);
        }
        /* a precommit cancel resumes the same epoch: the same generation and manifest, and the next save is its child */
        {
            MprPairInfo before, after, next;
            int o;
            CHECK(!mpr_status(&m, "mc0", 1, &before, &why) && before.generation == 1, "status after the cancel");
            CHECK(mpr_begin(&m, "mc0", 1, 1, &why) == 0, "begin again expecting generation 1");
            CHECK(!strcmp(mpr_abort(&m), "aborted"), "second cancel");
            CHECK(!mpr_status(&m, "mc0", 1, &after, &why) && after.generation == 1 && !memcmp(before.manifest, after.manifest, 32) &&
                  !strcmp(before.dir, after.dir), "the same generation and manifest after two cancels");
            CHECK(game_save(&m, 1, &B, "", &why) == 0, "the save after the cancels");
            CHECK(!mpr_status(&m, "mc0", 1, &next, &why) && next.generation == 2 && next.hasParent && !memcmp(next.parent, before.manifest, 32) &&
                  !memcmp(next.lineage, before.lineage, 32), "generation 2 is the child of the uncancelled generation 1, same lineage");
            mpr_free(&m);
            o = observe(root, 1, &A, &B, 1, 2, NULL, 0);
            CHECK(o == 2, "loads the new pair (%d)", o);
            tx("precommit cancels keep generation 1 and its manifest; the next save is generation 2 with parent = that manifest, same lineage");
        }
    }
    /* cancellation after every step of the game's sequence: the old pair, a clean slot folder, idempotent */
    {
        const char *steps[] = {"mkdir", "create data", "write data", "create icon.ico", "write icon.ico", "create icon.sys", "write icon.sys"};
        for (unsigned s = 0; s < 7; s++) {
            for (int kill = 0; kill <= 1; kill++) {
                Mpr m;
                int o;
                char data[40];
                snprintf(data, sizeof data, "BASLUS-21621Save%u", 2u);
                fresh("cancel", root, sizeof root);
                open_mpr(&m, mpr_fs_native(), root, 0);
                game_save(&m, 2, &A, "", &why);
                g_ctr.value = B.counter;
                mpr_begin(&m, "mc0", 2, 1, &why);
                if (s >= 1) mpr_route_create(&m, data, &why);
                if (s >= 2) mpr_route_write(&m, data, 0, B.image, B.imageLen, &why);
                if (s >= 3) mpr_route_create(&m, "icon.ico", &why);
                if (s >= 4) mpr_route_write(&m, "icon.ico", 0, B.ico, sizeof B.ico, &why);
                if (s >= 5) mpr_route_create(&m, "icon.sys", &why);
                if (s >= 6) mpr_route_write(&m, "icon.sys", 0, B.sys, sizeof B.sys, &why);
                if (kill) mpr_forget(&m);
                else CHECK(!strcmp(mpr_abort(&m), "aborted"), "abort after %s", steps[s]);
                mpr_free(&m);
                o = observe(root, 2, &A, &B, 1, 2, listing, sizeof listing);
                CHECK(o == 1 && !strcmp(listing, "current,g*"), "%s after %s: outcome %d, slot [%s]", kill ? "kill" : "cancel", steps[s], o, listing);
            }
        }
        tx("cancel or kill after each of the 7 game steps before the final poll: the old pair, the slot folder clean (14 cases)");
    }
    /* retries inside the sequence: a repeated create is EEXIST and never re-seeds; a repeated write is idempotent */
    {
        Mpr m;
        int o;
        char data[40] = "BASLUS-21621Save4";
        fresh("retry", root, sizeof root);
        open_mpr(&m, mpr_fs_native(), root, 0);
        game_save(&m, 4, &A, "", &why);
        g_ctr.value = B.counter;
        snprintf(g_note.text, sizeof g_note.text, "%s", B.note);
        mpr_begin(&m, "mc0", 4, 1, &why);
        CHECK(mpr_route_create(&m, data, &why) == 1, "create over the old generation's file: EEXIST");
        CHECK(!mpr_route_write(&m, data, 0, B.image, B.imageLen, &why), "write");
        CHECK(mpr_route_create(&m, data, &why) == 1, "a retried create: EEXIST");
        CHECK(!mpr_route_write(&m, data, 0, B.image, B.imageLen, &why), "a retried write");
        CHECK(!mpr_complete(&m), "not complete before the icons");
        CHECK(mpr_route_write(&m, "icon.ico", 0, B.ico, 4, &why) == -1 && !strcmp(why.code, "ROUTE_MISS"), "write before create: %s", why.code);
        CHECK(mpr_route_create(&m, "other.bin", &why) == -1 && !strcmp(why.code, "ROUTE_MISS"), "a file outside the set: %s", why.code);
        CHECK(mpr_route_write(&m, data, 300000, B.image, 4, &why) == -1 && !strcmp(why.code, "BOUNDS"), "out of bounds: %s", why.code);
        mpr_route_create(&m, "icon.ico", &why); mpr_route_write(&m, "icon.ico", 0, B.ico, sizeof B.ico, &why);
        mpr_route_create(&m, "icon.sys", &why); mpr_route_write(&m, "icon.sys", 0, B.sys, sizeof B.sys, &why);
        CHECK(mpr_complete(&m), "complete");
        CHECK(mpr_publish(&m, "", &why) == 0, "publish after retries: %s", why.code);
        mpr_free(&m);
        o = observe(root, 4, &A, &B, 1, 2, listing, sizeof listing);
        CHECK(o == 2, "retried sequence -> new pair (%d)", o);
        tx("retried create (EEXIST, not re-seeded) and write: published generation 2; a file outside {image, icon.ico, icon.sys}: ROUTE_MISS; out of bounds: BOUNDS");
    }
    /* a routing miss is never a raw fallback */
    {
        Mpr m;
        open_mpr(&m, mpr_fs_native(), root, 0);
        CHECK(mpr_route_create(&m, "BASLUS-21621Save4", &why) == -1 && !strcmp(why.code, "ROUTE_MISS"), "create without a transaction: %s", why.code);
        CHECK(mpr_route_write(&m, "BASLUS-21621Save4", 0, A.image, 8, &why) == -1 && !strcmp(why.code, "ROUTE_MISS"), "write without a transaction");
        tx("create/write with no open transaction: %s (no raw fallback)", why.code);
        mpr_free(&m);
    }
    /* interprocess exclusivity: a second PROCESS (this test re-run as `lockprobe`) is refused the slot while this one holds it,
     * and gets it once it is released (the OS lock is per process: one process serializes its own transactions by `busy`) */
    if (getenv("MPT_NO_SUBPROCESS")) {
        printf("NOTE the interprocess lock probe is skipped: this runner cannot start a second process\n");
    } else {
        Mpr m1;
        char cmd[3000];
        int r1, r2;
        fresh("lock", root, sizeof root);
        open_mpr(&m1, mpr_fs_native(), root, 0);
        CHECK(!mpr_begin(&m1, "mc0", 5, 0, &why), "first owner");
        CHECK(mpr_begin(&m1, "mc0", 5, 0, &why) == -1 && !strcmp(why.code, "BUSY"), "the same owner twice: %s", why.code);
#ifdef _WIN32
        snprintf(cmd, sizeof cmd, "\"\"%s\" lockprobe \"%s\"\"", g_argv0, root);     /* cmd.exe strips the outer pair */
#else
        snprintf(cmd, sizeof cmd, "\"%s\" lockprobe \"%s\"", g_argv0, root);
#endif
        r1 = system(cmd);
        mpr_abort(&m1);
        r2 = system(cmd);
        CHECK(r1 == 0, "a second process while the slot is held: probe status %d (0 = BUSY)", r1);
        CHECK(r2 != 0, "a second process after release: probe status %d (nonzero = it got the slot)", r2);
        tx("a second process asking for a slot in transaction: BUSY; after the release: granted");
        mpr_free(&m1);
    }
}

/* ------------------------------------------------------------------ refusals: preserve, refuse the armed resume, name the retail path */
static void flip_byte(const char *path, size_t at)
{
    uint8_t b[300000];
    size_t n = get_file(path, b, sizeof b);
    if (n == (size_t)-1 || at >= n) return;
    b[at] ^= 0x5a;
    put_file(path, b, n);
}
static int gen_path(const char *root, unsigned idx, const char *file, char *out, size_t cap)
{
    char sd[1100];
    Names s;
    memset(&s, 0, sizeof s);
    snprintf(sd, sizeof sd, "%s/orpheus-managed/v1/proof/mc0/journey-%02u", root, idx);
    p4_os_list_dir(sd, collect, &s);
    for (unsigned i = 0; i < s.n; i++)
        if (s.name[i][0] == 'g') { snprintf(out, cap, "%s/%s/%s", sd, s.name[i], file); return 0; }
    return -1;
}
static void refusal(const char *name, const char *root, unsigned idx, int registry, const char *wantCode)
{
    Mpr m;
    MprLoad l;
    P3Refusal why;
    uint8_t before[32], after[32];
    char sd[1100], advice[600];
    Counter keep = g_ctr;
    int r;
    snprintf(sd, sizeof sd, "%s/orpheus-managed/v1/proof/mc0", root);
    tree_hash(sd, before);
    g_ctr.committed = 777;
    open_mpr(&m, mpr_fs_native(), root, registry);
    r = mpr_prepare_load(&m, "mc0", idx, &l, &why);
    if (!r) { mpr_load_free(&l); }
    mpr_free(&m);
    tree_hash(sd, after);
    CHECK(r == -1 && !strcmp(why.code, wantCode), "%s: want %s, got %s", name, wantCode, r ? why.code : "loaded");
    CHECK(!memcmp(before, after, 32), "%s: the managed card changed on a refusal", name);
    CHECK(g_ctr.committed == 777, "%s: a participant was mutated before the refusal", name);
    mpr_refusal_advice(&why, advice, sizeof advice);
    tx("refusal %s: %s owner=%s key=%s; preserved byte for byte; participants untouched", name, why.code, why.owner, why.key);
    g_ctr = keep;
}
static void refusals(void)
{
    char root[1100], p[1300], q[1300], advice[600];
    Pair A, B;
    P3Refusal why;
    Mpr m;
    MprLoad l;
    uint8_t b[8000];
    size_t n;
    make_pair(&A, 21); make_pair(&B, 22);
    /* a corrupt sidecar, a corrupt image, an external image of the same size */
    fresh("ref", root, sizeof root);
    open_mpr(&m, mpr_fs_native(), root, 0);
    for (unsigned i = 0; i < 4; i++) game_save(&m, i, &A, "", &why);
    mpr_free(&m);
    gen_path(root, 0, "orpheus.parts", p, sizeof p); flip_byte(p, 40);
    refusal("corrupt-sidecar", root, 0, 0, "INTEGRITY");
    gen_path(root, 1, "BASLUS-21621Save1", p, sizeof p); flip_byte(p, 100);
    refusal("corrupt-image", root, 1, 0, "INTEGRITY");
    gen_path(root, 2, "BASLUS-21621Save2", p, sizeof p); put_file(p, B.image, A.imageLen);
    refusal("external-image", root, 2, 0, "INTEGRITY");
    gen_path(root, 3, "orpheus.manifest", p, sizeof p); flip_byte(p, 20);
    refusal("corrupt-manifest", root, 3, 0, "INTEGRITY");
    /* no new generation is stacked on a pair that fails verification */
    open_mpr(&m, mpr_fs_native(), root, 0);
    CHECK(mpr_begin(&m, "mc0", 0, MPR_ANY_GENERATION, &why) == -1 && !strcmp(why.code, "INTEGRITY"), "save over a corrupt pair: %s", why.code);
    tx("a save over a pair that fails verification: %s (preserved, not overwritten)", why.code);
    mpr_free(&m);
    /* participants: missing required, unknown required, version, validation */
    fresh("ref2", root, sizeof root);
    open_mpr(&m, mpr_fs_native(), root, 0);
    game_save(&m, 0, &A, "", &why);
    mpr_free(&m);
    refusal("missing-required-part", root, 0, 1, "PART_MISSING");
    refusal("newer-registry-version", root, 0, 3, "VERSION");
    open_mpr(&m, mpr_fs_native(), root, 1);
    g_extra.value = 5;
    game_save(&m, 1, &A, "", &why);
    mpr_free(&m);
    refusal("unknown-required-part", root, 1, 0, "UNKNOWN_PART");
    {
        Pair bad = A;
        bad.counter = 0xbad;
        open_mpr(&m, mpr_fs_native(), root, 0);
        game_save(&m, 2, &bad, "", &why);
        mpr_free(&m);
        refusal("participant-refuses-its-record", root, 2, 0, "PART_INVALID");
    }
    /* an unknown OPTIONAL part is preserved: carried byte for byte into the next generation */
    {
        int o;
        open_mpr(&m, mpr_fs_native(), root, 2);                     /* counter only: the note is unknown here */
        CHECK(!mpr_prepare_load(&m, "mc0", 0, &l, &why), "unknown optional part loads: %s", why.code);
        mpr_apply(&m, &l);
        mpr_load_free(&l);
        g_ctr.value = B.counter;
        {
            char data[40] = "BASLUS-21621Save0";
            mpr_begin(&m, "mc0", 0, 1, &why);
            mpr_route_create(&m, data, &why); mpr_route_write(&m, data, 0, B.image, B.imageLen, &why);
            mpr_route_create(&m, "icon.ico", &why); mpr_route_write(&m, "icon.ico", 0, B.ico, sizeof B.ico, &why);
            mpr_route_create(&m, "icon.sys", &why); mpr_route_write(&m, "icon.sys", 0, B.sys, sizeof B.sys, &why);
            CHECK(!mpr_publish(&m, "", &why), "publish with a carried part: %s", why.code);
        }
        mpr_free(&m);
        g_note.committed[0] = '\0';
        open_mpr(&m, mpr_fs_native(), root, 0);
        o = !mpr_prepare_load(&m, "mc0", 0, &l, &why);
        if (o) { mpr_apply(&m, &l); mpr_load_free(&l); }
        mpr_free(&m);
        CHECK(o && !strcmp(g_note.committed, A.note) && g_ctr.committed == B.counter, "carried note '%s', counter %llu", g_note.committed,
              (unsigned long long)g_ctr.committed);
        tx("an unknown optional part (orpheus.test.note) loads, is carried into generation 2 byte for byte and reads back as '%s'", g_note.committed);
    }
    /* never attached by bytes: an ordinary slot with exactly a managed image is not a managed pair; a generation folder without
     * `current` is not adopted; a whole slot folder copied to another slot names its own slot */
    {
        char ord[1300], dst[1300], src[1300];
        uint8_t h[32], h2[32];
        snprintf(ord, sizeof ord, "%s/mc0/BASLUS-21621Save9", root);
        mkdirs(ord);
        snprintf(ord, sizeof ord, "%s/mc0/BASLUS-21621Save9/BASLUS-21621Save9", root);
        put_file(ord, A.image, A.imageLen);
        refusal("ordinary-slot-same-bytes", root, 9, 0, "NO_PAIR");
        /* the orphan: a valid generation of slot 0 copied (bytes only) into slot 6's folder, no current */
        gen_path(root, 0, "", src, sizeof src);
        src[strlen(src) - 1] = '\0';
        snprintf(dst, sizeof dst, "%s/orpheus-managed/v1/proof/mc0/journey-06/g0000000000000001-00000000000000ff", root);
        mkdirs(dst);
        {
            const char *files[] = {"BASLUS-21621Save0", "icon.ico", "icon.sys", "orpheus.parts", "orpheus.manifest"};
            for (unsigned i = 0; i < 5; i++) {
                char a[1400], c[1400];
                snprintf(a, sizeof a, "%s/%s", src, files[i]);
                snprintf(c, sizeof c, "%s/%s", dst, files[i]);
                n = get_file(a, b, sizeof b);
                put_file(c, b, n);
            }
        }
        refusal("orphan-generation-no-current", root, 6, 0, "NO_PAIR");
        /* the whole slot 0 folder (current + generation) copied to slot 7 */
        {
            char s0[1300], s7[1300], a[1400], c[1400];
            const char *files[] = {"BASLUS-21621Save0", "icon.ico", "icon.sys", "orpheus.parts", "orpheus.manifest"};
            const char *gname = strrchr(src, '/') + 1;
            snprintf(s0, sizeof s0, "%s/orpheus-managed/v1/proof/mc0/journey-00", root);
            snprintf(s7, sizeof s7, "%s/orpheus-managed/v1/proof/mc0/journey-07/%s", root, gname);
            mkdirs(s7);
            for (unsigned i = 0; i < 5; i++) {
                snprintf(a, sizeof a, "%s/%s", src, files[i]);
                snprintf(c, sizeof c, "%s/%s", s7, files[i]);
                n = get_file(a, b, sizeof b);
                put_file(c, b, n);
            }
            snprintf(a, sizeof a, "%s/current", s0);
            snprintf(c, sizeof c, "%s/orpheus-managed/v1/proof/mc0/journey-07/current", root);
            n = get_file(a, b, sizeof b);
            put_file(c, b, n);
        }
        refusal("loose-copy-of-another-slot", root, 7, 0, "SLOT_MISMATCH");
        /* a torn journal: recovery refuses and preserves; a save and a load are refused */
        snprintf(p, sizeof p, "%s/orpheus-managed/v1/proof/mc0/journey-00/journal", root);
        put_file(p, "P3MW\x01torn", 9);
        snprintf(q, sizeof q, "%s/orpheus-managed/v1/proof/mc0", root);
        tree_hash(q, h);
        open_mpr(&m, mpr_fs_native(), root, 0);
        CHECK(!mpr_recover(&m, "mc0", 0, &why) && !strcmp(why.code, "RECOVERY_REQUIRED"), "torn journal: %s", why.code);
        CHECK(mpr_begin(&m, "mc0", 0, MPR_ANY_GENERATION, &why) == -1 && !strcmp(why.code, "RECOVERY_REQUIRED"), "save after a torn journal");
        mpr_free(&m);
        tree_hash(q, h2);
        CHECK(!memcmp(h, h2, 32), "torn journal: the card changed");
        tx("a torn journal: recover, save and load refused %s; preserved byte for byte", why.code);
        refusal("torn-journal", root, 0, 0, "RECOVERY_REQUIRED");
        /* a pending journal whose current is neither old nor new: ambiguous, preserved */
        {
            char j2[1300];
            Mpr mm;
            open_mpr(&mm, mpr_fs_native(), root, 0);
            g_ctr.value = 1;
            mpr_begin(&mm, "mc0", 3, MPR_ANY_GENERATION, &why);
            mpr_forget(&mm);
            mpr_free(&mm);
            snprintf(j2, sizeof j2, "%s/orpheus-managed/v1/proof/mc0/journey-03/current", root);
            snprintf(p, sizeof p, "%s/orpheus-managed/v1/proof/mc0/journey-01/current", root);
            n = get_file(p, b, sizeof b);
            put_file(j2, b, n);                                         /* someone replaced current behind the journal */
            refusal("pending-journal-foreign-current", root, 3, 0, "RECOVERY_REQUIRED");
        }
    }
    /* the advice names the retail path */
    {
        P3Refusal r;
        p3_refuse(&r, "PART_MISSING", "orpheus.test.extra", "load", "", "", "");
        mpr_refusal_advice(&r, advice, sizeof advice);
        CHECK(strstr(advice, "Nothing was changed or deleted") && strstr(advice, "retail path"), "advice");
        tx("advice: %s", advice);
    }
    (void)q;
}

/* ------------------------------------------------------------------ registry, slots, captures, images */
static void registry_and_limits(void)
{
    char root[1100];
    Mpr m;
    P3Refusal why;
    MprOps c = {ctr_capture, ctr_validate, ctr_commit, &g_ctr};
    PcParticipant a = part_rec("orpheus.test.a", 1, 0, 64, "orpheus.test.c"), bb = part_rec("orpheus.test.b", 1, 0, 64, "orpheus.test.a"),
                  cc = part_rec("orpheus.test.c", 1, 0, 64, "orpheus.test.b"), big = part_rec("orpheus.test.big", 1, 0, 70000, NULL);
    Pair A, B;
    unsigned idx;
    make_pair(&A, 31); make_pair(&B, 32);
    fresh("reg", root, sizeof root);
    CHECK(!mpr_init(&m, mpr_fs_native(), root, "proof", test_nonce, NULL, &why), "init");
    CHECK(!mpr_register(&m, &a, &c, &why) && !mpr_register(&m, &bb, &c, &why) && !mpr_register(&m, &cc, &c, &why), "register");
    CHECK(mpr_register(&m, &a, &c, &why) == -1 && !strcmp(why.code, "DUPLICATE_OWNER"), "duplicate: %s", why.code);
    CHECK(mpr_register(&m, &big, &c, &why) == -1 && !strcmp(why.code, "LIMIT"), "over 64 KiB: %s", why.code);
    CHECK(mpr_seal(&m, &why) == -1 && !strcmp(why.code, "CYCLE"), "cycle: %s", why.code);
    tx("registry: duplicate owner %s; a 70000-byte save budget %s; a cycle %s (%s)", "DUPLICATE_OWNER", "LIMIT", why.code, why.key);
    mpr_free(&m);
    CHECK(!open_mpr(&m, mpr_fs_native(), root, 0), "open");
    tx("sealed order: %s, %s (registered note first)", mpr_order(&m, 0), mpr_order(&m, 1));
    CHECK(mpr_register(&m, &a, &c, &why) == -1 && !strcmp(why.code, "SEALED"), "after seal: %s", why.code);
    /* the save names this lane supports: Journey only */
    CHECK(!mpr_slot_of("BASLUS-21621Save15", &idx) && idx == 15, "Save15");
    CHECK(mpr_slot_of("BASLUS-21621SaveG0", &idx) == -1 && mpr_slot_of("BASLUS-99998Save0", &idx) == -1 && mpr_slot_of("BASLUS-99999Save0", &idx) == -1 &&
          mpr_slot_of("BASLUS-21569Save0", &idx) == -1 && mpr_slot_of("BASLUS-21621Save16", &idx) == -1, "refused names");
    tx("slot names: Save0..Save15 managed; SaveG (Answer), 99998/99999 (alternate ids), 21569 (other game), Save16: refused");
    /* a bad image is refused before anything is decided; an over-budget capture too */
    {
        Pair bad = B;
        int o;
        game_save(&m, 0, &A, "", &why);
        bad.image[54] ^= 1;
        CHECK(game_save(&m, 0, &bad, "", &why) == -1 && !strcmp(why.code, "IMAGE"), "bad image: %s", why.code);
        g_note.big = 5000;
        CHECK(game_save(&m, 0, &B, "", &why) == -1 && !strcmp(why.code, "CAPTURE") && !strcmp(why.owner, "orpheus.test.note"), "capture: %s", why.code);
        g_note.big = 0;
        mpr_free(&m);
        open_mpr(&m, mpr_fs_native(), root, 4);
        g_note.big = 65;
        CHECK(game_save(&m, 0, &B, "", &why) == -1 && !strcmp(why.code, "CAPTURE"), "over the declared budget: %s", why.code);
        g_note.big = 0;
        mpr_free(&m);
        o = observe(root, 0, &A, &B, 1, 2, NULL, 0);
        CHECK(o == 1, "the old pair after refused saves (%d)", o);
        tx("a save whose image fails the retail checks: %s; a capture over its budget: CAPTURE (owner orpheus.test.note); the old pair stays", "IMAGE");
    }
    /* a required participant that does not cover managed_save blocks the capability */
    {
        PcParticipant lo = part_rec("orpheus.test.loadonly", 1, 1, 64, NULL);
        lo.uses = 1;
        CHECK(!mpr_init(&m, mpr_fs_native(), root, "proof", test_nonce, NULL, &why), "init");
        mpr_register(&m, &lo, &c, &why);
        mpr_seal(&m, &why);
        CHECK(mpr_begin(&m, "mc0", 0, MPR_ANY_GENERATION, &why) == -1 && !strcmp(why.code, "PARTICIPANT_MISSING"), "uncovered use: %s", why.code);
        tx("a required participant without managed_save: %s", why.code);
        mpr_free(&m);
    }
    CHECK(mpr_init(&m, mpr_fs_native(), root, "Bad Profile", test_nonce, NULL, &why) == -1 && !strcmp(why.code, "PROFILE"), "profile key");
    mpr_free(&m);
    rm_tree(root);
}

int main(int argc, char **argv)
{
    g_tx = stdout;
    g_argv0 = argv[0];
    /* fixture tools for game runs of an internal build (docs/p3/MANAGED-SAVES.md): with the game's own participant records
     * (orpheus.test.saves required, orpheus.test.build optional) publish SRCDIR's three game files as a managed pair (an explicit
     * test-fixture copy-in, never something the game does), or verify a slot and print what it holds */
    if ((argc == 6 && !strcmp(argv[1], "provision")) || (argc == 5 && !strcmp(argv[1], "verify"))) {
        Mpr m;
        P3Refusal why;
        Pair p;
        unsigned idx = (unsigned)atoi(argv[4]);
        MprOps w = {fx_capture, fx_validate, fx_commit, NULL}, b = {fx_bcapture, fx_bvalidate, fx_bcommit, NULL};
        PcParticipant pw = part_rec("orpheus.test.saves", 1, 1, 64, NULL), pb = part_rec("orpheus.test.build", 1, 0, 256, NULL);
        g_nonce = 0x5eed;
        if (mpr_init(&m, mpr_fs_native(), argv[2], argv[3], test_nonce, NULL, &why) || mpr_register(&m, &pw, &w, &why) ||
            mpr_register(&m, &pb, &b, &why) || mpr_seal(&m, &why)) { printf("REFUSED %s %s\n", why.code, why.key); return 1; }
        if (!strcmp(argv[1], "verify")) {
            MprLoad l;
            char hx[65];
            if (mpr_prepare_load(&m, "mc0", idx, &l, &why)) { printf("verify slot %u: REFUSED %s owner=%s key=%s\n", idx, why.code, why.owner, why.key); return 1; }
            mw_digest_hex(l.file[0], l.len[0], hx);
            printf("verify slot %u: generation %llu, image %zu bytes sha256 %s, parts %u", idx, (unsigned long long)l.info.generation, l.len[0], hx, l.nparts);
            for (unsigned i = 0; i < l.nparts; i++)
                if (l.part[i].len == 12 && !memcmp(l.part[i].bytes, "SAV1", 4)) printf(", %s = %llu", l.part[i].owner, (unsigned long long)ctr_value(l.part[i].bytes));
            printf("\n");
            mpr_load_free(&l);
            mpr_free(&m);
            return 0;
        }
        {
            char a[1100];
            const char *names[3] = {"", "icon.ico", "icon.sys"};
            char data[40];
            size_t got;
            int r;
            static uint8_t buf[3][MPR_FILE_BYTES];
            size_t len[3];
            snprintf(data, sizeof data, "BASLUS-21621Save%u", idx);
            names[0] = data;
            for (unsigned i = 0; i < 3; i++) {
                snprintf(a, sizeof a, "%s/%s", argv[5], names[i]);
                got = get_file(a, buf[i], sizeof buf[i]);
                if (got == (size_t)-1) { printf("provision: cannot read %s\n", a); return 1; }
                len[i] = got;
            }
            (void)p;
            if (mpr_begin(&m, "mc0", idx, 0, &why)) { printf("provision: REFUSED %s %s\n", why.code, why.key); return 1; }
            for (unsigned i = 0; i < 3; i++)
                if (mpr_route_create(&m, names[i], &why) < 0 || mpr_route_write(&m, names[i], 0, buf[i], len[i], &why)) {
                    printf("provision: REFUSED %s %s\n", why.code, why.key);
                    mpr_abort(&m);
                    return 1;
                }
            r = mpr_publish(&m, "", &why);
            if (r) { printf("provision: REFUSED %s %s\n", why.code, why.key); return 1; }
            printf("provision slot %u: generation 1 published\n", idx);
            mpr_free(&m);
            return 0;
        }
    }
    if (argc == 3 && !strcmp(argv[1], "lockprobe")) {
        Mpr m;
        P3Refusal why;
        int busy;
        if (open_mpr(&m, mpr_fs_native(), argv[2], 0)) return 2;
        busy = mpr_begin(&m, "mc0", 5, MPR_ANY_GENERATION, &why) == -1 && !strcmp(why.code, "BUSY");
        if (!busy) mpr_abort(&m);
        mpr_free(&m);
        return busy ? 0 : 1;
    }
    snprintf(g_work, sizeof g_work, "%s", argc > 1 ? argv[1] : "mpt-work");
    rm_tree(g_work);
    mkdirs(g_work);
    tx("managed_pair_test (C1a): the managed pair on this target's real file system");
    registry_and_limits();
    edges_and_cancel();
    refusals();
    crash_matrix();
    rm_tree(g_work);
    printf("managed_pair_test: %s (%u checks, %u failed)\n", g_failed ? "FAIL" : "ok", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
