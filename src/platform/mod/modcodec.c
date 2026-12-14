/* Canonical codecs of the contract records: see modcodec.h. */
#include "modcodec.h"
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ schemas (fields sorted by key) */
static const MwField kBindF[] = {
    {"content", MW_HASH, 1, NULL, 0}, {"generation", MW_U64, 1, NULL, 0}, {"plan", MW_HASH, 1, NULL, 0},
    {"scenario", MW_KEY, 1, NULL, 0}, {"session", MW_U64, 1, NULL, 0},
};
static const MwSchema kBind = {"bind", kBindF, 5};
static const MwField kEpochF[] = {
    {"attempt", MW_U64, 1, NULL, 0}, {"battle", MW_U64, 1, NULL, 0}, {"bind", MW_REC, 1, &kBind, 0},
    {"run", MW_U64, 1, NULL, 0}, {"world_revision", MW_U64, 1, NULL, 0},
};
static const MwSchema kEpoch = {"epoch", kEpochF, 5};

static const MwField kContribF[] = {
    {"digest", MW_HASH, 1, NULL, 0}, {"id", MW_KEY, 1, NULL, 0}, {"kind", MW_KEY, 1, NULL, 0},
    {"order", MW_U64, 1, NULL, 0}, {"version", MW_U64, 1, NULL, 0},
};
static const MwSchema kContrib = {"plan.contributor", kContribF, 5};
static const MwField kDecisionF[] = {
    {"mode", MW_KEY, 1, NULL, 0}, {"owners", MW_SEQ, 1, NULL, MW_KEY}, {"site", MW_KEY, 1, NULL, 0},
};
static const MwSchema kDecision = {"plan.decision", kDecisionF, 3};
static const MwField kPlanF[] = {
    {"bind", MW_REC, 1, &kBind, 0}, {"contributors", MW_SEQ, 1, &kContrib, MW_REC},
    {"decisions", MW_SEQ, 1, &kDecision, MW_REC}, {"profile", MW_KEY, 1, NULL, 0},
};
static const MwSchema kPlan = {"p3.plan", kPlanF, 4};

static const MwField kWitnessF[] = {{"count", MW_U64, 1, NULL, 0}, {"site", MW_KEY, 1, NULL, 0}};
static const MwSchema kWitness = {"receipt.witness", kWitnessF, 2};
static const MwField kReceiptF[] = {
    {"audio", MW_HASH, 0, NULL, 0},  {"case", MW_KEY, 1, NULL, 0},     {"draws", MW_U64, 0, NULL, 0},
    {"end", MW_KEY, 1, NULL, 0},     {"exit", MW_I64, 0, NULL, 0},     {"fixture", MW_HASH, 1, NULL, 0},
    {"flips", MW_U64, 1, NULL, 0},   {"mode", MW_KEY, 1, NULL, 0},     {"plan", MW_HASH, 0, NULL, 0},
    {"route", MW_KEY, 1, NULL, 0},   {"shots", MW_HASH, 0, NULL, 0},   {"state", MW_HASH, 1, NULL, 0},
    {"status", MW_KEY, 1, NULL, 0},  {"target", MW_KEY, 1, NULL, 0},   {"traps", MW_U64, 1, NULL, 0},
    {"witnesses", MW_SEQ, 1, &kWitness, MW_REC},
};
static const MwSchema kReceipt = {"p3.receipt", kReceiptF, 16};
/* p3.receipt v2 (stage 0b fix, the proof runner revision): one run of one role, every input the judge needs, bound by hashes (docs/p3/MODPROOF.md) */
static const MwField kReceipt2F[] = {
    {"audio", MW_HASH, 0, NULL, 0},     {"binary", MW_HASH, 1, NULL, 0},   {"case", MW_KEY, 1, NULL, 0},
    {"deliveries", MW_SEQ, 1, &kWitness, MW_REC}, {"diagnostics", MW_SEQ, 1, &kWitness, MW_REC},
    {"draws", MW_U64, 0, NULL, 0},      {"end", MW_KEY, 1, NULL, 0},       {"ends", MW_BOOL, 1, NULL, 0},
    {"fixture", MW_HASH, 1, NULL, 0},   {"flat", MW_BYTES, 1, NULL, 0},    {"flips", MW_U64, 1, NULL, 0},
    {"mode", MW_KEY, 1, NULL, 0},       {"out", MW_HASH, 1, NULL, 0},      {"plan", MW_HASH, 0, NULL, 0},
    {"rc", MW_I64, 0, NULL, 0},         {"refusal", MW_KEY, 0, NULL, 0},   {"role", MW_KEY, 1, NULL, 0},
    {"route", MW_KEY, 1, NULL, 0},      {"shots", MW_HASH, 0, NULL, 0},    {"source", MW_KEY, 1, NULL, 0},
    {"state", MW_HASH, 1, NULL, 0},     {"states_n", MW_U64, 1, NULL, 0},  {"status", MW_KEY, 1, NULL, 0},
    {"steps", MW_HASH, 1, NULL, 0},     {"steps_n", MW_U64, 1, NULL, 0},   {"target", MW_KEY, 1, NULL, 0},
    {"traps", MW_U64, 1, NULL, 0},
};
static const MwSchema kReceipt2 = {"p3.receipt", kReceipt2F, 27};

