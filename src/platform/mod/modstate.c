/* Agreement C v1 state STUB (docs/p3/MODAPI-CONTRACTS.md, REVIEW §7): a typed participant registry sealed at preparation
 * (stable DAG order, owner tie-break, no duplicate, unknown, self or cyclic edge; the actual cycle is printed), one exclusive
 * state operation, a durable publication state machine whose decision edge splits "cancel undoes it" from "finish or recover",
 * recovery before any managed access, and loads that validate every part before any mutation (a refused or cancelled load
 * keeps the prior world). The "card" is memory. Not linked into the game. See modstub.h.
 * Bounds and phases (MODAPI-CONTRACTS.md "Stub bounds and transaction phases"): text is appended with a bounded helper that refuses
 * truncation, ids are kept whole, a part is captured into scratch within BOTH the physical (CS_PART_BYTES) and the declared budget,
 * a capture failure aborts the transaction whole, and every operation carries a phase and a use token (STALE_OP / PHASE). */
#include "modstub.h"
#include <stdio.h>
#include <string.h>

/* the publication edges (REVIEW §7.1 item 3) */
static const char *const kEdges[] = {"locked", "pending", "staging", "verified", "decision", "installed", "acknowledged", "cleanup"};
#define EDGE_COUNT 8
#define EDGE_DECISION 4

/* bounded append: -1 (and nothing written past the buffer) when the text does not fit */
static int cat(char *dst, size_t cap, size_t *len, const char *a, const char *b)
{
    size_t na = strlen(a), nb = strlen(b);

    if (*len + na + nb + 1 > cap) return -1;
    memcpy(dst + *len, a, na);
    memcpy(dst + *len + na, b, nb);
    *len += na + nb;
    dst[*len] = '\0';
    return 0;
}

void cs_init(CsState *s, P3Tx *tx)
{
    memset(s, 0, sizeof *s);
    s->tx = tx;
    s->txnEdge = -1;
    p3tx_line(tx, "C init");
}

int cs_register(CsState *s, const PcParticipant *p, const CsOps *ops, P3Refusal *why)
{
    uint8_t buf[512];
    size_t n;

    if (s->sealed) { p3_refuse(why, "SEALED", p->owner, "register", "", "", ""); p3tx_refusal(s->tx, "C register", why); return -1; }
    if (s->nreg >= CS_PART_MAX) { p3_refuse(why, "CAPACITY", p->owner, "register", "", "<=8", ""); p3tx_refusal(s->tx, "C register", why); return -1; }
    for (unsigned i = 0; i < s->nreg; i++)
        if (strcmp(s->reg[i].owner, p->owner) == 0) {
            p3_refuse(why, "DUPLICATE_OWNER", p->owner, "register", "", "", "");
            p3tx_refusal(s->tx, "C register", why);
            return -1;
        }
    /* the record goes through its canonical codec: what is registered is what a manifest can name */
    n = pc_participant_encode(p, buf, sizeof buf);
    if (!n || pc_participant_decode(buf, n, &s->reg[s->nreg], why)) {
        if (!n) p3_refuse(why, "WIRE", p->owner, "register", "", "", "");
        p3tx_refusal(s->tx, "C register", why);
        return -1;
    }
    s->ops[s->nreg] = *ops;
    s->nreg++;
    p3tx_line(s->tx, "C register %s v%llu%s", p->owner, (unsigned long long)p->version, p->required ? " required" : "");
    return 0;
}

static int find_owner(const CsState *s, const char *owner)
{
    for (unsigned i = 0; i < s->nreg; i++) if (strcmp(s->reg[i].owner, owner) == 0) return (int)i;
    return -1;
}

