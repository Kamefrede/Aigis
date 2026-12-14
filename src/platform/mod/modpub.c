/* Agreement B v1 publisher STUB (docs/p3/MODAPI-CONTRACTS.md, REVIEW §6): one owner prepares a complete staged generation from
 * pristine values with no reader, refuses the WHOLE recipe when any half is invalid (releasing staging in reverse, the live
 * generation untouched), loads under an exclusive read fence with a witness per product, publishes at one boundary, and retires
 * a generation only after its last pin is released: a stale lease is refused and storage is not reused before the drain.
 * Not linked into the game. See modstub.h. */
#include "modstub.h"
#include <stdio.h>
#include <string.h>

static const char *const kGenState[] = {"free", "staged", "loading", "live", "retiring", "retired"};

void bp_init(BpPublisher *p, P3Tx *tx)
{
    memset(p, 0, sizeof *p);
    p->tx = tx;
    p->live = p->loading = -1;
    p->nextGen = 1;
    p3tx_line(tx, "B init");
}

int bp_pristine(BpPublisher *p, const char *product, const char *key, int64_t value)
{
    if (p->npristine >= BP_KEYS_MAX) return -1;
    snprintf(p->pproduct[p->npristine], sizeof p->pproduct[0], "%s", product);
    snprintf(p->pkey[p->npristine], sizeof p->pkey[0], "%s", key);
    p->pvalue[p->npristine++] = value;
    return 0;
}

static int pristine_index(const BpPublisher *p, const char *product, const char *key)
{
    for (unsigned i = 0; i < p->npristine; i++)
        if (strcmp(p->pproduct[i], product) == 0 && strcmp(p->pkey[i], key) == 0) return (int)i;
    return -1;
}

static int gen_by_number(const BpPublisher *p, uint64_t gen)
{
    for (unsigned i = 0; i < BP_GENS; i++)
        if (p->g[i].state && p->g[i].gen == gen) return (int)i;
    return -1;
}

/* release the staging of slot s in reverse (keys last-staged first) */
static void release_staging(BpPublisher *p, int s, const char *why)
{
    BpGen *g = &p->g[s];

    for (unsigned i = g->nkeys; i-- > 0;) p3tx_line(p->tx, "B   release staged %s %s", g->product[i], g->key[i]);
    p3tx_line(p->tx, "B   staging released (%s); live generation %s", why,
              p->live >= 0 ? "unchanged" : "none (pristine path)");
    memset(g, 0, sizeof *g);
}

int bp_prepare(BpPublisher *p, const BpPatch *patches, unsigned n, int *frozenSlot, P3Refusal *why)
{
    int s = -1;
    BpGen *g;
    char ex[32], ac[32];

    for (unsigned i = 0; i < BP_GENS; i++) if (p->g[i].state == 0) { s = (int)i; break; }
    if (s < 0 || n > BP_PATCH_MAX) { p3_refuse(why, "CAPACITY", "publisher", "prepare", "", "", ""); p3tx_refusal(p->tx, "B prepare", why); return -1; }
    g = &p->g[s];
    memset(g, 0, sizeof *g);
    g->state = 1;
    /* stage every pristine key (complete images, same size), then apply the patches on the staging copy */
    for (unsigned i = 0; i < p->npristine; i++) {
        snprintf(g->product[i], sizeof g->product[0], "%s", p->pproduct[i]);
        snprintf(g->key[i], sizeof g->key[0], "%s", p->pkey[i]);
        g->value[i] = p->pvalue[i];
        g->nkeys++;
        {
            unsigned k, found = 0;
            for (k = 0; k < g->nproducts; k++) found |= strcmp(g->products[k], p->pproduct[i]) == 0;
            if (!found && g->nproducts < 4) snprintf(g->products[g->nproducts++], sizeof g->products[0], "%s", p->pproduct[i]);
        }
    }
    p3tx_line(p->tx, "B prepare %u patches over %u pristine keys (no reader)", n, p->npristine);
    for (unsigned i = 0; i < n; i++) {
        const BpPatch *pt = &patches[i];
        int k = pristine_index(p, pt->product, pt->key);
        if (k < 0) {
            p3_refuse(why, "UNKNOWN_KEY", pt->owner, "prepare", pt->key, "", pt->product);
        } else if (p->pvalue[k] != pt->expected) {
            /* every mod reads pristine only: a stale expectation refuses the whole recipe */
            snprintf(ex, sizeof ex, "%lld", (long long)pt->expected);
            snprintf(ac, sizeof ac, "%lld", (long long)p->pvalue[k]);
            p3_refuse(why, "STALE_EXPECTED", pt->owner, "prepare", pt->key, ex, ac);
        } else if (pt->value < pt->lo || pt->value > pt->hi) {
            snprintf(ex, sizeof ex, "%lld..%lld", (long long)pt->lo, (long long)pt->hi);
            snprintf(ac, sizeof ac, "%lld", (long long)pt->value);
            p3_refuse(why, "RANGE", pt->owner, "prepare", pt->key, ex, ac);
        } else {
            g->value[k] = pt->value;
            p3tx_line(p->tx, "B   staged %s %s %lld -> %lld (%s)", pt->product, pt->key, (long long)p->pvalue[k], (long long)pt->value, pt->owner);
            continue;
        }
        p3tx_refusal(p->tx, "B prepare", why);
        release_staging(p, s, "whole recipe refused");
        return -1;
    }
    *frozenSlot = s;
    p3tx_line(p->tx, "B frozen slot=%d (%u products)", s, g->nproducts);
    return 0;
}