static const MwField kActionF[] = {
    {"actual", MW_I64, 0, NULL, 0}, {"reason", MW_KEY, 0, NULL, 0}, {"status", MW_KEY, 1, NULL, 0}, {"ticket", MW_U64, 1, NULL, 0},
};
static const MwSchema kAction = {"p3.action.receipt", kActionF, 4};

static const MwField kUseF[] = {{"max", MW_U64, 1, NULL, 0}, {"use", MW_KEY, 1, NULL, 0}};
static const MwSchema kUse = {"participant.use", kUseF, 2};
static const MwField kPartF[] = {
    {"after", MW_SEQ, 1, NULL, MW_KEY}, {"owner", MW_KEY, 1, NULL, 0}, {"required", MW_BOOL, 1, NULL, 0},
    {"uses", MW_SEQ, 1, &kUse, MW_REC}, {"version", MW_U64, 1, NULL, 0},
};
static const MwSchema kPart = {"p3.participant", kPartF, 5};

static const struct { const char *domain; unsigned version; const MwSchema *s; } kDomains[] = {
    {"p3.plan", 2, &kPlan}, {"p3.receipt", 1, &kReceipt}, {"p3.receipt", 2, &kReceipt2}, {"p3.action.receipt", 1, &kAction}, {"p3.participant", 1, &kPart},
};

const MwSchema *pc_schema(const char *domain, unsigned version)
{
    for (unsigned i = 0; i < sizeof kDomains / sizeof kDomains[0]; i++)
        if (strcmp(kDomains[i].domain, domain) == 0 && kDomains[i].version == version) return kDomains[i].s;
    return NULL;
}

static const char *const kUses[] = {"adopt", "exact_load", "export", "managed_save", "migrate", "operation_o", "rematch_b"};

static int use_known(const char *u)
{
    for (unsigned i = 0; i < sizeof kUses / sizeof kUses[0]; i++) if (strcmp(u, kUses[i]) == 0) return 1;
    return 0;
}

/* ------------------------------------------------------------------ bind / epoch */
void pc_write_bind(MwWriter *w, const P3Bind *b)
{
    mw_rec_begin(w);
    mw_fhash(w, "content", b->content);
    mw_fu64(w, "generation", b->generation);
    mw_fhash(w, "plan", b->plan);
    mw_fk(w, "scenario", b->scenario);
    mw_fu64(w, "session", b->session);
    mw_rec_end(w);
}

void pc_write_epoch(MwWriter *w, const P3Epoch *e)
{
    mw_rec_begin(w);
    mw_fu64(w, "attempt", e->attempt);
    mw_fu64(w, "battle", e->battle);
    mw_key(w, "bind");
    pc_write_bind(w, &e->bind);
    mw_fu64(w, "run", e->run);
    mw_fu64(w, "world_revision", e->worldRevision);
    mw_rec_end(w);
}

int pc_read_bind(MwSpan rec, P3Bind *b)
{
    MwSpan v;
    P3Refusal why;

    if (mw_check(rec, &kBind, &why)) return -1;
    mw_find(rec, "content", &v); mw_get_hash(v, b->content);
    mw_find(rec, "generation", &v); mw_get_u64(v, &b->generation);
    mw_find(rec, "plan", &v); mw_get_hash(v, b->plan);
    mw_find(rec, "scenario", &v); mw_get_k(v, b->scenario);
    mw_find(rec, "session", &v); mw_get_u64(v, &b->session);
    return 0;
}

