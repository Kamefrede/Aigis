/* The managed save pair: Agreement C v1 durable transport (C1a). See managed_pair.h and docs/p3/MANAGED-SAVES.md. */
#include "managed_pair.h"
#include "save_image.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const kEdges[] = {"locked", "pending", "staging", "verified", "decision", "installed", "acknowledged", "cleanup"};
enum { E_LOCKED, E_PENDING, E_STAGING, E_VERIFIED, E_DECISION, E_INSTALLED, E_ACK, E_CLEANUP };
static const char *const kRoles[MPR_FILES] = {"image", "icon.ico", "icon.sys"};
#define PARTS_FILE "orpheus.parts"
#define MANIFEST_FILE "orpheus.manifest"
#define CURRENT "current"
#define CURRENT_NEXT "current.next"
#define JOURNAL "journal"
#define JOURNAL_NEXT "journal.next"
#define USE_SAVE "managed_save"
#define USE_LOAD "exact_load"
#define GAME_PREFIX "BASLUS-21621Save"

/* ------------------------------------------------------------------ small helpers */
static int refuse(Mpr *m, P3Refusal *why, const char *code, const char *owner, const char *phase, const char *key, const char *expected,
                  const char *actual)
{
    P3Refusal tmp;
    if (!why) why = &tmp;
    p3_refuse(why, code, owner, phase, key ? key : "", expected ? expected : "", actual ? actual : "");
    if (m) m->last = *why;
    return -1;
}
static int io_code(int e) { return e == ENOSPC ? 1 : 0; }
static int refuse_io(Mpr *m, P3Refusal *why, const char *phase, const char *key)
{
    char e[24];
    int saved = errno;
    snprintf(e, sizeof e, "errno-%d", saved);
    return refuse(m, why, io_code(saved) ? "NOSPACE" : "IO", "state", phase, key, "", e);
}
static int join(char *out, size_t cap, const char *a, const char *b)
{
    int n = snprintf(out, cap, "%s/%s", a, b);
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}
static void hex16(uint64_t v, char *out)
{
    static const char hx[] = "0123456789abcdef";
    for (int i = 15; i >= 0; i--) { out[i] = hx[v & 15]; v >>= 4; }
    out[16] = '\0';
}
static void slot_name(unsigned index, char out[16]) { snprintf(out, 16, "journey-%02u", index); }

int mpr_slot_of(const char *gameFolder, unsigned *index)
{
    size_t n = sizeof GAME_PREFIX - 1;
    const char *s;
    if (!gameFolder || strncmp(gameFolder, GAME_PREFIX, n)) return -1;
    s = gameFolder + n;
    if (s[0] >= '0' && s[0] <= '9' && !s[1]) { *index = (unsigned)(s[0] - '0'); return 0; }
    if (s[0] == '1' && s[1] >= '0' && s[1] <= '5' && !s[2]) { *index = 10u + (unsigned)(s[1] - '0'); return 0; }
    return -1;                       /* SaveG<N> (Answer), alternate ids, other games: not a managed slot */
}

static int slot_dir(const Mpr *m, const char *card, unsigned index, char *out, size_t cap)
{
    char sn[16];
    int n;
    if (index >= MPR_SLOTS || !card || strcmp(card, "mc0") != 0) return -1;      /* the first card only, for now */
    slot_name(index, sn);
    n = snprintf(out, cap, "%s/%s/%s", m->root, card, sn);
    return n < 0 || (size_t)n >= cap ? -1 : 0;
}

/* writes a small file durably through a temp name: create temp, write, sync, atomic durable replace */
static int write_replace(Mpr *m, const char *dir, const char *tmpName, const char *name, const void *p, size_t n)
{
    char tmp[MPR_PATH_CAP], dst[MPR_PATH_CAP];
    int k;
    if (join(tmp, sizeof tmp, dir, tmpName) || join(dst, sizeof dst, dir, name)) { errno = ENAMETOOLONG; return -1; }
    k = m->fs->kind(m->fs->self, tmp);
    if (k < 0) return -1;
    if (k == MPR_FILE && m->fs->remove(m->fs->self, tmp)) return -1;   /* a stale temp of ours (killed before its replace) */
    if (k == MPR_DIR) { errno = EISDIR; return -1; }
    if (m->fs->create(m->fs->self, tmp) || m->fs->write_at(m->fs->self, tmp, 0, p, n) || m->fs->sync_file(m->fs->self, tmp) ||
        m->fs->replace(m->fs->self, tmp, dst))
        return -1;
    return 0;
}

static int read_file(Mpr *m, const char *dir, const char *name, uint8_t *buf, size_t cap, size_t *len)
{
    char path[MPR_PATH_CAP];
    if (join(path, sizeof path, dir, name)) { errno = ENAMETOOLONG; return -1; }
    return m->fs->read(m->fs->self, path, buf, cap, len);
}

/* ------------------------------------------------------------------ init / registry */
static uint64_t default_nonce(void *user)
{
    static uint64_t counter;
    (void)user;
    return ++counter;
}

int mpr_init(Mpr *m, const MprFs *fs, const char *save_root, const char *profile, uint64_t (*nonce)(void *), void *nonceUser, P3Refusal *why)
{
    char path[MPR_PATH_CAP];
    static const char *const parts[] = {"orpheus-managed", "v1"};
    memset(m, 0, sizeof *m);
    m->fs = fs;
    m->edge = -1;
    m->nonce = nonce ? nonce : default_nonce;
    m->nonceUser = nonceUser;
    if (!profile || !mw_key_ok(profile, strlen(profile)) || strlen(profile) > MPR_PROFILE_MAX)
        return refuse(m, why, "PROFILE", "state", "init", "profile", "a canonical key", profile ? profile : "");
    snprintf(m->profile, sizeof m->profile, "%s", profile);
    m->scratch = malloc(MPR_DOC_BYTES);
    m->scratch2 = malloc(MPR_FILE_BYTES);
    for (unsigned i = 0; i < MPR_FILES; i++) m->file[i].bytes = malloc(MPR_FILE_BYTES);
    for (unsigned i = 0; i < MPR_PARTS_MAX; i++) { m->part[i].bytes = malloc(MPR_PART_BYTES); m->carry[i].bytes = malloc(MPR_PART_BYTES); }
    if (!m->scratch || !m->scratch2) { mpr_free(m); return refuse(m, why, "MEMORY", "state", "init", "", "", ""); }
    for (unsigned i = 0; i < MPR_FILES; i++) if (!m->file[i].bytes) { mpr_free(m); return refuse(m, why, "MEMORY", "state", "init", "", "", ""); }
    for (unsigned i = 0; i < MPR_PARTS_MAX; i++)
        if (!m->part[i].bytes || !m->carry[i].bytes) { mpr_free(m); return refuse(m, why, "MEMORY", "state", "init", "", "", ""); }
    /* the namespace: <save root>/orpheus-managed/v1/<profile>; never an ordinary card folder */
    if (snprintf(path, sizeof path, "%s", save_root) >= (int)sizeof path) { mpr_free(m); return refuse(m, why, "PATH", "state", "init", "", "", ""); }
    for (unsigned i = 0; i < 3; i++) {
        const char *p = i < 2 ? parts[i] : m->profile;
        size_t l = strlen(path);
        int k;
        if (snprintf(path + l, sizeof path - l, "/%s", p) >= (int)(sizeof path - l)) { mpr_free(m); return refuse(m, why, "PATH", "state", "init", "", "", ""); }
        k = fs->kind(fs->self, path);
        if (k == MPR_ABSENT && fs->mkdir(fs->self, path) && errno != EEXIST) { int r = refuse_io(m, why, "init", p); mpr_free(m); return r; }
        if (k > 0 && k != MPR_DIR) { mpr_free(m); return refuse(m, why, "PATH", "state", "init", p, "a folder", "a file"); }
        if (k < 0) { mpr_free(m); return refuse(m, why, "PATH", "state", "init", p, "a folder", "a link or unreadable"); }
    }
    snprintf(m->root, sizeof m->root, "%s", path);
    return 0;
}

void mpr_free(Mpr *m)
{
    if (m->locked) { m->fs->unlock(m->fs->self, m->lockToken); m->locked = 0; }
    free(m->scratch); m->scratch = NULL;
    free(m->scratch2); m->scratch2 = NULL;
    for (unsigned i = 0; i < MPR_FILES; i++) { free(m->file[i].bytes); m->file[i].bytes = NULL; }
    for (unsigned i = 0; i < MPR_PARTS_MAX; i++) { free(m->part[i].bytes); free(m->carry[i].bytes); m->part[i].bytes = m->carry[i].bytes = NULL; }
}