int cs_seal(CsState *s, P3Refusal *why)
{
    int done[CS_PART_MAX] = {0};
    unsigned placed = 0;

    for (unsigned i = 0; i < s->nreg; i++)
        for (unsigned j = 0; j < s->reg[i].after; j++)
            if (find_owner(s, s->reg[i].afterOwner[j]) < 0) {
                p3_refuse(why, "UNKNOWN_AFTER", s->reg[i].owner, "seal", s->reg[i].afterOwner[j], "", "");
                p3tx_refusal(s->tx, "C seal", why);
                return -1;
            }
    /* Kahn with the smallest ready owner first: stable whatever the registration order */
    while (placed < s->nreg) {
        int best = -1;
        for (unsigned i = 0; i < s->nreg; i++) {
            int ready = !done[i];
            for (unsigned j = 0; ready && j < s->reg[i].after; j++) ready = done[find_owner(s, s->reg[i].afterOwner[j])];
            if (ready && (best < 0 || strcmp(s->reg[i].owner, s->reg[best].owner) < 0)) best = (int)i;
        }
        if (best < 0) {
            /* print the actual cycle: walk `after` edges from the smallest undone owner until a node repeats */
            char path[(CS_PART_MAX + 1) * (MW_KEY_MAX + 1) + 1] = "";
            int seen[CS_PART_MAX], at = -1;
            size_t pl = 0;
            for (unsigned i = 0; i < s->nreg; i++) seen[i] = -1;
            for (unsigned i = 0; i < s->nreg; i++)
                if (!done[i] && (at < 0 || strcmp(s->reg[i].owner, s->reg[at].owner) < 0)) at = (int)i;
            for (int step = 0; seen[at] < 0; step++) {
                int next = -1;
                seen[at] = step;
                for (unsigned j = 0; j < s->reg[at].after; j++) {
                    int k = find_owner(s, s->reg[at].afterOwner[j]);
                    if (!done[k] && (next < 0 || strcmp(s->reg[k].owner, s->reg[next].owner) < 0)) next = k;
                }
                at = next;
            }
            {
                int start = at, cur = at;
                do {
                    int next = -1;
                    if (cat(path, sizeof path, &pl, pl ? ">" : "", s->reg[cur].owner)) break;
                    for (unsigned j = 0; j < s->reg[cur].after; j++) {
                        int k = find_owner(s, s->reg[cur].afterOwner[j]);
                        if (!done[k] && seen[k] >= 0 && (next < 0 || strcmp(s->reg[k].owner, s->reg[next].owner) < 0)) next = k;
                    }
                    cur = next;
                } while (cur != start && cur >= 0);
                (void)cat(path, sizeof path, &pl, ">", s->reg[start].owner);
            }
            p3_refuse(why, "CYCLE", "state", "seal", path, "", "");
            p3tx_refusal(s->tx, "C seal", why);
            return -1;
        }
        done[best] = 1;
        s->order[placed++] = (unsigned)best;
    }
    s->sealed = 1;
    {
        char line[CS_PART_MAX * (MW_KEY_MAX + 1) + 1];
        size_t n = 0;
        line[0] = '\0';
        for (unsigned i = 0; i < s->nreg; i++)
            if (cat(line, sizeof line, &n, i ? "," : "", s->reg[s->order[i]].owner)) break;      /* cannot happen: sized for 8 full ids */
        p3tx_line(s->tx, "C seal order=%s", line);
    }
    return 0;
}

static int uses(const PcParticipant *p, const char *use)
{
    for (unsigned i = 0; i < p->uses; i++) if (strcmp(p->use[i], use) == 0) return (int)i;
    return -1;
}

int cs_begin(CsState *s, const char *use, uint64_t expectedGeneration, uint64_t *op, P3Refusal *why)
{
    char ex[24], ac[24];

    if (!s->sealed) { p3_refuse(why, "NOT_SEALED", "state", "begin", use, "", ""); p3tx_refusal(s->tx, "C begin", why); return -1; }
    if (s->phase != CS_IDLE) { p3_refuse(why, "BUSY", "state", "begin", use, "", ""); p3tx_refusal(s->tx, "C begin", why); return -1; }
    if (s->journal) { p3_refuse(why, "RECOVERY_REQUIRED", "state", "begin", use, "", ""); p3tx_refusal(s->tx, "C begin", why); return -1; }
    if ((s->installed.present ? s->installed.generation : 0) != expectedGeneration) {
        snprintf(ex, sizeof ex, "%llu", (unsigned long long)expectedGeneration);
        snprintf(ac, sizeof ac, "%llu", (unsigned long long)(s->installed.present ? s->installed.generation : 0));
        p3_refuse(why, "GENERATION", "state", "begin", use, ex, ac);
        p3tx_refusal(s->tx, "C begin", why);
        return -1;
    }
    /* every required participant must cover this use (no-state declarations count): otherwise the capability is blocked */
    for (unsigned i = 0; i < s->nreg; i++)
        if (s->reg[i].required && uses(&s->reg[i], use) < 0) {
            p3_refuse(why, "PARTICIPANT_MISSING", s->reg[i].owner, "begin", use, "", "");
            p3tx_refusal(s->tx, "C begin", why);
            return -1;
        }
    s->phase = CS_SAVE;
    s->op = *op = ++s->opSerial;
    s->txnEdge = -1;
    s->txnExpected = expectedGeneration;
    snprintf(s->txnUse, sizeof s->txnUse, "%s", use);
    memset(&s->candidate, 0, sizeof s->candidate);
    p3tx_line(s->tx, "C begin %s expected-generation=%llu", use, (unsigned long long)expectedGeneration);
    return 0;
}

