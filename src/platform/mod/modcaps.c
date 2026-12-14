/* Profile capability manifests and old-client refusal: see modcaps.h. */
#include "modcaps.h"
#include <stdio.h>
#include <string.h>

static const McMember kCatalog[] = {
#include "modcaps_table.inc"
};
#define CATALOG_COUNT (sizeof kCatalog / sizeof kCatalog[0])

static const char *const kTargets[] = {"lx", "l64", "w32", "w64", "android"};
static const char *const kProfiles[] = {"player", "dev", "proof", "stub"};

const McMember *mc_catalog(unsigned *count)
{
    if (count) *count = (unsigned)CATALOG_COUNT;
    return kCatalog;
}

const McMember *mc_find(const char *id)
{
    size_t lo = 0, hi = CATALOG_COUNT;

    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int c = strcmp(kCatalog[mid].id, id);
        if (c == 0) return &kCatalog[mid];
        if (c < 0) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

int mc_available(const McMember *m, unsigned target, unsigned profile)
{
    return m && (m->targets & target) && (m->profiles & profile);
}

int mc_target_bit(const char *name)
{
    for (unsigned i = 0; i < 5; i++) if (strcmp(name, kTargets[i]) == 0) return 1 << i;
    return 0;
}

int mc_profile_bit(const char *name)
{
    for (unsigned i = 0; i < 4; i++) if (strcmp(name, kProfiles[i]) == 0) return 1 << i;
    return 0;
}

const char *mc_target_name(unsigned bit)
{
    for (unsigned i = 0; i < 5; i++) if (bit == (1u << i)) return kTargets[i];
    return "?";
}

const char *mc_profile_name(unsigned bit)
{
    for (unsigned i = 0; i < 4; i++) if (bit == (1u << i)) return kProfiles[i];
    return "?";
}

static int cmp_need(const McNeed *a, const McNeed *b) { return strcmp(a->id, b->id); }

int mc_check(const McRequest *req, unsigned target, unsigned profile, McResolved *out, P3Refusal *why)
{
    char ex[64], ac[64], tp[40];
    const McNeed *order[MC_NEEDS_MAX];
    McResolved scratch;
    unsigned n;

    if (!out) out = &scratch;
    memset(out, 0, sizeof *out);
    snprintf(tp, sizeof tp, "%s/%s", mc_target_name(target), mc_profile_name(profile));
    if (!req || req->count > MC_NEEDS_MAX || !mw_key_ok(req->client, strlen(req->client)) || !mc_target_bit(mc_target_name(target)) ||
        !mc_profile_bit(mc_profile_name(profile))) {
        p3_refuse(why, "BAD_REQUEST", req && req->client[0] ? req->client : "-", "check", "", "", tp);
        return -1;
    }
    snprintf(ex, sizeof ex, "%u.%u/w%u", MC_CONTRACT_MAJOR, MC_CONTRACT_MINOR, MW_FORMAT);
    snprintf(ac, sizeof ac, "%u.%u/w%u", (unsigned)req->major, (unsigned)req->minor, (unsigned)req->wire);
    if (req->major < MC_CONTRACT_MAJOR || req->wire < MW_FORMAT_MIN) {
        p3_refuse(why, "OLD_CLIENT", req->client, "check", "contract", ex, ac);
        return -1;
    }
    if (req->major > MC_CONTRACT_MAJOR || req->minor > MC_CONTRACT_MINOR || req->wire > MW_FORMAT) {
        p3_refuse(why, "NEWER_CLIENT", req->client, "check", "contract", ex, ac);
        return -1;
    }
    /* canonical order: insertion sort of pointers by id (at most 64) */
    n = req->count;
    for (unsigned i = 0; i < n; i++) {
        unsigned j = i;
        while (j > 0 && cmp_need(order[j - 1], &req->needs[i]) > 0) { order[j] = order[j - 1]; j--; }
        order[j] = &req->needs[i];
    }
    for (unsigned i = 0; i < n; i++) {
        const McNeed *nd = order[i];
        const McMember *m;
        if (!mw_key_ok(nd->id, strlen(nd->id))) { p3_refuse(why, "BAD_REQUEST", req->client, "check", "need", "", ""); return -1; }
        if (i > 0 && strcmp(order[i - 1]->id, nd->id) == 0) {
            p3_refuse(why, "DUPLICATE_NEED", req->client, "check", nd->id, "", "");
            return -1;
        }
        m = mc_find(nd->id);
        if (!m) {
            if (nd->optional) { snprintf(out->absentIds[out->absent++], MW_KEY_MAX + 1, "%s", nd->id); continue; }
            p3_refuse(why, "UNKNOWN_MEMBER", req->client, "check", nd->id, "", "");
            return -1;
        }
        if (!mc_available(m, target, profile)) {
            if (nd->optional) { snprintf(out->absentIds[out->absent++], MW_KEY_MAX + 1, "%s", nd->id); continue; }
            p3_refuse(why, "UNAVAILABLE", req->client, "check", nd->id, m->owner, tp);
            return -1;
        }
        if (m->revision < nd->minRevision) {
            snprintf(ex, sizeof ex, ">=%u", (unsigned)nd->minRevision);
            snprintf(ac, sizeof ac, "%u", (unsigned)m->revision);
            if (nd->optional) { snprintf(out->absentIds[out->absent++], MW_KEY_MAX + 1, "%s", nd->id); continue; }
            p3_refuse(why, "REVISION", req->client, "check", nd->id, ex, ac);
            return -1;
        }
        out->grantedMembers[out->granted++] = m;
    }
    return 0;
}

static const MwField kNeedFields[] = {
    {"id", MW_KEY, 1, NULL, 0},
    {"min", MW_U64, 1, NULL, 0},
    {"optional", MW_BOOL, 1, NULL, 0},
};
static const MwSchema kNeedSchema = {"p3.need.item", kNeedFields, 3};
static const MwField kReqFields[] = {
    {"client", MW_KEY, 1, NULL, 0},
    {"major", MW_U64, 1, NULL, 0},
    {"minor", MW_U64, 1, NULL, 0},
    {"needs", MW_SEQ, 1, &kNeedSchema, MW_REC},
};
static const MwSchema kReqSchema = {"p3.need", kReqFields, 4};

int mc_check_doc(const void *bytes, size_t n, unsigned target, unsigned profile, McResolved *out, P3Refusal *why)
{
    static McRequest req;            /* not reentrant by design: one check at a time on the owner thread */
    const uint8_t *b = bytes;
    MwDoc d;
    MwSpan v, item;
    uint64_t u;
    char fmt[16];
    int e;

    memset(&req, 0, sizeof req);
    if (n >= 5 && memcmp(b, MW_MAGIC, 4) == 0 && (b[4] < MW_FORMAT_MIN || b[4] > MW_FORMAT)) {
        snprintf(fmt, sizeof fmt, "w%u", (unsigned)b[4]);
        p3_refuse(why, b[4] < MW_FORMAT_MIN ? "OLD_CLIENT" : "NEWER_CLIENT", "-", "decode", "wire", "w1", fmt);
        return -1;
    }
    e = mw_parse(bytes, n, &d, NULL);
    if (e) { p3_refuse(why, "BAD_REQUEST", "-", "decode", "wire", "", mw_error_name(e)); return -1; }
    if (strcmp(d.domain, "p3.need") != 0 || d.version != 1) {
        snprintf(fmt, sizeof fmt, "%u", (unsigned)d.version);
        p3_refuse(why, d.version > 1 && strcmp(d.domain, "p3.need") == 0 ? "NEWER_CLIENT" : "BAD_REQUEST", "-", "decode", d.domain,
                  "p3.need@1", fmt);
        return -1;
    }
    if (mw_check(d.root, &kReqSchema, why)) return -1;
    mw_find(d.root, "client", &v); mw_get_k(v, req.client);
    mw_find(d.root, "major", &v); mw_get_u64(v, &u); req.major = u > 65535 ? 65535 : (uint16_t)u;
    mw_find(d.root, "minor", &v); mw_get_u64(v, &u); req.minor = u > 65535 ? 65535 : (uint16_t)u;
    req.wire = d.format;
    mw_find(d.root, "needs", &v);
    if (mw_count(v) > MC_NEEDS_MAX) { p3_refuse(why, "BAD_REQUEST", req.client, "decode", "needs", "<=64", ""); return -1; }
    req.count = mw_count(v);
    for (uint32_t i = 0; i < req.count; i++) {
        MwSpan f;
        int o;
        mw_seq_at(v, i, &item);
        mw_find(item, "id", &f); mw_get_k(f, req.needs[i].id);
        mw_find(item, "min", &f); mw_get_u64(f, &u); req.needs[i].minRevision = u > 65535 ? 65535 : (uint16_t)u;
        mw_find(item, "optional", &f); mw_get_bool(f, &o); req.needs[i].optional = (uint8_t)o;
    }
    return mc_check(&req, target, profile, out, why);
}

size_t mc_request_encode(const McRequest *req, void *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;

    mw_begin(&w, buf, cap, "p3.need", 1);
    mw_fk(&w, "client", req->client);
    mw_fu64(&w, "major", req->major);
    mw_fu64(&w, "minor", req->minor);
    mw_key(&w, "needs");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < req->count; i++) {
        mw_rec_begin(&w);
        mw_fk(&w, "id", req->needs[i].id);
        mw_fu64(&w, "min", req->needs[i].minRevision);
        mw_fbool(&w, "optional", req->needs[i].optional);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    if (mw_end(&w, &len)) return 0;
    if (req->wire != MW_FORMAT && len > 4) ((uint8_t *)buf)[4] = req->wire;    /* a test client speaking another wire format */
    return len;
}

size_t mc_manifest(unsigned target, unsigned profile, void *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;

    mw_begin(&w, buf, cap, "p3.caps", 1);
    mw_key(&w, "contract");
    mw_rec_begin(&w);
    mw_key(&w, "agreements");                 /* the agreement majors of the bundle "contracts 1.1" = A v1.1 + B v1 + C v1.1 */
    mw_rec_begin(&w);
    mw_fu64(&w, "a", MC_AGREEMENT_A);
    mw_fu64(&w, "b", MC_AGREEMENT_B);
    mw_fu64(&w, "c", MC_AGREEMENT_C);
    mw_rec_end(&w);
    mw_fu64(&w, "major", MC_CONTRACT_MAJOR);
    mw_fu64(&w, "minor", MC_CONTRACT_MINOR);
    mw_rec_end(&w);
    mw_key(&w, "members");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < CATALOG_COUNT; i++) {
        const McMember *m = &kCatalog[i];
        if (!mc_available(m, target, profile)) continue;
        mw_rec_begin(&w);
        mw_fk(&w, "id", m->id);
        mw_fk(&w, "kind", m->kind);
        mw_fk(&w, "owner", m->owner);
        mw_fu64(&w, "rev", m->revision);
        mw_fk(&w, "tier", m->tier);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_fk(&w, "profile", mc_profile_name(profile));
    mw_fk(&w, "target", mc_target_name(target));
    mw_key(&w, "wire");
    mw_rec_begin(&w);
    mw_fu64(&w, "max", MW_FORMAT);
    mw_fu64(&w, "min", MW_FORMAT_MIN);
    mw_rec_end(&w);
    return mw_end(&w, &len) ? 0 : len;
}