static int find_reg(const Mpr *m, const char *owner)
{
    for (unsigned i = 0; i < m->nreg; i++) if (!strcmp(m->reg[i].owner, owner)) return (int)i;
    return -1;
}
static int use_index(const PcParticipant *p, const char *use)
{
    for (unsigned i = 0; i < p->uses; i++) if (!strcmp(p->use[i], use)) return (int)i;
    return -1;
}

int mpr_register(Mpr *m, const PcParticipant *p, const MprOps *ops, P3Refusal *why)
{
    uint8_t buf[1024];
    size_t n;
    if (m->sealed) return refuse(m, why, "SEALED", p->owner, "register", "", "", "");
    if (m->nreg >= MPR_PARTS_MAX) return refuse(m, why, "CAPACITY", p->owner, "register", "", "<=8", "");
    if (find_reg(m, p->owner) >= 0) return refuse(m, why, "DUPLICATE_OWNER", p->owner, "register", "", "", "");
    /* the record goes through its canonical codec (USE / LIMIT / SELF_EDGE refusals are the codec's) */
    n = pc_participant_encode(p, buf, sizeof buf);
    if (!n) return refuse(m, why, "WIRE", p->owner, "register", "", "", "");
    if (pc_participant_decode(buf, n, &m->reg[m->nreg], why)) { if (why) m->last = *why; return -1; }
    for (unsigned u = 0; u < m->reg[m->nreg].uses; u++)
        if (m->reg[m->nreg].maxBytes[u] > MPR_PART_BYTES && (!strcmp(m->reg[m->nreg].use[u], USE_SAVE) || !strcmp(m->reg[m->nreg].use[u], USE_LOAD)))
            return refuse(m, why, "LIMIT", p->owner, "register", m->reg[m->nreg].use[u], "<=65536", "");
    if (!ops || !ops->capture || !ops->validate || !ops->commit) return refuse(m, why, "OPS", p->owner, "register", "", "", "");
    m->ops[m->nreg] = *ops;
    m->nreg++;
    return 0;
}

int mpr_seal(Mpr *m, P3Refusal *why)
{
    int done[MPR_PARTS_MAX] = {0};
    unsigned placed = 0;
    for (unsigned i = 0; i < m->nreg; i++)
        for (unsigned j = 0; j < m->reg[i].after; j++)
            if (find_reg(m, m->reg[i].afterOwner[j]) < 0) return refuse(m, why, "UNKNOWN_AFTER", m->reg[i].owner, "seal", m->reg[i].afterOwner[j], "", "");
    /* Kahn, the smallest ready owner first: the order does not depend on registration order */
    while (placed < m->nreg) {
        int best = -1;
        for (unsigned i = 0; i < m->nreg; i++) {
            int ready = !done[i];
            for (unsigned j = 0; ready && j < m->reg[i].after; j++) ready = done[find_reg(m, m->reg[i].afterOwner[j])];
            if (ready && (best < 0 || strcmp(m->reg[i].owner, m->reg[best].owner) < 0)) best = (int)i;
        }
        if (best < 0) {
            char left[64] = "";
            size_t l = 0;
            for (unsigned i = 0; i < m->nreg && l < sizeof left; i++)
                if (!done[i]) l += (size_t)snprintf(left + l, sizeof left - l, "%s%s", l ? ">" : "", m->reg[i].owner);
            return refuse(m, why, "CYCLE", "state", "seal", left, "", "");
        }
        done[best] = 1;
        m->order[placed++] = (unsigned)best;
    }
    m->sealed = 1;
    return 0;
}

const char *mpr_order(const Mpr *m, unsigned i) { return i < m->nreg ? m->reg[m->order[i]].owner : NULL; }

/* ------------------------------------------------------------------ documents */
typedef struct Journal {
    char state[16];                 /* pending | decided */
    uint64_t nonce, newGeneration, oldGeneration;
    char dir[48], oldDir[48];       /* oldDir "" = no old pair */
    int hasManifest, hasOldManifest;
    uint8_t manifest[32], oldManifest[32];
} Journal;

static size_t journal_encode(const Journal *j, uint8_t *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;
    mw_begin(&w, buf, cap, "p3.pair.journal", 1);
    mw_fk(&w, "dir", j->dir);
    if (j->hasManifest) mw_fhash(&w, "manifest", j->manifest);
    mw_fu64(&w, "new_generation", j->newGeneration);
    mw_fu64(&w, "nonce", j->nonce);
    if (j->oldDir[0]) mw_fk(&w, "old_dir", j->oldDir);
    mw_fu64(&w, "old_generation", j->oldGeneration);
    if (j->hasOldManifest) mw_fhash(&w, "old_manifest", j->oldManifest);
    mw_fk(&w, "state", j->state);
    return mw_end(&w, &len) ? 0 : len;
}

static int journal_decode(const uint8_t *b, size_t n, Journal *j)
{
    MwDoc d;
    MwSpan v;
    size_t at;
    char k[MW_KEY_MAX + 1];
    memset(j, 0, sizeof *j);
    if (mw_parse(b, n, &d, &at) || strcmp(d.domain, "p3.pair.journal") || d.version != 1) return -1;
    if (mw_count(d.root) > 8) return -1;
    if (mw_find(d.root, "dir", &v) != 1 || mw_get_k(v, k) || strlen(k) >= sizeof j->dir) return -1;
    snprintf(j->dir, sizeof j->dir, "%s", k);
    if (mw_find(d.root, "manifest", &v) == 1) { if (mw_get_hash(v, j->manifest)) return -1; j->hasManifest = 1; }
    if (mw_find(d.root, "new_generation", &v) != 1 || mw_get_u64(v, &j->newGeneration)) return -1;
    if (mw_find(d.root, "nonce", &v) != 1 || mw_get_u64(v, &j->nonce)) return -1;
    if (mw_find(d.root, "old_dir", &v) == 1) {
        if (mw_get_k(v, k) || strlen(k) >= sizeof j->oldDir) return -1;
        snprintf(j->oldDir, sizeof j->oldDir, "%s", k);
    }
    if (mw_find(d.root, "old_generation", &v) != 1 || mw_get_u64(v, &j->oldGeneration)) return -1;
    if (mw_find(d.root, "old_manifest", &v) == 1) { if (mw_get_hash(v, j->oldManifest)) return -1; j->hasOldManifest = 1; }
    if (mw_find(d.root, "state", &v) != 1 || mw_get_k(v, k) || strlen(k) >= sizeof j->state) return -1;
    snprintf(j->state, sizeof j->state, "%s", k);
    if (strcmp(j->state, "pending") && strcmp(j->state, "decided")) return -1;
    if (!strcmp(j->state, "decided") != !!j->hasManifest) return -1;
    if (!j->oldDir[0] != !j->hasOldManifest || (!j->oldDir[0] && j->oldGeneration)) return -1;
    if (j->dir[0] != 'g' || !strcmp(j->dir, j->oldDir) || j->newGeneration != j->oldGeneration + 1) return -1;
    return 0;
}

static size_t current_encode(const char *dir, uint64_t gen, const uint8_t manifest[32], uint8_t *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;
    mw_begin(&w, buf, cap, "p3.pair.current", 1);
    mw_fk(&w, "dir", dir);
    mw_fu64(&w, "generation", gen);
    mw_fhash(&w, "manifest", manifest);
    return mw_end(&w, &len) ? 0 : len;
}

static int current_decode(const uint8_t *b, size_t n, char dir[48], uint64_t *gen, uint8_t manifest[32])
{
    MwDoc d;
    MwSpan v;
    size_t at;
    char k[MW_KEY_MAX + 1];
    if (mw_parse(b, n, &d, &at) || strcmp(d.domain, "p3.pair.current") || d.version != 1 || mw_count(d.root) != 3) return -1;
    if (mw_find(d.root, "dir", &v) != 1 || mw_get_k(v, k) || strlen(k) >= 48 || k[0] != 'g') return -1;
    snprintf(dir, 48, "%s", k);
    if (mw_find(d.root, "generation", &v) != 1 || mw_get_u64(v, gen) || *gen == 0) return -1;
    if (mw_find(d.root, "manifest", &v) != 1 || mw_get_hash(v, manifest)) return -1;
    return 0;
}