static void manifest_of(const CsPair *pr, uint8_t out[32])
{
    uint8_t buf[2048];
    MwWriter w;
    size_t len = 0;

    mw_begin(&w, buf, sizeof buf, "p3.pair", 1);
    mw_fu64(&w, "generation", pr->generation);
    mw_key(&w, "parts");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < pr->nparts; i++) {
        uint8_t h[32];
        mw_digest(pr->bytes[i], pr->len[i], h);
        mw_rec_begin(&w);
        mw_fhash(&w, "hash", h);
        mw_fk(&w, "owner", pr->owner[i]);
        mw_fu64(&w, "size", pr->len[i]);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_end(&w, &len);
    mw_digest(buf, len, out);
}

static void hex8(const uint8_t h[32], char out[17])
{
    static const char hx[] = "0123456789abcdef";

    for (unsigned i = 0; i < 8; i++) { out[2 * i] = hx[h[i] >> 4]; out[2 * i + 1] = hx[h[i] & 15]; }
    out[16] = '\0';
}

static int op_ok(CsState *s, int phase, uint64_t op, const char *what, P3Refusal *why)
{
    char ex[24], ac[24];

    if (s->phase != phase) {
        snprintf(ex, sizeof ex, "%s", phase == CS_SAVE ? "save" : "load-ready");
        snprintf(ac, sizeof ac, "%s", s->phase == CS_SAVE ? "save" : s->phase == CS_LOAD_READY ? "load-ready" : "idle");
        p3_refuse(why, "PHASE", "state", what, "", ex, ac);
        return -1;
    }
    if (op != s->op) {
        snprintf(ex, sizeof ex, "op%llu", (unsigned long long)s->op);
        snprintf(ac, sizeof ac, "op%llu", (unsigned long long)op);
        p3_refuse(why, "STALE_OP", "state", what, "", ex, ac);
        return -1;
    }
    return 0;
}

int cs_publish(CsState *s, uint64_t op, const char *stopAfter, P3Refusal *why)
{
    char m[17];
    uint8_t scratch[CS_PART_BYTES];

    if (op_ok(s, CS_SAVE, op, "publish", why)) { p3tx_refusal(s->tx, "C publish", why); return -1; }
    /* capture against one frozen revision, in sealed order, into scratch: every part within the physical AND the declared budget */
    memset(&s->candidate, 0, sizeof s->candidate);
    s->candidate.generation = s->txnExpected + 1;
    for (unsigned i = 0; i < s->nreg; i++) {
        unsigned k = s->order[i];
        int u = uses(&s->reg[k], s->txnUse);
        size_t len = 0, cap = s->reg[k].maxBytes[u < 0 ? 0 : u] < CS_PART_BYTES ? (size_t)s->reg[k].maxBytes[u < 0 ? 0 : u] : CS_PART_BYTES;
        if (u < 0) continue;
        if (s->candidate.nparts >= CS_PART_MAX || s->ops[k].capture(s->ops[k].self, s->txnUse, scratch, cap, &len) || len > cap) {
            char a[24];
            snprintf(a, sizeof a, "%llu", (unsigned long long)len);
            p3_refuse(why, "CAPTURE", s->reg[k].owner, "publish", s->txnUse, "within budget", a);
            p3tx_refusal(s->tx, "C publish", why);
            /* the whole transaction is aborted: no partial candidate, no busy flag, a retry starts from begin */
            memset(&s->candidate, 0, sizeof s->candidate);
            s->phase = CS_IDLE;
            s->op = 0;
            s->txnEdge = -1;
            p3tx_line(s->tx, "C   transaction aborted whole (nothing captured is kept)");
            return -1;
        }
        memcpy(s->candidate.bytes[s->candidate.nparts], scratch, len);
        snprintf(s->candidate.owner[s->candidate.nparts], sizeof s->candidate.owner[0], "%s", s->reg[k].owner);
        s->candidate.len[s->candidate.nparts++] = len;
    }
    s->candidate.present = 1;
    manifest_of(&s->candidate, s->candidate.manifest);
    hex8(s->candidate.manifest, m);
    for (int e = s->txnEdge + 1; e < EDGE_COUNT; e++) {
        s->txnEdge = e;
        if (e == 1) s->journal = 1;                            /* durable pending(old,new,txn) */
        if (e == EDGE_DECISION) s->journal = 2;                /* durable commit decision */
        if (e == 5) s->installed = s->candidate;               /* atomic current-pointer switch */
        if (e == EDGE_COUNT - 1) s->journal = 0;               /* cleanup of owned staging */
        if (e == 3) p3tx_line(s->tx, "C   edge %s manifest=%s", kEdges[e], m);
        else p3tx_line(s->tx, "C   edge %s", kEdges[e]);
        if (stopAfter && stopAfter[0] && strcmp(stopAfter, kEdges[e]) == 0) {
            p3tx_line(s->tx, "C   KILLED after %s (journal=%s)", kEdges[e], s->journal == 2 ? "decision" : s->journal ? "pending" : "none");
            s->phase = CS_IDLE;                                /* the process is gone; the card and journal remain */
            s->op = 0;
            return 1;
        }
    }
    s->phase = CS_IDLE;
    s->op = 0;
    p3tx_line(s->tx, "C publish done generation=%llu (acknowledged)", (unsigned long long)s->installed.generation);
    return 0;
}