int pc_read_epoch(MwSpan rec, P3Epoch *e)
{
    MwSpan v;
    P3Refusal why;

    if (mw_check(rec, &kEpoch, &why)) return -1;
    mw_find(rec, "attempt", &v); mw_get_u64(v, &e->attempt);
    mw_find(rec, "battle", &v); mw_get_u64(v, &e->battle);
    mw_find(rec, "bind", &v); pc_read_bind(v, &e->bind);
    mw_find(rec, "run", &v); mw_get_u64(v, &e->run);
    mw_find(rec, "world_revision", &v); mw_get_u64(v, &e->worldRevision);
    return 0;
}

/* ------------------------------------------------------------------ plan v2 */
size_t pc_plan_encode(const PcPlan *p, void *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;

    mw_begin(&w, buf, cap, "p3.plan", 2);
    mw_key(&w, "bind");
    pc_write_bind(&w, &p->bind);
    mw_key(&w, "contributors");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < p->contributors; i++) {
        const PcContributor *c = &p->contributor[i];
        mw_rec_begin(&w);
        mw_fhash(&w, "digest", c->digest);
        mw_fk(&w, "id", c->id);
        mw_fk(&w, "kind", c->kind);
        mw_fu64(&w, "order", c->order);
        mw_fu64(&w, "version", c->version);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_key(&w, "decisions");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < p->decisions; i++) {
        const PcDecision *d = &p->decision[i];
        mw_rec_begin(&w);
        mw_fk(&w, "mode", d->mode);
        mw_key(&w, "owners");
        mw_seq_begin(&w);
        for (unsigned j = 0; j < d->owners; j++) mw_k(&w, d->owner[j]);
        mw_seq_end(&w);
        mw_fk(&w, "site", d->site);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_fk(&w, "profile", p->profile);
    return mw_end(&w, &len) ? 0 : len;
}

static int contrib_before(const PcContributor *a, const PcContributor *b)
{
    return a->order < b->order || (a->order == b->order && strcmp(a->id, b->id) < 0);
}

static int plan_semantics(const PcPlan *p, P3Refusal *why)
{
    char a[32], b[32];

    for (unsigned i = 0; i < p->contributors; i++) {
        for (unsigned j = 0; j < i; j++)
            if (strcmp(p->contributor[i].id, p->contributor[j].id) == 0) {
                p3_refuse(why, "DUPLICATE_ID", p->contributor[i].id, "plan", "contributors", "", "");
                return -1;
            }
        if (i && !contrib_before(&p->contributor[i - 1], &p->contributor[i])) {
            snprintf(a, sizeof a, "%llu", (unsigned long long)p->contributor[i - 1].order);
            snprintf(b, sizeof b, "%llu", (unsigned long long)p->contributor[i].order);
            p3_refuse(why, "ORDER", p->contributor[i].id, "plan", "contributors", a, b);
            return -1;
        }
    }
    for (unsigned i = 0; i < p->decisions; i++) {
        const PcDecision *d = &p->decision[i];
        int lastIdx = -1;
        if (i && strcmp(p->decision[i - 1].site, d->site) >= 0) {
            p3_refuse(why, strcmp(p->decision[i - 1].site, d->site) == 0 ? "DUPLICATE_ID" : "ORDER", d->site, "plan", "decisions", "", "");
            return -1;
        }
        if (strcmp(d->mode, "exclusive") != 0 && strcmp(d->mode, "reducer") != 0) {
            p3_refuse(why, "MODE", d->site, "plan", "mode", "exclusive|reducer", d->mode);
            return -1;
        }
        if (d->owners == 0) { p3_refuse(why, "UNKNOWN_OWNER", d->site, "plan", "owners", ">=1", "0"); return -1; }
        if (strcmp(d->mode, "exclusive") == 0 && d->owners > 1) {
            /* both sides of the conflict, in canonical order */
            p3_refuse(why, "CONFLICT_DECISION", d->site, "plan", d->site, d->owner[0], d->owner[1]);
            return -1;
        }
        for (unsigned j = 0; j < d->owners; j++) {
            int idx = -1;
            for (unsigned k = 0; k < p->contributors; k++)
                if (strcmp(p->contributor[k].id, d->owner[j]) == 0) idx = (int)k;
            if (idx < 0) { p3_refuse(why, "UNKNOWN_OWNER", d->site, "plan", d->owner[j], "", ""); return -1; }
            /* a reducer's owners follow the frozen contributor order (registration order is not consent) */
            if (idx <= lastIdx) { p3_refuse(why, "ORDER", d->site, "plan", d->owner[j], "", ""); return -1; }
            lastIdx = idx;
        }
    }
    return 0;
}