/* the generation's manifest (p3.pair v1); the hash of these bytes is the pair's identity (it excludes itself) */
static size_t manifest_encode(const Mpr *m, const MprPairInfo *info, const char *card, unsigned index, const MprPart *parts, unsigned nparts,
                              uint8_t *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;
    mw_begin(&w, buf, cap, "p3.pair", 1);
    mw_key(&w, "files");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < MPR_FILES; i++) {
        mw_rec_begin(&w);
        mw_fhash(&w, "hash", info->fileHash[i]);
        mw_fk(&w, "name", kRoles[i]);
        mw_fu64(&w, "size", info->fileLen[i]);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_fu64(&w, "format", MPR_FORMAT);
    mw_fu64(&w, "generation", info->generation);
    mw_fhash(&w, "lineage", info->lineage);
    if (info->hasParent) mw_fhash(&w, "parent", info->parent);
    mw_key(&w, "parts");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < nparts; i++) {
        uint8_t h[32];
        mw_digest(parts[i].bytes, parts[i].len, h);
        mw_rec_begin(&w);
        mw_fhash(&w, "hash", h);
        mw_fk(&w, "owner", parts[i].owner);
        mw_fbool(&w, "required", parts[i].required);
        mw_fu64(&w, "schema", parts[i].schema);
        mw_fu64(&w, "size", parts[i].len);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_key(&w, "slot");
    mw_rec_begin(&w);
    mw_fk(&w, "card", card);
    mw_fu64(&w, "index", index);
    mw_fk(&w, "kind", "journey");
    mw_fk(&w, "namespace", "managed");
    mw_fk(&w, "profile", m->profile);
    mw_rec_end(&w);
    mw_fk(&w, "use", USE_SAVE);
    return mw_end(&w, &len) ? 0 : len;
}

static size_t parts_encode(const MprPart *parts, unsigned nparts, uint8_t *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;
    mw_begin(&w, buf, cap, "p3.pair.parts", 1);
    mw_key(&w, "parts");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < nparts; i++) {
        mw_rec_begin(&w);
        mw_key(&w, "bytes");
        mw_bytes(&w, parts[i].bytes, parts[i].len);
        mw_fk(&w, "owner", parts[i].owner);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    return mw_end(&w, &len) ? 0 : len;
}

/* ------------------------------------------------------------------ verification of one generation */
/* Reads and checks a generation folder: the manifest (its hash = expect when given), the slot it names, every game file's size
 * and hash, the parts document and every part's hash. info is filled; with `l` the verified bytes are kept (a load). */
static int verify_generation(Mpr *m, const char *card, unsigned index, const char *slotDir, const char *dirName, const uint8_t *expect,
                             uint64_t expectGeneration, MprPairInfo *info, MprLoad *l, P3Refusal *why)
{
    char gdir[MPR_PATH_CAP], k[MW_KEY_MAX + 1];
    uint8_t h[32];
    size_t n = 0, at;
    MwDoc d;
    MwSpan v, files, parts, slot;
    uint64_t u;
    uint8_t *doc = m->scratch;
    struct { char owner[MW_KEY_MAX + 1]; uint8_t hash[32]; uint64_t size, schema; int required; } want[MPR_PARTS_MAX];
    unsigned nwant;

    memset(info, 0, sizeof *info);
    if (join(gdir, sizeof gdir, slotDir, dirName)) return refuse(m, why, "PATH", "state", "verify", dirName, "", "");
    if (m->fs->kind(m->fs->self, gdir) != MPR_DIR) return refuse(m, why, "INTEGRITY", "state", "verify", dirName, "a generation folder", "missing");
    if (read_file(m, gdir, MANIFEST_FILE, doc, MPR_DOC_BYTES, &n)) return refuse(m, why, "INTEGRITY", "state", "verify", MANIFEST_FILE, "", "unreadable");
    mw_digest(doc, n, h);
    if (expect && memcmp(h, expect, 32)) return refuse(m, why, "INTEGRITY", "state", "verify", MANIFEST_FILE, "the bound manifest", "changed");
    if (mw_parse(doc, n, &d, &at) || strcmp(d.domain, "p3.pair") || d.version != 1)
        return refuse(m, why, "INTEGRITY", "state", "verify", MANIFEST_FILE, "p3.pair v1", "malformed");
    if (mw_find(d.root, "format", &v) != 1 || mw_get_u64(v, &u) || u != MPR_FORMAT)
        return refuse(m, why, "VERSION", "state", "verify", "format", "1", "other");
    if (mw_find(d.root, "use", &v) != 1 || mw_get_k(v, k) || strcmp(k, USE_SAVE)) return refuse(m, why, "INTEGRITY", "state", "verify", "use", "", "");
    if (mw_find(d.root, "generation", &v) != 1 || mw_get_u64(v, &info->generation) || (expectGeneration && info->generation != expectGeneration))
        return refuse(m, why, "INTEGRITY", "state", "verify", "generation", "", "");
    if (mw_find(d.root, "lineage", &v) != 1 || mw_get_hash(v, info->lineage)) return refuse(m, why, "INTEGRITY", "state", "verify", "lineage", "", "");
    if (mw_find(d.root, "parent", &v) == 1) { if (mw_get_hash(v, info->parent)) return refuse(m, why, "INTEGRITY", "state", "verify", "parent", "", ""); info->hasParent = 1; }
    /* the slot it names: a generation copied loosely from another slot or profile is not this slot's (no attachment by bytes) */
    if (mw_find(d.root, "slot", &slot) != 1 || mw_type(slot) != MW_REC) return refuse(m, why, "INTEGRITY", "state", "verify", "slot", "", "");
    {
        char sc[MW_KEY_MAX + 1] = "", sk[MW_KEY_MAX + 1] = "", sn[MW_KEY_MAX + 1] = "", sp[MW_KEY_MAX + 1] = "";
        uint64_t si = 99;
        if (mw_find(slot, "card", &v) == 1) mw_get_k(v, sc);
        if (mw_find(slot, "kind", &v) == 1) mw_get_k(v, sk);
        if (mw_find(slot, "namespace", &v) == 1) mw_get_k(v, sn);
        if (mw_find(slot, "profile", &v) == 1) mw_get_k(v, sp);
        if (mw_find(slot, "index", &v) == 1) mw_get_u64(v, &si);
        if (strcmp(sc, card) || strcmp(sk, "journey") || strcmp(sn, "managed") || strcmp(sp, m->profile) || si != index)
            return refuse(m, why, "SLOT_MISMATCH", "state", "verify", "slot", "this managed slot", "another slot or profile");
    }
    if (mw_find(d.root, "files", &files) != 1 || mw_type(files) != MW_SEQ || mw_count(files) != MPR_FILES)
        return refuse(m, why, "INTEGRITY", "state", "verify", "files", "", "");
    for (unsigned i = 0; i < MPR_FILES; i++) {
        MwSpan f;
        uint64_t size;
        char gameName[40];
        size_t got = 0;
        if (mw_seq_at(files, i, &f) != 1 || mw_find(f, "name", &v) != 1 || mw_get_k(v, k) || strcmp(k, kRoles[i]) ||
            mw_find(f, "size", &v) != 1 || mw_get_u64(v, &size) || size > MPR_FILE_BYTES || mw_find(f, "hash", &v) != 1 ||
            mw_get_hash(v, info->fileHash[i]))
            return refuse(m, why, "INTEGRITY", "state", "verify", "files", "", "");
        info->fileLen[i] = (size_t)size;
        if (i == 0) snprintf(gameName, sizeof gameName, GAME_PREFIX "%u", index);
        else snprintf(gameName, sizeof gameName, "%s", kRoles[i]);
        if (read_file(m, gdir, gameName, m->scratch2, MPR_FILE_BYTES, &got) || got != size)
            return refuse(m, why, "INTEGRITY", "state", "verify", kRoles[i], "present, bound size", "missing or resized");
        mw_digest(m->scratch2, got, h);
        if (memcmp(h, info->fileHash[i], 32)) return refuse(m, why, "INTEGRITY", "state", "verify", kRoles[i], "the bound bytes", "changed");
        if (l) {
            l->file[i] = malloc(got ? got : 1);
            if (!l->file[i]) return refuse(m, why, "MEMORY", "state", "verify", "", "", "");
            memcpy(l->file[i], m->scratch2, got);
            l->len[i] = got;
        }
    }
    if (mw_find(d.root, "parts", &parts) != 1 || mw_type(parts) != MW_SEQ || mw_count(parts) > MPR_PARTS_MAX)
        return refuse(m, why, "INTEGRITY", "state", "verify", "parts", "", "");
    nwant = mw_count(parts);
    for (unsigned i = 0; i < nwant; i++) {
        MwSpan p;
        if (mw_seq_at(parts, i, &p) != 1 || mw_find(p, "owner", &v) != 1 || mw_get_k(v, want[i].owner) || mw_find(p, "hash", &v) != 1 ||
            mw_get_hash(v, want[i].hash) || mw_find(p, "size", &v) != 1 || mw_get_u64(v, &want[i].size) || want[i].size > MPR_PART_BYTES ||
            mw_find(p, "schema", &v) != 1 || mw_get_u64(v, &want[i].schema) || mw_find(p, "required", &v) != 1 || mw_get_bool(v, &want[i].required))
            return refuse(m, why, "INTEGRITY", "state", "verify", "parts", "", "");
        for (unsigned j = 0; j < i; j++) if (!strcmp(want[j].owner, want[i].owner)) return refuse(m, why, "INTEGRITY", "state", "verify", "parts", "unique owners", want[i].owner);
    }
    /* the manifest's own hash is the identity: keep it before the scratch is reused for the parts document */
    mw_digest(doc, n, info->manifest);
    if (read_file(m, gdir, PARTS_FILE, doc, MPR_DOC_BYTES, &n)) return refuse(m, why, "INTEGRITY", "state", "verify", PARTS_FILE, "", "unreadable");
    if (mw_parse(doc, n, &d, &at) || strcmp(d.domain, "p3.pair.parts") || d.version != 1 || mw_find(d.root, "parts", &parts) != 1 ||
        mw_type(parts) != MW_SEQ || mw_count(parts) != nwant)
        return refuse(m, why, "INTEGRITY", "state", "verify", PARTS_FILE, "", "malformed");
    for (unsigned i = 0; i < nwant; i++) {
        MwSpan p, b;
        if (mw_seq_at(parts, i, &p) != 1 || mw_find(p, "owner", &v) != 1 || mw_get_k(v, k) || strcmp(k, want[i].owner) || mw_find(p, "bytes", &b) != 1 ||
            mw_type(b) != MW_BYTES)
            return refuse(m, why, "INTEGRITY", "state", "verify", PARTS_FILE, want[i].owner, "malformed");
        /* BYTES = tag, u32 length, bytes */
        {
            uint32_t bl = (uint32_t)b.p[1] | (uint32_t)b.p[2] << 8 | (uint32_t)b.p[3] << 16 | (uint32_t)b.p[4] << 24;
            if (bl != want[i].size) return refuse(m, why, "INTEGRITY", "state", "verify", want[i].owner, "the bound size", "resized");
            mw_digest(b.p + 5, bl, h);
            if (memcmp(h, want[i].hash, 32)) return refuse(m, why, "INTEGRITY", "state", "verify", want[i].owner, "the bound bytes", "changed");
            if (l) {
                MprPart *lp = &l->part[i];
                snprintf(lp->owner, sizeof lp->owner, "%s", want[i].owner);
                lp->schema = want[i].schema;
                lp->required = want[i].required;
                lp->len = bl;
                lp->bytes = malloc(bl ? bl : 1);
                if (!lp->bytes) return refuse(m, why, "MEMORY", "state", "verify", "", "", "");
                memcpy(lp->bytes, b.p + 5, bl);
                l->nparts = i + 1;
            }
        }
    }
    info->present = 1;
    snprintf(info->dir, sizeof info->dir, "%s", dirName);
    return 0;
}