const char *cs_abort(CsState *s)
{
    const char *r;


    int busy = s->phase == CS_SAVE;

    if (s->phase == CS_LOAD_READY) r = "none";                     /* a prepared load is cancelled with cs_cancel_load and its token */
    else if (s->txnEdge < 0 && !busy) r = "none";
    else if (s->txnEdge >= EDGE_DECISION) r = "already-committed";
    else if (!busy && s->journal) r = "recovery-required";        /* the transaction's process is gone: recover(), not cancel */
    else {
        r = "aborted";
        s->journal = 0;
        memset(&s->candidate, 0, sizeof s->candidate);
    }
    if (busy) { s->phase = CS_IDLE; s->op = 0; }
    p3tx_line(s->tx, "C abort -> %s", r);
    return r;
}

const char *cs_recover(CsState *s)
{
    const char *r;

    if (s->journal == 0) r = "clean";
    else if (s->journal == 1) {
        r = "restored-old";                                   /* pending only: the verified old pair (or its absence) stays */
        memset(&s->candidate, 0, sizeof s->candidate);
    } else {
        uint8_t h[32];
        manifest_of(&s->candidate, h);
        if (s->candidate.present && memcmp(h, s->candidate.manifest, 32) == 0) {
            r = "finished-new";                               /* the decision is durable: finish the VERIFIED new pair */
            s->installed = s->candidate;
        } else {
            r = "quarantined";                                /* a decided pair that fails its manifest is never installed */
            memset(&s->candidate, 0, sizeof s->candidate);
        }
    }
    s->journal = 0;
    s->txnEdge = -1;
    p3tx_line(s->tx, "C recover -> %s (installed generation=%llu)", r, (unsigned long long)(s->installed.present ? s->installed.generation : 0));
    return r;
}