int bp_begin_load(BpPublisher *p, int s, const char *reason, P3Refusal *why)
{
    if (s < 0 || s >= (int)BP_GENS || p->g[s].state != 1) {
        p3_refuse(why, "NOT_FROZEN", "publisher", "begin-load", reason, "", "");
        p3tx_refusal(p->tx, "B begin-load", why);
        return -1;
    }
    if (p->loading >= 0) { p3_refuse(why, "BUSY", "publisher", "begin-load", reason, "", ""); p3tx_refusal(p->tx, "B begin-load", why); return -1; }
    p->loading = s;
    p->g[s].state = 2;
    p->g[s].loadEpoch = ++p->loadEpoch;
    p3tx_line(p->tx, "B begin-load reason=%s load-epoch=%llu (read fence held: no new pin)", reason, (unsigned long long)p->loadEpoch);
    return 0;
}

static int product_index(const BpGen *g, const char *product)
{
    for (unsigned i = 0; i < g->nproducts; i++) if (strcmp(g->products[i], product) == 0) return (int)i;
    return -1;
}

int bp_source(BpPublisher *p, const char *product, P3Refusal *why)
{
    if (p->loading < 0 || product_index(&p->g[p->loading], product) < 0) {
        p3_refuse(why, p->loading < 0 ? "NO_LOAD" : "UNKNOWN_PRODUCT", "publisher", "source", product, "", "");
        p3tx_refusal(p->tx, "B source", why);
        return -1;
    }
    p3tx_line(p->tx, "B source %s (immutable staged bytes for the copy)", product);
    return 0;
}

int bp_loaded(BpPublisher *p, const char *product, P3Refusal *why)
{
    int k;

    if (p->loading < 0 || (k = product_index(&p->g[p->loading], product)) < 0) {
        p3_refuse(why, p->loading < 0 ? "NO_LOAD" : "UNKNOWN_PRODUCT", "publisher", "loaded", product, "", "");   /* a stale completion */
        p3tx_refusal(p->tx, "B loaded", why);
        return -1;
    }
    if (p->g[p->loading].loaded & (1u << k)) {
        p3_refuse(why, "DOUBLE_WITNESS", "publisher", "loaded", product, "", "");
        p3tx_refusal(p->tx, "B loaded", why);
        return -1;
    }
    p->g[p->loading].loaded |= 1u << k;
    p3tx_line(p->tx, "B loaded %s (witness)", product);
    return 0;
}

int bp_publish(BpPublisher *p, P3Refusal *why)
{
    BpGen *g;
    char ex[8], ac[8];
    int old = p->live;

    if (p->loading < 0) { p3_refuse(why, "NO_LOAD", "publisher", "publish", "", "", ""); p3tx_refusal(p->tx, "B publish", why); return -1; }
    g = &p->g[p->loading];
    if (g->loaded != (1u << g->nproducts) - 1u) {
        snprintf(ex, sizeof ex, "%u", g->nproducts);
        snprintf(ac, sizeof ac, "%u", (unsigned)__builtin_popcount(g->loaded));
        p3_refuse(why, "MISSING_WITNESS", "publisher", "publish", "products", ex, ac);
        p3tx_refusal(p->tx, "B publish", why);
        return -1;
    }
    g->state = 3;
    g->gen = p->nextGen++;
    p->live = p->loading;
    p->loading = -1;
    if (old >= 0) {
        p->g[old].state = p->g[old].pins ? 4 : 5;
        p3tx_line(p->tx, "B   generation %llu %s (pins=%u)", (unsigned long long)p->g[old].gen, kGenState[p->g[old].state], p->g[old].pins);
    }
    p3tx_line(p->tx, "B publish generation %llu load-epoch=%llu (fence released)", (unsigned long long)g->gen, (unsigned long long)g->loadEpoch);
    return 0;
}

int bp_abort(BpPublisher *p, const char *reason)
{
    if (p->loading < 0) return -1;
    p3tx_line(p->tx, "B abort reason=%s (before the first live write)", reason);
    release_staging(p, p->loading, reason);
    p->loading = -1;
    return 0;
}