/* the installed generation: current -> verify. 0 (info->present 0 = no pair), -1 refused */
static int read_current(Mpr *m, const char *card, unsigned index, const char *slotDir, MprPairInfo *info, MprLoad *l, P3Refusal *why)
{
    char path[MPR_PATH_CAP], dir[48];
    uint8_t buf[256], manifest[32];
    size_t n = 0;
    uint64_t gen = 0;
    int k;
    memset(info, 0, sizeof *info);
    if (join(path, sizeof path, slotDir, CURRENT)) return refuse(m, why, "PATH", "state", "current", "", "", "");
    k = m->fs->kind(m->fs->self, path);
    if (k == MPR_ABSENT) return 0;
    if (k != MPR_FILE || m->fs->read(m->fs->self, path, buf, sizeof buf, &n) || current_decode(buf, n, dir, &gen, manifest))
        return refuse(m, why, "INTEGRITY", "state", "current", CURRENT, "p3.pair.current v1", "unreadable or malformed");
    return verify_generation(m, card, index, slotDir, dir, manifest, gen, info, l, why);
}

/* removes a generation folder WE own: only the names a generation can hold; anything else is preserved (and refused) */
static int remove_generation(Mpr *m, const char *slotDir, const char *dirName, unsigned index)
{
    char gdir[MPR_PATH_CAP], path[MPR_PATH_CAP], gameName[40];
    const char *names[5];
    int k;
    if (join(gdir, sizeof gdir, slotDir, dirName)) return -1;
    k = m->fs->kind(m->fs->self, gdir);
    if (k == MPR_ABSENT) return 0;
    if (k != MPR_DIR) return -1;
    snprintf(gameName, sizeof gameName, GAME_PREFIX "%u", index);
    names[0] = gameName; names[1] = "icon.ico"; names[2] = "icon.sys"; names[3] = PARTS_FILE; names[4] = MANIFEST_FILE;
    for (unsigned i = 0; i < 5; i++) {
        if (join(path, sizeof path, gdir, names[i])) return -1;
        k = m->fs->kind(m->fs->self, path);
        if (k < 0 || k == MPR_DIR) return -1;
        if (k == MPR_FILE && m->fs->remove(m->fs->self, path)) return -1;
    }
    if (m->fs->rmdir(m->fs->self, gdir)) return -1;        /* an unexpected entry left inside: ENOTEMPTY, the folder stays */
    return 0;
}

static int remove_if(Mpr *m, const char *dir, const char *name)
{
    char path[MPR_PATH_CAP];
    int k;
    if (join(path, sizeof path, dir, name)) return -1;
    k = m->fs->kind(m->fs->self, path);
    if (k == MPR_ABSENT) return 0;
    if (k != MPR_FILE) return -1;
    return m->fs->remove(m->fs->self, path);
}