int cs_prepare_load(CsState *s, uint64_t *op, P3Refusal *why)
{
    char m[17], a[24];
    uint8_t h[32];

    if (s->journal) { p3_refuse(why, "RECOVERY_REQUIRED", "state", "load", "", "", ""); p3tx_refusal(s->tx, "C prepare-load", why); return -1; }
    if (!s->installed.present) { p3_refuse(why, "NO_PAIR", "state", "load", "", "", ""); p3tx_refusal(s->tx, "C prepare-load", why); return -1; }
    if (s->phase != CS_IDLE) { p3_refuse(why, "BUSY", "state", "load", "", "", ""); p3tx_refusal(s->tx, "C prepare-load", why); return -1; }
    manifest_of(&s->installed, h);
    if (memcmp(h, s->installed.manifest, 32) != 0) {
        p3_refuse(why, "INTEGRITY", "state", "load", "manifest", "", "");
        p3tx_refusal(s->tx, "C prepare-load", why);
        return -1;
    }
    hex8(h, m);
    /* 1. the COMPLETE directory: every part names a registered owner once, within its exact_load budget */
    for (unsigned j = 0; j < s->installed.nparts; j++) {
        int k = find_owner(s, s->installed.owner[j]), u;
        for (unsigned i = 0; i < j; i++)
            if (strcmp(s->installed.owner[i], s->installed.owner[j]) == 0) {
                p3_refuse(why, "DUPLICATE_PART", s->installed.owner[j], "load", "", "", "");
                p3tx_refusal(s->tx, "C prepare-load", why);
                return -1;
            }
        if (k < 0) {
            p3_refuse(why, "UNKNOWN_PART", s->installed.owner[j], "load", "", "", "");
            p3tx_refusal(s->tx, "C prepare-load", why);
            return -1;
        }
        u = uses(&s->reg[k], "exact_load");
        if (u < 0 || s->installed.len[j] > s->reg[k].maxBytes[u] || s->installed.len[j] > CS_PART_BYTES) {
            snprintf(a, sizeof a, "%llu", (unsigned long long)s->installed.len[j]);
            p3_refuse(why, u < 0 ? "PARTICIPANT_MISSING" : "LIMIT", s->installed.owner[j], "load", "exact_load", "", a);
            p3tx_refusal(s->tx, "C prepare-load", why);
            return -1;
        }
    }
    /* 2. every required participant covers exact_load and has its part; 3. every part validated in scratch: nothing is mutated */
    for (unsigned i = 0; i < s->nreg; i++) {
        unsigned k = s->order[i];
        int found = -1;
        const char *bad;
        if (s->reg[k].required && uses(&s->reg[k], "exact_load") < 0) {
            p3_refuse(why, "PARTICIPANT_MISSING", s->reg[k].owner, "load", "exact_load", "", "");
            p3tx_refusal(s->tx, "C prepare-load", why);
            return -1;
        }
        for (unsigned j = 0; j < s->installed.nparts; j++) if (strcmp(s->installed.owner[j], s->reg[k].owner) == 0) found = (int)j;
        if (found < 0) {
            if (!s->reg[k].required) continue;
            p3_refuse(why, "PART_MISSING", s->reg[k].owner, "load", "", "", "");
            p3tx_refusal(s->tx, "C prepare-load", why);
            return -1;
        }
        bad = s->ops[k].validate(s->ops[k].self, "exact_load", s->installed.bytes[found], s->installed.len[found]);
        if (bad) {
            p3_refuse(why, bad, s->reg[k].owner, "load", "", "", "");
            p3tx_refusal(s->tx, "C prepare-load", why);
            p3tx_line(s->tx, "C   prior world unchanged (refused before any mutation)");
            return -1;
        }
    }
    s->prepared = s->installed;                     /* the immutable copy apply commits */
    s->phase = CS_LOAD_READY;
    s->op = *op = ++s->opSerial;
    p3tx_line(s->tx, "C prepare-load generation=%llu manifest=%s ready", (unsigned long long)s->installed.generation, m);
    return 0;
}

int cs_cancel_load(CsState *s, uint64_t op, const char *reason, P3Refusal *why)
{
    if (op_ok(s, CS_LOAD_READY, op, "cancel-load", why)) { p3tx_refusal(s->tx, "C cancel-load", why); return -1; }
    s->phase = CS_IDLE;
    s->op = 0;
    memset(&s->prepared, 0, sizeof s->prepared);
    p3tx_line(s->tx, "C cancel-load reason=%s (prior world unchanged; nothing applied)", reason);
    return 0;
}

int cs_apply(CsState *s, uint64_t op, P3Refusal *why)
{
    if (op_ok(s, CS_LOAD_READY, op, "apply", why)) { p3tx_refusal(s->tx, "C apply", why); return -1; }
    if (s->prepared.generation != (s->installed.present ? s->installed.generation : 0)) {
        p3_refuse(why, "STALE_OP", "state", "apply", "generation", "", "");
        p3tx_refusal(s->tx, "C apply", why);
        return -1;
    }
    for (unsigned i = 0; i < s->nreg; i++) {
        unsigned k = s->order[i];
        for (unsigned j = 0; j < s->prepared.nparts; j++)
            if (strcmp(s->prepared.owner[j], s->reg[k].owner) == 0) s->ops[k].commit(s->ops[k].self, s->prepared.bytes[j], s->prepared.len[j]);
    }
    s->phase = CS_IDLE;
    s->op = 0;
    p3tx_line(s->tx, "C apply generation=%llu (one barrier, infallible commits in sealed order) -> Loaded", (unsigned long long)s->prepared.generation);
    return 0;
}