int pc_plan_decode(const void *bytes, size_t n, PcPlan *p, P3Refusal *why)
{
    MwDoc d;
    MwSpan v, item, f;
    char ver[8];
    int e = mw_parse(bytes, n, &d, NULL);

    memset(p, 0, sizeof *p);
    if (e) { p3_refuse(why, "WIRE", "plan", "decode", "", "", mw_error_name(e)); return -1; }
    if (strcmp(d.domain, "p3.plan") != 0 || d.version != 2) {
        snprintf(ver, sizeof ver, "%u", (unsigned)d.version);
        p3_refuse(why, strcmp(d.domain, "p3.plan") == 0 && d.version < 2 ? "OLD_CLIENT" : "UNKNOWN_DOMAIN", "plan", "decode", d.domain,
                  "p3.plan@2", ver);
        return -1;
    }
    if (mw_check(d.root, &kPlan, why)) return -1;
    mw_find(d.root, "bind", &v); pc_read_bind(v, &p->bind);
    mw_find(d.root, "profile", &v); mw_get_k(v, p->profile);
    mw_find(d.root, "contributors", &v);
    if (mw_count(v) > PC_CONTRIB_MAX) { p3_refuse(why, "LIMIT", "plan", "decode", "contributors", "<=32", ""); return -1; }
    p->contributors = mw_count(v);
    for (unsigned i = 0; i < p->contributors; i++) {
        PcContributor *c = &p->contributor[i];
        mw_seq_at(v, i, &item);
        mw_find(item, "digest", &f); mw_get_hash(f, c->digest);
        mw_find(item, "id", &f); mw_get_k(f, c->id);
        mw_find(item, "kind", &f); mw_get_k(f, c->kind);
        mw_find(item, "order", &f); mw_get_u64(f, &c->order);
        mw_find(item, "version", &f); mw_get_u64(f, &c->version);
    }
    mw_find(d.root, "decisions", &v);
    if (mw_count(v) > PC_DECISION_MAX) { p3_refuse(why, "LIMIT", "plan", "decode", "decisions", "<=32", ""); return -1; }
    p->decisions = mw_count(v);
    for (unsigned i = 0; i < p->decisions; i++) {
        PcDecision *dc = &p->decision[i];
        char mode[MW_KEY_MAX + 1];
        mw_seq_at(v, i, &item);
        mw_find(item, "site", &f); mw_get_k(f, dc->site);
        mw_find(item, "mode", &f); mw_get_k(f, mode);
        snprintf(dc->mode, sizeof dc->mode, "%s", mode);
        mw_find(item, "owners", &f);
        if (mw_count(f) > PC_OWNERS_MAX) { p3_refuse(why, "LIMIT", dc->site, "decode", "owners", "<=8", ""); return -1; }
        dc->owners = mw_count(f);
        for (unsigned j = 0; j < dc->owners; j++) {
            MwSpan o;
            mw_seq_at(f, j, &o);
            mw_get_k(o, dc->owner[j]);
        }
    }
    return plan_semantics(p, why);
}

/* ------------------------------------------------------------------ action receipt */
size_t pc_action_receipt_encode(uint64_t ticket, const char *status, const int64_t *actual, const char *reason, void *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;

    mw_begin(&w, buf, cap, "p3.action.receipt", 1);
    if (actual) mw_fi64(&w, "actual", *actual);
    if (reason) mw_fk(&w, "reason", reason);
    mw_fk(&w, "status", status);
    mw_fu64(&w, "ticket", ticket);
    return mw_end(&w, &len) ? 0 : len;
}

/* ------------------------------------------------------------------ participant record */
size_t pc_participant_encode(const PcParticipant *p, void *buf, size_t cap)
{
    MwWriter w;
    size_t len = 0;

    mw_begin(&w, buf, cap, "p3.participant", 1);
    mw_key(&w, "after");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < p->after; i++) mw_k(&w, p->afterOwner[i]);
    mw_seq_end(&w);
    mw_fk(&w, "owner", p->owner);
    mw_fbool(&w, "required", p->required);
    mw_key(&w, "uses");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < p->uses; i++) {
        mw_rec_begin(&w);
        mw_fu64(&w, "max", p->maxBytes[i]);
        mw_fk(&w, "use", p->use[i]);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_fu64(&w, "version", p->version);
    return mw_end(&w, &len) ? 0 : len;
}