/* ------------------------------------------------------------------ recovery (under the slot lock) */
static const char *recover_locked(Mpr *m, const char *card, unsigned index, const char *slotDir, P3Refusal *why)
{
    char path[MPR_PATH_CAP], cdir[48];
    uint8_t buf[512], cman[32];
    size_t n = 0;
    uint64_t cgen = 0;
    Journal j;
    int k, hasCurrent = 0;
    MprPairInfo info;

    if (join(path, sizeof path, slotDir, JOURNAL)) { refuse(m, why, "PATH", "state", "recover", "", "", ""); return NULL; }
    k = m->fs->kind(m->fs->self, path);
    if (k < 0 || k == MPR_DIR) { refuse(m, why, "RECOVERY_REQUIRED", "state", "recover", JOURNAL, "a journal file", "unreadable"); return NULL; }
    if (k == MPR_ABSENT) {
        /* temps of ours that never replaced anything: a journal.next without a journal was never the record of a transaction, a
         * current.next without a journal was never installed */
        if (remove_if(m, slotDir, JOURNAL_NEXT) || remove_if(m, slotDir, CURRENT_NEXT)) { refuse_io(m, why, "recover", "temp"); return NULL; }
        return "clean";
    }
    m->recoveries++;
    if (m->fs->read(m->fs->self, path, buf, sizeof buf, &n) || journal_decode(buf, n, &j)) {
        refuse(m, why, "RECOVERY_REQUIRED", "state", "recover", JOURNAL, "p3.pair.journal v1", "torn or malformed (everything preserved)");
        return NULL;
    }
    /* the current pointer must be the old pair (pending) or the old or the new (decided) */
    if (join(path, sizeof path, slotDir, CURRENT)) { refuse(m, why, "PATH", "state", "recover", "", "", ""); return NULL; }
    k = m->fs->kind(m->fs->self, path);
    if (k == MPR_FILE) {
        if (m->fs->read(m->fs->self, path, buf, sizeof buf, &n) || current_decode(buf, n, cdir, &cgen, cman)) {
            refuse(m, why, "RECOVERY_REQUIRED", "state", "recover", CURRENT, "p3.pair.current v1", "torn or malformed (everything preserved)");
            return NULL;
        }
        hasCurrent = 1;
    } else if (k != MPR_ABSENT) {
        refuse(m, why, "RECOVERY_REQUIRED", "state", "recover", CURRENT, "a file", "other");
        return NULL;
    }
    {
        int isOld = j.oldDir[0] ? hasCurrent && !strcmp(cdir, j.oldDir) && cgen == j.oldGeneration && !memcmp(cman, j.oldManifest, 32) : !hasCurrent;
        int isNew = hasCurrent && !strcmp(cdir, j.dir) && cgen == j.newGeneration && j.hasManifest && !memcmp(cman, j.manifest, 32);
        if (!strcmp(j.state, "pending")) {
            if (!isOld) {
                refuse(m, why, "RECOVERY_REQUIRED", "state", "recover", CURRENT, "the old pair of a pending transaction", "something else (preserved)");
                return NULL;
            }
            /* nothing was decided: the owned staging folder goes, the old pair (or its absence) stays */
            if (remove_generation(m, slotDir, j.dir, index) || remove_if(m, slotDir, JOURNAL_NEXT) || remove_if(m, slotDir, CURRENT_NEXT) ||
                m->fs->sync_dir(m->fs->self, slotDir) || remove_if(m, slotDir, JOURNAL) || m->fs->sync_dir(m->fs->self, slotDir)) {
                refuse_io(m, why, "recover", "restore-old");
                return NULL;
            }
            return "restored-old";
        }
        /* decided: finish the verified new pair */
        if (!isOld && !isNew) {
            refuse(m, why, "RECOVERY_REQUIRED", "state", "recover", CURRENT, "the old or the new pair", "something else (preserved)");
            return NULL;
        }
        if (verify_generation(m, card, index, slotDir, j.dir, j.manifest, j.newGeneration, &info, NULL, why)) {
            refuse(m, why, "RECOVERY_REQUIRED", "state", "recover", j.dir, "the decided generation verified", "unverifiable (preserved)");
            return NULL;
        }
        if (!isNew) {
            size_t cl = current_encode(j.dir, j.newGeneration, j.manifest, buf, sizeof buf);
            if (!cl || remove_if(m, slotDir, JOURNAL_NEXT) || write_replace(m, slotDir, CURRENT_NEXT, CURRENT, buf, cl)) {
                refuse_io(m, why, "recover", "install");
                return NULL;
            }
        }
        if ((j.oldDir[0] && remove_generation(m, slotDir, j.oldDir, index)) || remove_if(m, slotDir, JOURNAL_NEXT) ||
            remove_if(m, slotDir, CURRENT_NEXT) || m->fs->sync_dir(m->fs->self, slotDir) || remove_if(m, slotDir, JOURNAL) ||
            m->fs->sync_dir(m->fs->self, slotDir)) {
            refuse_io(m, why, "recover", "cleanup");
            return NULL;
        }
        return "finished-new";
    }
}

static int ensure_slot(Mpr *m, const char *card, unsigned index, char *slotDir, size_t cap, int create, P3Refusal *why)
{
    char cdir[MPR_PATH_CAP];
    int k;
    if (slot_dir(m, card, index, slotDir, cap)) return refuse(m, why, "SLOT", "state", "slot", card ? card : "", "mc0, 0..15", "");
    if (join(cdir, sizeof cdir, m->root, card)) return refuse(m, why, "PATH", "state", "slot", "", "", "");
    k = m->fs->kind(m->fs->self, cdir);
    if (k == MPR_ABSENT && create) {
        if (m->fs->mkdir(m->fs->self, cdir) && errno != EEXIST) return refuse_io(m, why, "slot", card);
        k = MPR_DIR;
    }
    if (k == MPR_ABSENT) return 1;
    if (k != MPR_DIR) return refuse(m, why, "PATH", "state", "slot", card, "a folder", "other");
    k = m->fs->kind(m->fs->self, slotDir);
    if (k == MPR_ABSENT && create) {
        if (m->fs->mkdir(m->fs->self, slotDir) && errno != EEXIST) return refuse_io(m, why, "slot", "slot");
        if (m->fs->sync_dir(m->fs->self, cdir)) return refuse_io(m, why, "slot", "sync");
        k = MPR_DIR;
    }
    if (k == MPR_ABSENT) return 1;
    if (k != MPR_DIR) return refuse(m, why, "PATH", "state", "slot", "slot", "a folder", "other");
    return 0;
}

static int lock_slot(Mpr *m, const char *slotDir, P3Refusal *why)
{
    if (m->locked) return refuse(m, why, "BUSY", "state", "lock", "", "", "");
    memset(m->lockToken, 0, sizeof m->lockToken);
    if (m->fs->lock(m->fs->self, slotDir, m->lockToken)) return refuse(m, why, "BUSY", "state", "lock", "another process owns the slot", "", "");
    m->locked = 1;
    return 0;
}
static void unlock_slot(Mpr *m)
{
    if (m->locked) { m->fs->unlock(m->fs->self, m->lockToken); m->locked = 0; }
}

const char *mpr_recover(Mpr *m, const char *card, unsigned index, P3Refusal *why)
{
    char slotDir[MPR_PATH_CAP];
    const char *r;
    int e;
    if (m->busy) { refuse(m, why, "BUSY", "state", "recover", "", "", ""); return NULL; }
    e = ensure_slot(m, card, index, slotDir, sizeof slotDir, 0, why);
    if (e < 0) return NULL;
    if (e > 0) return "clean";
    if (lock_slot(m, slotDir, why)) return NULL;
    r = recover_locked(m, card, index, slotDir, why);
    unlock_slot(m);
    return r;
}

typedef struct CardScan { unsigned mask; } CardScan;
static void scan_slot(const char *name, void *user)
{
    CardScan *s = user;
    char want[16];
    for (unsigned i = 0; i < MPR_SLOTS; i++) { slot_name(i, want); if (!strcmp(name, want)) s->mask |= 1u << i; }
}

int mpr_recover_card(Mpr *m, const char *card, P3Refusal *why)
{
    char cdir[MPR_PATH_CAP];
    CardScan s = {0};
    int bad = 0;
    if (join(cdir, sizeof cdir, m->root, card)) return refuse(m, why, "PATH", "state", "recover", "", "", "");
    if (m->fs->kind(m->fs->self, cdir) == MPR_ABSENT) return 0;
    if (m->fs->list(m->fs->self, cdir, scan_slot, &s)) return refuse_io(m, why, "recover", card);
    for (unsigned i = 0; i < MPR_SLOTS; i++)
        if (s.mask & (1u << i)) if (!mpr_recover(m, card, i, why)) bad = 1;       /* one slot's refusal never blocks the others */
    return bad ? -1 : 0;
}

int mpr_status(Mpr *m, const char *card, unsigned index, MprPairInfo *info, P3Refusal *why)
{
    char slotDir[MPR_PATH_CAP];
    int e, r;
    memset(info, 0, sizeof *info);
    if (m->busy) return refuse(m, why, "BUSY", "state", "status", "", "", "");
    e = ensure_slot(m, card, index, slotDir, sizeof slotDir, 0, why);
    if (e < 0) return -1;
    if (e > 0) return 0;
    if (lock_slot(m, slotDir, why)) return -1;
    if (!recover_locked(m, card, index, slotDir, why)) { unlock_slot(m); return -1; }
    r = read_current(m, card, index, slotDir, info, NULL, why);
    unlock_slot(m);
    return r;
}

/* ------------------------------------------------------------------ save */
int mpr_in_txn(const Mpr *m) { return m->busy; }

static void reset_txn(Mpr *m)
{
    m->busy = 0;
    m->edge = -1;
    m->nparts = 0;
    for (unsigned i = 0; i < MPR_FILES; i++) { m->file[i].created = m->file[i].written = 0; m->file[i].len = 0; m->file[i].name[0] = '\0'; }
}