int bp_pin(BpPublisher *p, const char *reader, BpLease *out, P3Refusal *why)
{
    if (p->loading >= 0 || p->live < 0) {
        p3_refuse(why, p->loading >= 0 ? "FENCED" : "NO_GENERATION", "publisher", "pin", reader, "", "");
        p3tx_refusal(p->tx, "B pin", why);
        return -1;
    }
    for (unsigned i = 0; i < BP_LEASES_MAX; i++) {
        if (p->lease[i].used) continue;
        p->lease[i].used = 1;
        p->lease[i].serial = ++p->leaseSerial;
        p->lease[i].slot = p->live;
        snprintf(p->lease[i].reader, sizeof p->lease[i].reader, "%s", reader);
        p->g[p->live].pins++;
        out->gen = p->g[p->live].gen;
        out->loadEpoch = p->g[p->live].loadEpoch;
        out->slot = i;
        out->serial = p->lease[i].serial;
        p3tx_line(p->tx, "B pin %s generation %llu (pins=%u)", reader, (unsigned long long)out->gen, p->g[p->live].pins);
        return 0;
    }
    p3_refuse(why, "CAPACITY", "publisher", "pin", reader, "", "");
    p3tx_refusal(p->tx, "B pin", why);
    return -1;
}

static int lease_slot(BpPublisher *p, const BpLease *l, const char *phase, P3Refusal *why)
{
    int s;
    char ex[24], ac[24];

    if (!l || l->slot >= BP_LEASES_MAX || !p->lease[l->slot].used || p->lease[l->slot].serial != l->serial) {
        snprintf(ac, sizeof ac, "gen%llu", l ? (unsigned long long)l->gen : 0ull);
        p3_refuse(why, "STALE_LEASE", "publisher", phase, "lease", "pinned", ac);
        return -1;
    }
    s = p->lease[l->slot].slot;
    if (p->g[s].gen != l->gen || p->g[s].loadEpoch != l->loadEpoch) {
        snprintf(ex, sizeof ex, "epoch%llu", (unsigned long long)p->g[s].loadEpoch);
        snprintf(ac, sizeof ac, "epoch%llu", (unsigned long long)l->loadEpoch);
        p3_refuse(why, "STALE_LEASE", "publisher", phase, "lease", ex, ac);
        return -1;
    }
    return s;
}

int bp_read(BpPublisher *p, const BpLease *l, const char *key, int64_t *value, P3Refusal *why)
{
    int s = lease_slot(p, l, "read", why);

    if (s < 0) { p3tx_refusal(p->tx, "B read", why); return -1; }
    for (unsigned i = 0; i < p->g[s].nkeys; i++)
        if (strcmp(p->g[s].key[i], key) == 0) {
            *value = p->g[s].value[i];
            p3tx_line(p->tx, "B read gen %llu %s = %lld", (unsigned long long)l->gen, key, (long long)*value);
            return 0;
        }
    p3_refuse(why, "UNKNOWN_KEY", "publisher", "read", key, "", "");
    p3tx_refusal(p->tx, "B read", why);
    return -1;
}

int bp_release(BpPublisher *p, const BpLease *l, P3Refusal *why)
{
    int s = lease_slot(p, l, "release", why);

    if (s < 0) { p3tx_refusal(p->tx, "B release", why); return -1; }
    p->lease[l->slot].used = 0;
    p->g[s].pins--;
    p3tx_line(p->tx, "B release %s generation %llu (pins=%u)", p->lease[l->slot].reader, (unsigned long long)l->gen, p->g[s].pins);
    if (p->g[s].state == 4 && p->g[s].pins == 0) {
        p->g[s].state = 5;
        p3tx_line(p->tx, "B   generation %llu retired (last reader drained)", (unsigned long long)l->gen);
    }
    return 0;
}

int bp_retire(BpPublisher *p, uint64_t gen, P3Refusal *why)
{
    int s = gen_by_number(p, gen);

    if (s < 0 || p->g[s].state == 5) { p3_refuse(why, "UNKNOWN_GENERATION", "publisher", "retire", "", "", ""); p3tx_refusal(p->tx, "B retire", why); return -1; }
    if (s == p->live) p->live = -1;
    p->g[s].state = p->g[s].pins ? 4 : 5;
    p3tx_line(p->tx, "B retire generation %llu -> %s (pins=%u; no new pin)", (unsigned long long)gen, kGenState[p->g[s].state], p->g[s].pins);
    return 0;
}

int bp_reuse(BpPublisher *p, uint64_t gen, P3Refusal *why)
{
    int s = gen_by_number(p, gen);
    char ac[8];

    if (s < 0) { p3_refuse(why, "UNKNOWN_GENERATION", "publisher", "reuse", "", "", ""); p3tx_refusal(p->tx, "B reuse", why); return -1; }
    if (p->g[s].state != 5) {
        snprintf(ac, sizeof ac, "%u", p->g[s].pins);
        p3_refuse(why, "READERS_PINNED", "publisher", "reuse", kGenState[p->g[s].state], "0", ac);
        p3tx_refusal(p->tx, "B reuse", why);
        return -1;
    }
    p3tx_line(p->tx, "B reuse storage of generation %llu", (unsigned long long)gen);
    memset(&p->g[s], 0, sizeof p->g[s]);
    return 0;
}