static int participant_semantics(const PcParticipant *p, P3Refusal *why)
{
    for (unsigned i = 0; i < p->uses; i++) {
        if (!use_known(p->use[i])) { p3_refuse(why, "USE", p->owner, "register", p->use[i], "", ""); return -1; }
        if (i && strcmp(p->use[i - 1], p->use[i]) >= 0) { p3_refuse(why, "ORDER", p->owner, "register", p->use[i], "", ""); return -1; }
        /* the per-owner serialized budget (Mod.Saved: 64 KiB) bounds every use; the checkpoints have their own 8 MiB budget */
        if (p->maxBytes[i] == 0 || p->maxBytes[i] > (strcmp(p->use[i], "operation_o") == 0 || strcmp(p->use[i], "rematch_b") == 0
                                                         ? (8u << 20) : 65536u)) {
            char a[24];
            snprintf(a, sizeof a, "%llu", (unsigned long long)p->maxBytes[i]);
            p3_refuse(why, "LIMIT", p->owner, "register", p->use[i], "1..budget", a);
            return -1;
        }
    }
    for (unsigned i = 0; i < p->after; i++) {
        if (strcmp(p->afterOwner[i], p->owner) == 0) { p3_refuse(why, "SELF_EDGE", p->owner, "register", "after", "", ""); return -1; }
        if (i && strcmp(p->afterOwner[i - 1], p->afterOwner[i]) >= 0) {
            p3_refuse(why, "ORDER", p->owner, "register", p->afterOwner[i], "", "");
            return -1;
        }
    }
    return 0;
}

int pc_participant_decode(const void *bytes, size_t n, PcParticipant *p, P3Refusal *why)
{
    MwDoc d;
    MwSpan v, item, f;
    int e = mw_parse(bytes, n, &d, NULL);

    memset(p, 0, sizeof *p);
    if (e) { p3_refuse(why, "WIRE", "participant", "decode", "", "", mw_error_name(e)); return -1; }
    if (strcmp(d.domain, "p3.participant") != 0 || d.version != 1) {
        p3_refuse(why, "UNKNOWN_DOMAIN", "participant", "decode", d.domain, "p3.participant@1", "");
        return -1;
    }
    if (mw_check(d.root, &kPart, why)) return -1;
    mw_find(d.root, "owner", &v); mw_get_k(v, p->owner);
    mw_find(d.root, "required", &v); mw_get_bool(v, &p->required);
    mw_find(d.root, "version", &v); mw_get_u64(v, &p->version);
    mw_find(d.root, "after", &v);
    if (mw_count(v) > PC_AFTER_MAX) { p3_refuse(why, "LIMIT", p->owner, "decode", "after", "<=8", ""); return -1; }
    p->after = mw_count(v);
    for (unsigned i = 0; i < p->after; i++) { mw_seq_at(v, i, &item); mw_get_k(item, p->afterOwner[i]); }
    mw_find(d.root, "uses", &v);
    if (mw_count(v) > PC_USES_MAX) { p3_refuse(why, "LIMIT", p->owner, "decode", "uses", "<=8", ""); return -1; }
    p->uses = mw_count(v);
    for (unsigned i = 0; i < p->uses; i++) {
        mw_seq_at(v, i, &item);
        mw_find(item, "max", &f); mw_get_u64(f, &p->maxBytes[i]);
        mw_find(item, "use", &f); mw_get_k(f, p->use[i]);
    }
    return participant_semantics(p, why);
}

/* ------------------------------------------------------------------ any document */
static int one_of(const char *v, const char *const *set, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        if (strcmp(v, set[i]) == 0) return 1;
    return 0;
}

/* a list of counted rows: sorted unique sites, every count >= 1 */
static int count_rows(MwSpan v, P3Refusal *why)
{
    char prev[MW_KEY_MAX + 1] = "", site[MW_KEY_MAX + 1];
    MwIter it;
    MwSpan item, f;
    uint32_t i = 0;

    mw_iter(v, &it);
    for (; mw_next(&it, NULL, &item); i++) {
        uint64_t c;
        mw_find(item, "site", &f); mw_get_k(f, site);
        mw_find(item, "count", &f); mw_get_u64(f, &c);
        /* a witness is a counted execution: a zero row is not evidence and is not written (an enabled bit is not a witness) */
        if (c == 0) { p3_refuse(why, "WITNESS_ZERO", "receipt", "decode", site, ">=1", "0"); return -1; }
        if (i && strcmp(prev, site) >= 0) { p3_refuse(why, "WITNESS_ORDER", "receipt", "decode", site, "", ""); return -1; }
        snprintf(prev, sizeof prev, "%s", site);
    }
    return 0;
}