int mpr_begin(Mpr *m, const char *card, unsigned index, uint64_t expectedGeneration, P3Refusal *why)
{
    char slotDir[MPR_PATH_CAP], gdir[MPR_PATH_CAP], gn[17], nn[17];
    uint8_t buf[512];
    size_t jl;
    Journal j;
    const char *rec;

    if (!m->sealed) return refuse(m, why, "NOT_SEALED", "state", "begin", USE_SAVE, "", "");
    if (m->busy) return refuse(m, why, "BUSY", "state", "begin", USE_SAVE, "", "");
    for (unsigned i = 0; i < m->nreg; i++)
        if (m->reg[i].required && use_index(&m->reg[i], USE_SAVE) < 0)
            return refuse(m, why, "PARTICIPANT_MISSING", m->reg[i].owner, "begin", USE_SAVE, "", "");
    if (ensure_slot(m, card, index, slotDir, sizeof slotDir, 1, why)) return -1;
    if (lock_slot(m, slotDir, why)) return -1;                                           /* edge locked */
    rec = recover_locked(m, card, index, slotDir, why);                                  /* recovery before any managed access */
    if (!rec) { unlock_slot(m); return -1; }
    if (read_current(m, card, index, slotDir, &m->old, NULL, why)) {
        /* an unverifiable installed pair is preserved: no new generation is stacked on it */
        P3Refusal r = m->last;
        unlock_slot(m);
        if (why) *why = r;
        return -1;
    }
    if (expectedGeneration != MPR_ANY_GENERATION && expectedGeneration != (m->old.present ? m->old.generation : 0)) {
        char ex[24], ac[24];
        snprintf(ex, sizeof ex, "%llu", (unsigned long long)expectedGeneration);
        snprintf(ac, sizeof ac, "%llu", (unsigned long long)(m->old.present ? m->old.generation : 0));
        unlock_slot(m);
        return refuse(m, why, "GENERATION", "state", "begin", USE_SAVE, ex, ac);
    }
    reset_txn(m);
    snprintf(m->card, sizeof m->card, "%s", card);
    m->index = index;
    snprintf(m->slotDir, sizeof m->slotDir, "%s", slotDir);
    m->oldGeneration = m->old.present ? m->old.generation : 0;
    m->newGeneration = m->oldGeneration + 1;
    m->txnNonce = m->nonce(m->nonceUser);
    hex16(m->newGeneration, gn);
    hex16(m->txnNonce, nn);
    snprintf(m->genName, sizeof m->genName, "g%s-%s", gn, nn);
    m->edge = E_LOCKED;
    /* durable pending(old, new, txn) BEFORE the staging folder exists */
    memset(&j, 0, sizeof j);
    snprintf(j.state, sizeof j.state, "pending");
    j.nonce = m->txnNonce;
    j.newGeneration = m->newGeneration;
    j.oldGeneration = m->oldGeneration;
    snprintf(j.dir, sizeof j.dir, "%s", m->genName);
    if (m->old.present) { snprintf(j.oldDir, sizeof j.oldDir, "%s", m->old.dir); memcpy(j.oldManifest, m->old.manifest, 32); j.hasOldManifest = 1; }
    jl = journal_encode(&j, buf, sizeof buf);
    if (!jl) { unlock_slot(m); return refuse(m, why, "WIRE", "state", "begin", JOURNAL, "", ""); }
    if (write_replace(m, slotDir, JOURNAL_NEXT, JOURNAL, buf, jl)) {
        int r = refuse_io(m, why, "pending", JOURNAL);
        P3Refusal keep = m->last;
        /* a failed pending record may or may not be on the device: recovery decides (both outcomes are the old pair) */
        if (!recover_locked(m, card, index, slotDir, NULL)) m->last = keep;
        m->last = keep;
        if (why) *why = keep;
        unlock_slot(m);
        return r;
    }
    m->edge = E_PENDING;
    m->busy = 1;
    if (join(gdir, sizeof gdir, slotDir, m->genName) || m->fs->mkdir(m->fs->self, gdir) || m->fs->sync_dir(m->fs->self, slotDir)) {
        refuse_io(m, why, "staging", m->genName);
        {
            P3Refusal keep = m->last;
            mpr_abort(m);
            m->last = keep;
            if (why) *why = keep;
        }
        return -1;
    }
    m->edge = E_STAGING;
    return 0;
}

static int file_slot(const Mpr *m, const char *file)
{
    char gameName[40];
    if (!file) return -1;
    snprintf(gameName, sizeof gameName, GAME_PREFIX "%u", m->index);
    if (!strcmp(file, gameName)) return 0;
    if (!strcmp(file, "icon.ico")) return 1;
    if (!strcmp(file, "icon.sys")) return 2;
    return -1;
}

int mpr_route_create(Mpr *m, const char *file, P3Refusal *why)
{
    char gdir[MPR_PATH_CAP], path[MPR_PATH_CAP];
    int f = file_slot(m, file), existed = 0;
    MprFileBuf *b;
    if (!m->busy || m->edge != E_STAGING) return refuse(m, why, "ROUTE_MISS", "state", "create", file ? file : "", "an open transaction", "none");
    if (f < 0) return refuse(m, why, "ROUTE_MISS", "state", "create", file ? file : "", "image, icon.ico, icon.sys", "another file");
    b = &m->file[f];
    if (b->created) return 1;                            /* a retried create: the staged file exists (EEXIST), never re-seeded */
    if (join(gdir, sizeof gdir, m->slotDir, m->genName) || join(path, sizeof path, gdir, file)) return refuse(m, why, "PATH", "state", "create", "", "", "");
    b->len = 0;
    /* retail semantics: a file the old generation has exists (EEXIST), and a write keeps the bytes outside its range; the seed is the
     * old generation's VERIFIED bytes */
    if (m->old.present) {
        char odir[MPR_PATH_CAP];
        size_t got = 0;
        uint8_t h[32];
        if (join(odir, sizeof odir, m->slotDir, m->old.dir) || read_file(m, odir, file, b->bytes, MPR_FILE_BYTES, &got) || got != m->old.fileLen[f])
            return refuse(m, why, "INTEGRITY", "state", "create", file, "the old generation's file", "unreadable");
        mw_digest(b->bytes, got, h);
        if (memcmp(h, m->old.fileHash[f], 32)) return refuse(m, why, "INTEGRITY", "state", "create", file, "the old generation's bytes", "changed");
        b->len = got;
        existed = 1;
    }
    if (m->fs->create(m->fs->self, path)) return refuse_io(m, why, "create", file);
    if (existed && b->len && m->fs->write_at(m->fs->self, path, 0, b->bytes, b->len)) return refuse_io(m, why, "create", file);
    b->created = 1;
    snprintf(b->name, sizeof b->name, "%s", file);
    b->role = kRoles[f];
    return existed;
}

int mpr_route_write(Mpr *m, const char *file, uint64_t offset, const void *data, size_t size, P3Refusal *why)
{
    char gdir[MPR_PATH_CAP], path[MPR_PATH_CAP];
    int f = file_slot(m, file);
    MprFileBuf *b;
    if (!m->busy || m->edge != E_STAGING) return refuse(m, why, "ROUTE_MISS", "state", "write", file ? file : "", "an open transaction", "none");
    if (f < 0 || !m->file[f].created) return refuse(m, why, "ROUTE_MISS", "state", "write", file ? file : "", "a created file of the set", "other");
    b = &m->file[f];
    if (offset > MPR_FILE_BYTES || size > MPR_FILE_BYTES - offset) return refuse(m, why, "BOUNDS", "state", "write", file, "<= 262144", "");
    if (join(gdir, sizeof gdir, m->slotDir, m->genName) || join(path, sizeof path, gdir, file)) return refuse(m, why, "PATH", "state", "write", "", "", "");
    if (m->fs->write_at(m->fs->self, path, offset, data, size)) return refuse_io(m, why, "write", file);
    /* the owned shadow: what the staged file must hold, compared after the re-read */
    if (offset > b->len) memset(b->bytes + b->len, 0, (size_t)offset - b->len);
    memcpy(b->bytes + offset, data, size);
    if (offset + size > b->len) b->len = (size_t)(offset + size);
    b->written = 1;
    return 0;
}

int mpr_complete(const Mpr *m)
{
    if (!m->busy || m->edge != E_STAGING) return 0;
    for (unsigned i = 0; i < MPR_FILES; i++) if (!m->file[i].written) return 0;
    return 1;
}

static int stop_at(const char *stopAfter, int edge) { return stopAfter && stopAfter[0] && !strcmp(stopAfter, kEdges[edge]); }

/* the process is killed (tests): nothing more runs; the in-memory transaction is gone, the lock dies with the process */
void mpr_forget(Mpr *m)
{
    unlock_slot(m);
    reset_txn(m);
}

int mpr_publish(Mpr *m, const char *stopAfter, P3Refusal *why)
{
    char gdir[MPR_PATH_CAP], path[MPR_PATH_CAP], err[160];
    uint8_t buf[512];
    uint8_t *doc = m->scratch;
    size_t dl, jl, cl;
    MprPairInfo info;
    Journal j;
    unsigned np = 0;

    if (!m->busy || m->edge != E_STAGING) return refuse(m, why, "NO_TXN", "state", "publish", "", "", "");
    if (!mpr_complete(m)) { refuse(m, why, "INCOMPLETE", "state", "publish", "", "image, icon.ico, icon.sys", ""); goto cancel; }
    if (join(gdir, sizeof gdir, m->slotDir, m->genName)) { refuse(m, why, "PATH", "state", "publish", "", "", ""); goto cancel; }
    /* the retail image itself: exact framing and sums (no extension inside the image) */
    if (p4save_image_validate(m->file[0].bytes, m->file[0].len, err, sizeof err)) {
        refuse(m, why, "IMAGE", "state", "publish", "image", "a valid retail image", "invalid");
        goto cancel;
    }
    /* capture against one frozen revision, in sealed order, each within its budget */
    for (unsigned i = 0; i < m->nreg; i++) {
        unsigned k = m->order[i];
        int u = use_index(&m->reg[k], USE_SAVE);
        size_t len = 0;
        if (u < 0) continue;
        if (m->ops[k].capture(m->ops[k].self, USE_SAVE, m->part[np].bytes, MPR_PART_BYTES, &len) || len > m->reg[k].maxBytes[u] || len > MPR_PART_BYTES) {
            char a[24];
            snprintf(a, sizeof a, "%llu", (unsigned long long)len);
            refuse(m, why, "CAPTURE", m->reg[k].owner, "publish", USE_SAVE, "within budget", a);
            goto cancel;
        }
        snprintf(m->part[np].owner, sizeof m->part[np].owner, "%s", m->reg[k].owner);
        m->part[np].schema = m->reg[k].version;
        m->part[np].required = m->reg[k].required;
        m->part[np].len = len;
        np++;
    }
    /* unknown optional parts of the loaded generation are carried, never dropped */
    {
        char key[64];
        snprintf(key, sizeof key, "%s/%u", m->card, m->index);
        if (!strcmp(m->carrySlot, key))
            for (unsigned i = 0; i < m->ncarry && np < MPR_PARTS_MAX; i++) {
                MprPart *c = &m->carry[i];
                snprintf(m->part[np].owner, sizeof m->part[np].owner, "%s", c->owner);
                m->part[np].schema = c->schema;
                m->part[np].required = 0;
                m->part[np].len = c->len;
                memcpy(m->part[np].bytes, c->bytes, c->len);
                np++;
            }
    }
    /* parts sorted by owner: the canonical order of the sidecar and the manifest */
    for (unsigned a = 1; a < np; a++)
        for (unsigned b = a; b > 0 && strcmp(m->part[b - 1].owner, m->part[b].owner) > 0; b--) {
            MprPart t = m->part[b - 1]; m->part[b - 1] = m->part[b]; m->part[b] = t;
        }
    m->nparts = np;
    memset(&info, 0, sizeof info);
    info.generation = m->newGeneration;
    if (m->old.present) {
        memcpy(info.lineage, m->old.lineage, 32);
        memcpy(info.parent, m->old.manifest, 32);
        info.hasParent = 1;
    } else {
        /* a new lineage: opaque, from the slot and this transaction's nonce (no path, clock or machine in it) */
        MwWriter w;
        size_t ll = 0;
        mw_begin(&w, buf, sizeof buf, "p3.pair.lineage", 1);
        mw_fk(&w, "card", m->card);
        mw_fu64(&w, "index", m->index);
        mw_fu64(&w, "nonce", m->txnNonce);
        mw_fk(&w, "profile", m->profile);
        if (mw_end(&w, &ll)) { refuse(m, why, "WIRE", "state", "publish", "lineage", "", ""); goto cancel; }
        mw_digest(buf, ll, info.lineage);
    }
    for (unsigned i = 0; i < MPR_FILES; i++) { info.fileLen[i] = m->file[i].len; mw_digest(m->file[i].bytes, m->file[i].len, info.fileHash[i]); }
    /* the sidecar, then the manifest that binds it with the image */
    dl = parts_encode(m->part, np, doc, MPR_DOC_BYTES);
    if (!dl) { refuse(m, why, "WIRE", "state", "publish", PARTS_FILE, "", ""); goto cancel; }
    if (join(path, sizeof path, gdir, PARTS_FILE) || m->fs->create(m->fs->self, path) || m->fs->write_at(m->fs->self, path, 0, doc, dl)) {
        refuse_io(m, why, "staging", PARTS_FILE);
        goto cancel;
    }
    dl = manifest_encode(m, &info, m->card, m->index, m->part, np, doc, MPR_DOC_BYTES);
    if (!dl) { refuse(m, why, "WIRE", "state", "publish", MANIFEST_FILE, "", ""); goto cancel; }
    mw_digest(doc, dl, info.manifest);
    if (join(path, sizeof path, gdir, MANIFEST_FILE) || m->fs->create(m->fs->self, path) || m->fs->write_at(m->fs->self, path, 0, doc, dl)) {
        refuse_io(m, why, "staging", MANIFEST_FILE);
        goto cancel;
    }
    /* verified: every file flushed, re-read and compared with the owned bytes; then the folder's entries flushed */
    for (unsigned i = 0; i < MPR_FILES + 2; i++) {
        const char *name = i < MPR_FILES ? m->file[i].name : i == MPR_FILES ? PARTS_FILE : MANIFEST_FILE;
        if (join(path, sizeof path, gdir, name) || m->fs->sync_file(m->fs->self, path)) { refuse_io(m, why, "verified", name); goto cancel; }
    }
    if (m->fs->sync_dir(m->fs->self, gdir)) { refuse_io(m, why, "verified", "folder"); goto cancel; }
    {
        MprPairInfo check;
        if (verify_generation(m, m->card, m->index, m->slotDir, m->genName, info.manifest, m->newGeneration, &check, NULL, why)) {
            P3Refusal r = m->last;
            refuse(m, why, "VERIFY", "state", "verified", r.key, "the re-read generation", r.code);
            goto cancel;
        }
        for (unsigned i = 0; i < MPR_FILES; i++)
            if (check.fileLen[i] != m->file[i].len || memcmp(check.fileHash[i], info.fileHash[i], 32)) {
                refuse(m, why, "VERIFY", "state", "verified", kRoles[i], "the owned bytes", "different");
                goto cancel;
            }
    }
    m->edge = E_VERIFIED;
    if (stop_at(stopAfter, E_VERIFIED)) { mpr_forget(m); return 1; }
    /* the durable commit decision */
    memset(&j, 0, sizeof j);
    snprintf(j.state, sizeof j.state, "decided");
    j.nonce = m->txnNonce;
    j.newGeneration = m->newGeneration;
    j.oldGeneration = m->oldGeneration;
    snprintf(j.dir, sizeof j.dir, "%s", m->genName);
    memcpy(j.manifest, info.manifest, 32);
    j.hasManifest = 1;
    if (m->old.present) { snprintf(j.oldDir, sizeof j.oldDir, "%s", m->old.dir); memcpy(j.oldManifest, m->old.manifest, 32); j.hasOldManifest = 1; }
    jl = journal_encode(&j, buf, sizeof buf);
    if (!jl) { refuse(m, why, "WIRE", "state", "decision", JOURNAL, "", ""); goto cancel; }
    if (write_replace(m, m->slotDir, JOURNAL_NEXT, JOURNAL, buf, jl)) {
        /* the replace may or may not be on the device: ambiguous, recovery decides (old if pending, new if decided) */
        refuse_io(m, why, "decision", JOURNAL);
        m->edge = E_DECISION;                    /* abort reports already-committed: no cancel pretends it undid this */
        return -2;
    }
    m->edge = E_DECISION;
    if (stop_at(stopAfter, E_DECISION)) { mpr_forget(m); return 1; }
    /* installed: the one atomic, durable switch */
    cl = current_encode(m->genName, m->newGeneration, info.manifest, buf, sizeof buf);
    if (!cl || write_replace(m, m->slotDir, CURRENT_NEXT, CURRENT, buf, cl)) {
        refuse_io(m, why, "installed", CURRENT);
        return -2;
    }
    m->edge = E_INSTALLED;
    if (stop_at(stopAfter, E_INSTALLED)) { mpr_forget(m); return 1; }
    m->edge = E_ACK;
    m->publishes++;
    if (stop_at(stopAfter, E_ACK)) { mpr_forget(m); return 1; }
    /* cleanup: the old generation, then the journal (a failure here leaves a decided journal: the next access finishes it) */
    if (!(m->old.present && remove_generation(m, m->slotDir, m->old.dir, m->index)) && !m->fs->sync_dir(m->fs->self, m->slotDir) &&
        !remove_if(m, m->slotDir, JOURNAL))
        m->fs->sync_dir(m->fs->self, m->slotDir);
    m->edge = E_CLEANUP;
    m->old = info;
    snprintf(m->old.dir, sizeof m->old.dir, "%s", m->genName);
    m->old.present = 1;
    unlock_slot(m);
    reset_txn(m);
    return 0;
cancel:
    {
        P3Refusal keep = m->last;
        mpr_abort(m);
        m->last = keep;
        if (why) *why = keep;
    }
    return -1;
}