static int receipt_semantics(MwSpan root, unsigned version, P3Refusal *why)
{
    static const char *const kStatus[] = {"active", "compiled-out", "off", "refused", "safe"};
    static const char *const kRole[] = {"ctl", "new"};
    static const char *const kSource[] = {"cache", "fresh", "reuse"};
    char st[MW_KEY_MAX + 1], k[MW_KEY_MAX + 1];
    MwSpan v;
    int ends = 1;

    mw_find(root, "status", &v);
    mw_get_k(v, st);
    if (!one_of(st, kStatus, 5)) { p3_refuse(why, "STATUS", "receipt", "decode", "status", "active|compiled-out|off|refused|safe", st); return -1; }
    if (version == 1) {
        mw_find(root, "witnesses", &v);
        return count_rows(v, why);
    }
    mw_find(root, "role", &v);
    mw_get_k(v, k);
    if (!one_of(k, kRole, 2)) { p3_refuse(why, "ROLE", "receipt", "decode", "role", "ctl|new", k); return -1; }
    mw_find(root, "source", &v);
    mw_get_k(v, k);
    if (!one_of(k, kSource, 3)) { p3_refuse(why, "SOURCE", "receipt", "decode", "source", "cache|fresh|reuse", k); return -1; }
    mw_find(root, "flat", &v);
    if (v.n != 1 + 4 + 20) { p3_refuse(why, "FLAT", "receipt", "decode", "flat", "20 bytes", ""); return -1; }
    /* a refusal reason belongs to a refused run, and a refused run names its reason */
    if ((mw_find(root, "refusal", NULL) == 1) != (strcmp(st, "refused") == 0)) {
        p3_refuse(why, "REFUSAL", "receipt", "decode", "refusal", strcmp(st, "refused") == 0 ? "present" : "absent", st);
        return -1;
    }
    mw_find(root, "diagnostics", &v);
    if (count_rows(v, why)) return -1;
    mw_find(root, "deliveries", &v);
    if (count_rows(v, why)) return -1;
    {
        MwSpan e;
        mw_find(root, "ends", &e);
        mw_get_bool(e, &ends);
    }
    /* a run that did not end as its route says delivers nothing (a timeout is not evidence) */
    if (!ends && mw_count(v)) { p3_refuse(why, "DELIVERY_UNENDED", "receipt", "decode", "deliveries", "0", "rows"); return -1; }
    return 0;
}

int pc_validate(const void *bytes, size_t n, P3Refusal *why)
{
    MwDoc d;
    char ver[8];
    const MwSchema *s;
    int e = mw_parse(bytes, n, &d, NULL);

    if (e) { p3_refuse(why, "WIRE", "codec", "decode", "", "", mw_error_name(e)); return -1; }
    s = pc_schema(d.domain, d.version);
    if (!s) {
        snprintf(ver, sizeof ver, "%u", (unsigned)d.version);
        p3_refuse(why, "UNKNOWN_DOMAIN", "codec", "decode", d.domain, "", ver);
        return -1;
    }
    if (strcmp(d.domain, "p3.plan") == 0) { static PcPlan p; return pc_plan_decode(bytes, n, &p, why); }
    if (strcmp(d.domain, "p3.participant") == 0) { PcParticipant p; return pc_participant_decode(bytes, n, &p, why); }
    if (mw_check(d.root, s, why)) return -1;
    if (strcmp(d.domain, "p3.receipt") == 0) return receipt_semantics(d.root, d.version, why);
    if (strcmp(d.domain, "p3.action.receipt") == 0) {
        char st[MW_KEY_MAX + 1];
        MwSpan v;
        mw_find(d.root, "status", &v);
        mw_get_k(v, st);
        if (strcmp(st, PC_STATUS_APPLIED) && strcmp(st, PC_STATUS_REJECTED) && strcmp(st, PC_STATUS_CANCELLED)) {
            p3_refuse(why, "STATUS", "broker", "decode", "status", "applied|rejected|cancelled", st);
            return -1;
        }
        /* a rejection or cancellation says why; an applied receipt carries its actual value */
        if (strcmp(st, PC_STATUS_APPLIED) == 0 ? mw_find(d.root, "actual", NULL) != 1 : mw_find(d.root, "reason", NULL) != 1) {
            p3_refuse(why, "SCHEMA_MISSING", "broker", "decode", strcmp(st, PC_STATUS_APPLIED) == 0 ? "actual" : "reason", st, "");
            return -1;
        }
    }
    return 0;
}