const char *mpr_abort(Mpr *m)
{
    const char *r;
    if (!m->busy) {
        if (m->locked) unlock_slot(m);
        return "none";
    }
    if (m->edge >= E_DECISION) {
        r = "already-committed";                 /* finish or recover: a cancel never pretends it undid a decision */
        unlock_slot(m);
        reset_txn(m);
        return r;
    }
    /* before the decision: the owned staging folder goes, then the pending record; the old pair never changed */
    if (remove_generation(m, m->slotDir, m->genName, m->index) || m->fs->sync_dir(m->fs->self, m->slotDir) || remove_if(m, m->slotDir, JOURNAL) ||
        m->fs->sync_dir(m->fs->self, m->slotDir))
        r = "recovery-required";                 /* the pending journal stays: the next access restores the old pair */
    else
        r = "aborted";
    unlock_slot(m);
    reset_txn(m);
    return r;
}

/* ------------------------------------------------------------------ load */
void mpr_load_free(MprLoad *l)
{
    for (unsigned i = 0; i < MPR_FILES; i++) { free(l->file[i]); l->file[i] = NULL; }
    for (unsigned i = 0; i < MPR_PARTS_MAX; i++) { free(l->part[i].bytes); l->part[i].bytes = NULL; }
    l->nparts = 0;
    l->ready = 0;
}

int mpr_prepare_load(Mpr *m, const char *card, unsigned index, MprLoad *l, P3Refusal *why)
{
    char slotDir[MPR_PATH_CAP], v[24], a[24];
    int e;
    memset(l, 0, sizeof *l);
    if (!m->sealed) return refuse(m, why, "NOT_SEALED", "state", "load", "", "", "");
    if (m->busy) return refuse(m, why, "BUSY", "state", "load", "", "", "");
    e = ensure_slot(m, card, index, slotDir, sizeof slotDir, 0, why);
    if (e < 0) return -1;
    if (e > 0) return refuse(m, why, "NO_PAIR", "state", "load", "", "a managed pair", "none (an ordinary slot is never attached)");
    if (lock_slot(m, slotDir, why)) return -1;
    if (!recover_locked(m, card, index, slotDir, why) || read_current(m, card, index, slotDir, &l->info, l, why)) {
        P3Refusal keep = m->last;
        unlock_slot(m);
        mpr_load_free(l);
        if (why) *why = keep;
        return -1;
    }
    unlock_slot(m);
    if (!l->info.present) {
        mpr_load_free(l);
        return refuse(m, why, "NO_PAIR", "state", "load", "", "a managed pair", "none (an ordinary slot is never attached)");
    }
    /* every part validated in scratch BEFORE any mutation */
    for (unsigned i = 0; i < l->nparts; i++) {
        MprPart *p = &l->part[i];
        int r = find_reg(m, p->owner);
        const char *bad;
        l->partReg[i] = r;
        if (r < 0) {
            if (p->required) { mpr_load_free(l); return refuse(m, why, "UNKNOWN_PART", p->owner, "load", "required", "a registered participant", "none"); }
            continue;                                    /* an unknown optional part: preserved (carried), not interpreted */
        }
        if (use_index(&m->reg[r], USE_LOAD) < 0) { mpr_load_free(l); return refuse(m, why, "USE", p->owner, "load", USE_LOAD, "", ""); }
        if (p->schema != m->reg[r].version) {
            snprintf(v, sizeof v, "%llu", (unsigned long long)m->reg[r].version);
            snprintf(a, sizeof a, "%llu", (unsigned long long)p->schema);
            mpr_load_free(l);
            return refuse(m, why, "VERSION", p->owner, "load", "schema", v, a);   /* no migration in C1a: refused, preserved */
        }
        if (p->len > m->reg[r].maxBytes[use_index(&m->reg[r], USE_LOAD)]) { mpr_load_free(l); return refuse(m, why, "LIMIT", p->owner, "load", "", "", ""); }
        bad = m->ops[r].validate(m->ops[r].self, USE_LOAD, p->bytes, p->len);
        if (bad) { mpr_load_free(l); return refuse(m, why, bad, p->owner, "load", "validate", "", ""); }
    }
    for (unsigned i = 0; i < m->nreg; i++) {
        int found = 0;
        if (!m->reg[i].required) continue;
        for (unsigned j = 0; j < l->nparts; j++) if (!strcmp(l->part[j].owner, m->reg[i].owner)) found = 1;
        if (!found) { mpr_load_free(l); return refuse(m, why, "PART_MISSING", m->reg[i].owner, "load", "required", "", ""); }
    }
    snprintf(l->card, sizeof l->card, "%s", card);
    l->index = index;
    l->ready = 1;
    return 0;
}

void mpr_apply(Mpr *m, MprLoad *l)
{
    if (!l->ready) return;
    /* infallible commits in sealed order */
    for (unsigned i = 0; i < m->nreg; i++) {
        unsigned k = m->order[i];
        for (unsigned j = 0; j < l->nparts; j++)
            if (l->partReg[j] == (int)k) m->ops[k].commit(m->ops[k].self, l->part[j].bytes, l->part[j].len);
    }
    m->ncarry = 0;
    for (unsigned j = 0; j < l->nparts && m->ncarry < MPR_PARTS_MAX; j++)
        if (l->partReg[j] < 0) {
            MprPart *c = &m->carry[m->ncarry++];
            snprintf(c->owner, sizeof c->owner, "%s", l->part[j].owner);
            c->schema = l->part[j].schema;
            c->required = 0;
            c->len = l->part[j].len;
            memcpy(c->bytes, l->part[j].bytes, c->len);
        }
    if (m->ncarry) snprintf(m->carrySlot, sizeof m->carrySlot, "%s/%u", l->card, l->index);
    else m->carrySlot[0] = '\0';
    l->ready = 0;
}

size_t mpr_refusal_advice(const P3Refusal *r, char *out, size_t cap)
{
    const char *what = !strcmp(r->code, "NO_PAIR") ? "there is no managed save in this slot (an ordinary save is never attached to mods)"
                     : !strcmp(r->code, "PART_MISSING") ? "a part the active mods require is missing from this save"
                     : !strcmp(r->code, "UNKNOWN_PART") ? "this save needs a mod part this build does not know"
                     : !strcmp(r->code, "VERSION") ? "a mod part of this save has another version and no migration exists"
                     : !strcmp(r->code, "RECOVERY_REQUIRED") ? "an interrupted save could not be completed or rolled back safely"
                     : !strcmp(r->code, "SLOT_MISMATCH") ? "the files in this slot belong to another slot or profile"
                     : "the managed save failed its integrity check";
    int n = snprintf(out, cap,
                     "Managed save refused (%s, %s): %s. Nothing was changed or deleted; the save is kept as it is. To keep playing, start "
                     "without mods and use an ordinary save (the retail path); this save can be resumed with the same mods once the cause "
                     "is fixed.",
                     r->code, r->owner, what);
    return n < 0 ? 0 : (size_t)n;
}

int mpr_file_path(const Mpr *m, const char *card, unsigned index, const MprPairInfo *info, const char *file, char *out, size_t cap)
{
    char slotDir[MPR_PATH_CAP], gdir[MPR_PATH_CAP];
    if (!info->present || slot_dir(m, card, index, slotDir, sizeof slotDir) || join(gdir, sizeof gdir, slotDir, info->dir)) return -1;
    return join(out, cap, gdir, file);
}
