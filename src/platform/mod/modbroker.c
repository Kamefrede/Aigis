/* Agreement A v1 broker STUB (docs/p3/MODAPI-CONTRACTS.md, REVIEW §5): producers own truth (reserve before the synchronous
 * init, accept after publication, cancel without a phantom event), native settle is not the queue drain (children registered
 * before enqueue and retired explicitly, one close per root), one pump per tick that publishes copies only, requests return
 * tickets (not values) revalidated at the barrier, and freeze/invalidate fences every token, ticket and root of an attempt.
 * Bounds (MODAPI-CONTRACTS.md "Stub bounds"): every mandatory fact (header, finish, retire, Ended) is reserved with its root before
 * anything is visible, an optional capture past the budget is refused (never dropped), a barrier encodes its batch into scratch and
 * commits ordinals, tick, world and tickets only after the encoding succeeded; a broken invariant is a fail-stop. While frozen,
 * nothing moves: capture, accept, cancel, retire, close, terminal, reserve, request and pump are all FENCED; drain + release resumes
 * the same attempt, invalidate starts the next.
 * Not linked into the game. See modstub.h. */
#include "modstub.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void p3tx_init(P3Tx *t, char *buf, size_t cap)
{
    memset(t, 0, sizeof *t);
    t->buf = buf;
    t->cap = cap;
    if (cap) buf[0] = '\0';
}

void p3tx_line(P3Tx *t, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (!t || t->overflow) return;
    va_start(ap, fmt);
    n = vsnprintf(t->buf + t->len, t->cap - t->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n + 2 > t->cap - t->len) { t->overflow = 1; return; }
    t->len += (size_t)n;
    t->buf[t->len++] = '\n';
    t->buf[t->len] = '\0';
    t->lines++;
}

void p3tx_refusal(P3Tx *t, const char *what, const P3Refusal *r)
{
    char text[320];

    p3_refusal_text(r, text, sizeof text);
    p3tx_line(t, "%s -> %s", what, text);
}

/* ------------------------------------------------------------------ tokens */
static int tok_root(AbBroker *b, const AbToken *t, const char *phase, P3Refusal *why)
{
    char ex[24], ac[24];

    if (!t || t->slot >= AB_ROOTS_MAX) { p3_refuse(why, "BAD_TOKEN", "broker", phase, "", "", ""); return -1; }
    if (t->attempt != b->epoch.attempt) {
        snprintf(ex, sizeof ex, "attempt%llu", (unsigned long long)b->epoch.attempt);
        snprintf(ac, sizeof ac, "attempt%llu", (unsigned long long)t->attempt);
        p3_refuse(why, "STALE_TOKEN", "broker", phase, "token", ex, ac);
        return -1;
    }
    if (!b->root[t->slot].used || b->root[t->slot].nonce != t->nonce) { p3_refuse(why, "BAD_TOKEN", "broker", phase, "", "", ""); return -1; }
    return (int)t->slot;
}

static int live(AbBroker *b, const char *phase, const char *key, P3Refusal *why)
{
    if (b->broken) { p3_refuse(why, "BROKEN", "broker", phase, key, "", ""); return -1; }
    if (b->frozen) { p3_refuse(why, "FENCED", "broker", phase, key, "", ""); return -1; }
    return 0;
}

static unsigned in_use(const AbBroker *b) { return b->nheld + b->nfifo + b->reservedFacts; }

/* a mandatory fact: its slot was reserved; a missing slot is a broken invariant, so the broker stops (fail-stop), never drops */
static void fifo_push(AbBroker *b, const char *kind, uint64_t serial, const char *detail)
{
    if (b->reservedFacts == 0 || b->nfifo >= AB_FACTS_MAX) {
        b->broken = 1;
        p3tx_line(b->tx, "A FAIL-STOP: no reserved slot for mandatory fact %s", kind);
        return;
    }
    b->reservedFacts--;
    snprintf(b->fifo[b->nfifo].kind, sizeof b->fifo[b->nfifo].kind, "%s", kind);
    b->fifo[b->nfifo].serial = serial;
    snprintf(b->fifo[b->nfifo].detail, sizeof b->fifo[b->nfifo].detail, "%s", detail ? detail : "");
    b->nfifo++;
}

void ab_init(AbBroker *b, const P3Epoch *e, P3Tx *tx)
{
    memset(b, 0, sizeof *b);
    b->epoch = *e;
    b->tx = tx;
    b->nextTicket = 1;
    b->reservedFacts = 1;                       /* Ended, once per attempt */
    p3tx_line(tx, "A init run=%llu attempt=%llu battle=%llu world=%llu", (unsigned long long)e->run, (unsigned long long)e->attempt,
              (unsigned long long)e->battle, (unsigned long long)e->worldRevision);
}

int ab_reserve(AbBroker *b, const char *kind, const AbToken *parent, AbToken *out, P3Refusal *why)
{
    int ps = -1;
    unsigned need = strcmp(kind, "child") == 0 ? 1u : 2u;     /* a child: its retire; a root: its header and its finish */

    if (live(b, "reserve", kind, why) == 0 && b->ended) p3_refuse(why, "ENDED", "broker", "reserve", kind, "", "");
    if (b->broken || b->frozen || b->ended) { p3tx_refusal(b->tx, "A reserve", why); return -1; }
    if (parent) {
        ps = tok_root(b, parent, "reserve", why);
        if (ps < 0) { p3tx_refusal(b->tx, "A reserve", why); return -1; }
        if (b->root[ps].state != 1 && b->root[ps].state != 2) {          /* a closed parent takes no new work */
            p3_refuse(why, "CLOSED", "broker", "reserve", kind, "", "");
            p3tx_refusal(b->tx, "A reserve", why);
            return -1;
        }
    }
    if (in_use(b) + need > AB_FACTS_MAX) {                               /* before anything is visible */
        char a[16];
        snprintf(a, sizeof a, "%u", in_use(b) + need);
        p3_refuse(why, "CAPACITY", "broker", "reserve", "facts", "<=128", a);
        p3tx_refusal(b->tx, "A reserve", why);
        return -1;
    }
    for (uint32_t s = 0; s < AB_ROOTS_MAX; s++) {
        AbRoot *r = &b->root[s];
        if (r->used) continue;
        memset(r, 0, sizeof *r);
        r->used = 1;
        r->nonce = (uint32_t)++b->nonce;
        snprintf(r->kind, sizeof r->kind, "%s", kind);
        r->parent = ps;
        r->state = 1;
        r->serial = ++b->serial;
        r->paid = strcmp(kind, "regular") == 0;
        b->reservedFacts += need;
        if (strcmp(kind, "child") == 0 && ps >= 0) b->root[ps].children++;      /* registered BEFORE enqueue */
        out->attempt = b->epoch.attempt;
        out->slot = s;
        out->nonce = r->nonce;
        if (ps >= 0)
            p3tx_line(b->tx, "A reserve %s serial=%llu parent=%llu", kind, (unsigned long long)r->serial,
                      (unsigned long long)b->root[ps].serial);
        else
            p3tx_line(b->tx, "A reserve %s serial=%llu", kind, (unsigned long long)r->serial);
        return 0;
    }
    p3_refuse(why, "CAPACITY", "broker", "reserve", kind, "<=32", "");
    p3tx_refusal(b->tx, "A reserve", why);
    return -1;
}

int ab_capture(AbBroker *b, const AbToken *t, const char *kind, P3Refusal *why)
{
    int s = live(b, "capture", kind, why) ? -1 : tok_root(b, t, "capture", why);

    if (s < 0) { p3tx_refusal(b->tx, "A capture", why); return -1; }
    if (b->root[s].state != 1 && b->root[s].state != 2) {
        p3_refuse(why, "CLOSED", "broker", "capture", kind, "", "");
        p3tx_refusal(b->tx, "A capture", why);
        return -1;
    }
    if (in_use(b) + 1 > AB_FACTS_MAX) {                                  /* an optional fact past the budget: refused, never dropped */
        p3_refuse(why, "CAPACITY", "broker", "capture", kind, "<=128", "129");
        p3tx_refusal(b->tx, "A capture", why);
        return -1;
    }
    b->root[s].captured++;
    if (b->root[s].state == 1) {
        /* held behind the unresolved header: captured in order, released only on accept */
        snprintf(b->held[b->nheld].kind, sizeof b->held[b->nheld].kind, "%s", kind);
        b->held[b->nheld++].root = s;
        p3tx_line(b->tx, "A capture serial=%llu %s (held)", (unsigned long long)b->root[s].serial, kind);
    } else {
        b->reservedFacts++;                                              /* the optional fact takes its slot now */
        fifo_push(b, kind, b->root[s].serial, "");
        p3tx_line(b->tx, "A capture serial=%llu %s", (unsigned long long)b->root[s].serial, kind);
    }
    return 0;
}

int ab_accept(AbBroker *b, const AbToken *t, P3Refusal *why)
{
    int s = live(b, "accept", "", why) ? -1 : tok_root(b, t, "accept", why);
    unsigned keep = 0;

    if (s < 0) { p3tx_refusal(b->tx, "A accept", why); return -1; }
    if (b->root[s].state != 1) {
        p3_refuse(why, "NOT_RESERVED", "broker", "accept", b->root[s].kind, "", "");
        p3tx_refusal(b->tx, "A accept", why);
        return -1;
    }
    b->root[s].state = 2;
    if (strcmp(b->root[s].kind, "interrupt") == 0 && b->root[s].parent >= 0) b->root[b->root[s].parent].suspended = 1;
    /* the admission header first, then its held children in capture order */
    if (strcmp(b->root[s].kind, "child") != 0)
        fifo_push(b, strcmp(b->root[s].kind, "regular") == 0 ? "turn.started" : "interrupt.started", b->root[s].serial,
                  b->root[s].paid ? "paid" : "linked");
    for (unsigned i = 0; i < b->nheld; i++) {
        if (b->held[i].root == s) {
            b->reservedFacts++;                                          /* the held slot moves to the queue (nheld shrinks below) */
            fifo_push(b, b->held[i].kind, b->root[s].serial, "");
        } else b->held[keep++] = b->held[i];
    }
    b->nheld = keep;
    p3tx_line(b->tx, "A accept serial=%llu %s%s", (unsigned long long)b->root[s].serial, b->root[s].kind,
              strcmp(b->root[s].kind, "interrupt") == 0 ? " (parent suspended, not a second paid root)" : "");
    return 0;
}

int ab_cancel(AbBroker *b, const AbToken *t, const char *reason, P3Refusal *why)
{
    int s = live(b, "cancel", reason, why) ? -1 : tok_root(b, t, "cancel", why);
    unsigned keep = 0, dropped = 0;

    if (s < 0) { p3tx_refusal(b->tx, "A cancel", why); return -1; }
    if (b->root[s].state != 1) {
        p3_refuse(why, "NOT_RESERVED", "broker", "cancel", b->root[s].kind, "", "");
        p3tx_refusal(b->tx, "A cancel", why);
        return -1;
    }
    for (unsigned i = 0; i < b->nheld; i++) {
        if (b->held[i].root == s) dropped++;
        else b->held[keep++] = b->held[i];
    }
    b->nheld = keep;
    b->root[s].state = 3;
    b->reservedFacts -= strcmp(b->root[s].kind, "child") == 0 ? 1u : 2u;   /* its promised facts are never published */
    if (strcmp(b->root[s].kind, "child") == 0 && b->root[s].parent >= 0) b->root[b->root[s].parent].children--;
    /* private diagnostic only: no phantom TurnStarted, no public ordinal consumed */
    p3tx_line(b->tx, "A cancel serial=%llu reason=%s dropped=%u (private; no public event)", (unsigned long long)b->root[s].serial,
              reason, dropped);
    b->root[s].used = 0;
    return 0;
}

int ab_child_retire(AbBroker *b, const AbToken *child, const char *disposition, P3Refusal *why)
{
    int s = live(b, "retire", disposition, why) ? -1 : tok_root(b, child, "retire", why);
    AbRoot *c;

    if (s < 0) { p3tx_refusal(b->tx, "A retire", why); return -1; }
    c = &b->root[s];
    if (strcmp(c->kind, "child") != 0 || c->state == 4) {
        p3_refuse(why, c->state == 4 ? "DOUBLE_RETIRE" : "NOT_CHILD", "broker", "retire", c->kind, "", "");
        p3tx_refusal(b->tx, "A retire", why);
        return -1;
    }
    if (c->state == 1) {
        p3_refuse(why, "NOT_ACCEPTED", "broker", "retire", "child", "", "");
        p3tx_refusal(b->tx, "A retire", why);
        return -1;
    }
    c->state = 4;
    if (c->parent >= 0) b->root[c->parent].children--;
    fifo_push(b, strcmp(disposition, "applied") == 0 ? "child.applied" : "child.cancelled", c->serial, "");
    p3tx_line(b->tx, "A retire child serial=%llu %s parent=%llu pending=%u", (unsigned long long)c->serial, disposition,
              c->parent >= 0 ? (unsigned long long)b->root[c->parent].serial : 0ull, c->parent >= 0 ? b->root[c->parent].children : 0u);
    return 0;
}

int ab_close(AbBroker *b, const AbToken *t, const char *outcome, P3Refusal *why)
{
    int s = live(b, "close", outcome, why) ? -1 : tok_root(b, t, "close", why);
    AbRoot *r;
    char n[16];

    if (s < 0) { p3tx_refusal(b->tx, "A close", why); return -1; }
    r = &b->root[s];
    if (r->state == 4) { p3_refuse(why, "DOUBLE_CLOSE", "broker", "close", r->kind, "", ""); p3tx_refusal(b->tx, "A close", why); return -1; }
    if (r->state != 2) { p3_refuse(why, "NOT_ACCEPTED", "broker", "close", r->kind, "", ""); p3tx_refusal(b->tx, "A close", why); return -1; }
    if (r->suspended) { p3_refuse(why, "SUSPENDED", "broker", "close", r->kind, "", ""); p3tx_refusal(b->tx, "A close", why); return -1; }
    if (r->children) {
        snprintf(n, sizeof n, "%u", r->children);
        p3_refuse(why, "SETTLE_PENDING", "broker", "close", "children", "0", n);
        p3tx_refusal(b->tx, "A close", why);
        return -1;
    }
    r->state = 4;
    fifo_push(b, "action.finished", r->serial, outcome);
    if (strcmp(r->kind, "interrupt") == 0 && r->parent >= 0) b->root[r->parent].suspended = 0;
    p3tx_line(b->tx, "A close serial=%llu %s outcome=%s%s", (unsigned long long)r->serial, r->kind, outcome,
              strcmp(r->kind, "interrupt") == 0 ? " (parent resumed)" : "");
    return 0;
}

int ab_terminal(AbBroker *b, const char *reason, P3Refusal *why)
{
    unsigned flushed = 0, closed = 0, cancelled = 0;

    if (live(b, "terminal", reason, why)) { p3tx_refusal(b->tx, "A terminal", why); return -1; }
    if (b->ended) { p3_refuse(why, "DOUBLE_END", "broker", "terminal", reason, "", ""); p3tx_refusal(b->tx, "A terminal", why); return -1; }
    /* terminal flush: children retired as cancelled explicitly, innermost first; open roots closed once, never inferred */
    for (int pass = 0; pass < 3; pass++)
        for (int s = AB_ROOTS_MAX - 1; s >= 0; s--) {
            AbRoot *r = &b->root[s];
            if (!r->used) continue;
            if (pass == 0 && strcmp(r->kind, "child") == 0 && r->state == 2) {
                r->state = 4;
                if (r->parent >= 0) b->root[r->parent].children--;
                fifo_push(b, "child.cancelled", r->serial, "terminal");
                flushed++;
            } else if (pass == 1 && r->state == 1) {
                r->state = 3;
                b->reservedFacts -= strcmp(r->kind, "child") == 0 ? 1u : 2u;
                if (strcmp(r->kind, "child") == 0 && r->parent >= 0) b->root[r->parent].children--;
                cancelled++;
            } else if (pass == 2 && r->state == 2 && strcmp(r->kind, "child") != 0) {
                r->state = 4;
                fifo_push(b, "action.finished", r->serial, r->suspended ? "interrupted-final" : "aborted");
                closed++;
            }
        }
    b->nheld = 0;
    b->ended = 1;
    fifo_push(b, "battle.ended", 0, reason);
    p3tx_line(b->tx, "A terminal reason=%s children-cancelled=%u roots-closed=%u reservations-cancelled=%u (Ended once)", reason, flushed,
              closed, cancelled);
    return 0;
}

int ab_request(AbBroker *b, const char *owner, const char *action, int64_t arg, uint64_t expectedWorld, uint64_t *ticket, P3Refusal *why)
{
    if (live(b, "request", action, why)) {
        p3tx_refusal(b->tx, "A request", why);
        return -1;
    }
    for (unsigned i = 0; i < AB_TICKETS_MAX; i++) {
        if (b->ticket[i].used) continue;
        b->ticket[i].used = 1;
        b->ticket[i].id = b->nextTicket++;
        snprintf(b->ticket[i].owner, sizeof b->ticket[i].owner, "%s", owner);
        snprintf(b->ticket[i].action, sizeof b->ticket[i].action, "%s", action);
        b->ticket[i].arg = arg;
        b->ticket[i].expectedWorld = expectedWorld;
        *ticket = b->ticket[i].id;
        /* a ticket, not success and not an `added` amount */
        p3tx_line(b->tx, "A request %s %s(%lld) expect-world=%llu -> ticket %llu", owner, action, (long long)arg,
                  (unsigned long long)expectedWorld, (unsigned long long)*ticket);
        return 0;
    }
    p3_refuse(why, "CAPACITY", "broker", "request", action, "<=16", "");
    p3tx_refusal(b->tx, "A request", why);
    return -1;
}

static int cmp_ticket(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

int ab_barrier(AbBroker *b, const char *kind, uint64_t tick, P3Refusal *why)
{
    static uint8_t buf[AB_BATCH_BYTES];
    MwWriter w;
    size_t len = 0, cap = b->batchCap && b->batchCap < sizeof buf ? b->batchCap : sizeof buf;
    char hex[65], ex[24], ac[24];
    unsigned applied = 0, rejected = 0, nt = 0;
    uint64_t order[AB_TICKETS_MAX][2], seq = b->publicSeq, world = b->epoch.worldRevision;

    if (b->broken) { p3_refuse(why, "BROKEN", "broker", "barrier", kind, "", ""); p3tx_refusal(b->tx, "A barrier", why); return -1; }
    if (b->ticked && tick <= b->lastTick) {
        snprintf(ex, sizeof ex, ">%llu", (unsigned long long)b->lastTick);
        snprintf(ac, sizeof ac, "%llu", (unsigned long long)tick);
        p3_refuse(why, "DUPLICATE_PUMP", "broker", "barrier", kind, ex, ac);
        p3tx_refusal(b->tx, "A barrier", why);
        return -1;
    }
    if (b->frozen) { p3_refuse(why, "FENCED", "broker", "barrier", kind, "", ""); p3tx_refusal(b->tx, "A barrier", why); return -1; }
    /* 1. seal a SCRATCH batch: copies with their would-be public ordinals, then the staged requests in ticket order against a copy
     *    of the world revision. Nothing of the broker changes here. */
    for (unsigned i = 0; i < AB_TICKETS_MAX; i++)
        if (b->ticket[i].used) { order[nt][0] = b->ticket[i].id; order[nt][1] = i; nt++; }
    qsort(order, nt, sizeof order[0], cmp_ticket);
    mw_begin(&w, buf, cap, "p3.batch", 1);
    mw_key(&w, "events");
    mw_seq_begin(&w);
    for (unsigned i = 0; i < b->nfifo; i++) {
        mw_rec_begin(&w);
        if (b->fifo[i].detail[0]) mw_fk(&w, "detail", b->fifo[i].detail);
        mw_fk(&w, "kind", b->fifo[i].kind);
        mw_fu64(&w, "seq", ++seq);
        mw_rec_end(&w);
    }
    mw_seq_end(&w);
    mw_fk(&w, "kind", kind);
    mw_key(&w, "receipts");
    mw_seq_begin(&w);
    for (unsigned k = 0; k < nt; k++) {
        unsigned i = (unsigned)order[k][1];
        int ok = b->ticket[i].expectedWorld == world && !b->ended;
        mw_rec_begin(&w);
        if (ok) mw_fi64(&w, "actual", b->ticket[i].arg);
        if (!ok) mw_fk(&w, "reason", b->ended ? "battle-ended" : "stale-revision");
        mw_fk(&w, "status", ok ? PC_STATUS_APPLIED : PC_STATUS_REJECTED);
        mw_fu64(&w, "ticket", b->ticket[i].id);
        mw_rec_end(&w);
        if (ok) world++;
    }
    mw_seq_end(&w);
    mw_fu64(&w, "tick", tick);
    if (mw_end(&w, &len)) {
        /* 2a. it does not fit: refused, and the FIFO, the tickets, the ordinals, the tick and the world are exactly as before */
        char a[16];
        snprintf(a, sizeof a, "%s", mw_error_name(w.failed));
        p3_refuse(why, "CAPACITY", "broker", "barrier", kind, "sealed batch", a);
        p3tx_refusal(b->tx, "A barrier", why);
        return -1;
    }
    /* 2b. commit: the ordinals, the queue, the tickets, the tick and the world move together */
    b->ticked = 1;
    b->lastTick = tick;
    for (unsigned i = 0; i < b->nfifo; i++)
        p3tx_line(b->tx, "A   publish #%llu %s%s%s", (unsigned long long)++b->publicSeq, b->fifo[i].kind, b->fifo[i].detail[0] ? " " : "",
                  b->fifo[i].detail);
    b->nfifo = 0;
    for (unsigned k = 0; k < nt; k++) {
        unsigned i = (unsigned)order[k][1];
        int ok = b->ticket[i].expectedWorld == b->epoch.worldRevision && !b->ended;
        p3tx_line(b->tx, "A   receipt ticket %llu %s%s", (unsigned long long)b->ticket[i].id, ok ? "applied" : "rejected ",
                  ok ? "" : (b->ended ? "battle-ended" : "stale-revision"));
        if (ok) { b->epoch.worldRevision++; applied++; } else rejected++;
        b->ticket[i].used = 0;
    }
    mw_digest_hex(buf, len, hex);
    hex[16] = '\0';
    p3tx_line(b->tx, "A barrier %s tick=%llu applied=%u rejected=%u world=%llu batch=%s", kind, (unsigned long long)tick, applied, rejected,
              (unsigned long long)b->epoch.worldRevision, hex);
    return 0;
}

int ab_freeze(AbBroker *b, uint64_t *fence, P3Refusal *why)
{
    if (b->broken) { p3_refuse(why, "BROKEN", "broker", "freeze", "", "", ""); p3tx_refusal(b->tx, "A freeze", why); return -1; }
    if (b->frozen) { p3_refuse(why, "FENCED", "broker", "freeze", "", "", ""); p3tx_refusal(b->tx, "A freeze", why); return -1; }
    b->frozen = 1;
    /* a fence is single-use and incarnation-qualified: never the same value twice in a broker's life */
    b->fence = ((uint64_t)b->epoch.attempt << 32) | (uint32_t)++b->fenceSerial;
    *fence = b->fence;
    p3tx_line(b->tx, "A freeze attempt=%llu (no new reservation, request or pump)", (unsigned long long)b->epoch.attempt);
    return 0;
}

static void drain_state(const AbBroker *b, AbDrain *d)
{
    uint8_t buf[512];
    MwWriter w;
    size_t len = 0;

    mw_begin(&w, buf, sizeof buf, "p3.drain", 1);
    mw_fu64(&w, "attempt", d->attempt);
    mw_fu64(&w, "fence", d->fence);
    mw_fu64(&w, "held", d->held);
    mw_fu64(&w, "nonce", b->nonce);
    mw_fu64(&w, "queued", d->queued);
    mw_fu64(&w, "reserved", b->reservedFacts);
    mw_fu64(&w, "roots", d->openRoots);
    mw_fu64(&w, "seq", d->publicSeq);
    mw_fu64(&w, "serial", d->serial);
    mw_fu64(&w, "tick", d->lastTick);
    mw_fu64(&w, "tickets", d->tickets);
    mw_fu64(&w, "world", d->worldRevision);
    if (mw_end(&w, &len)) len = 0;
    mw_digest(buf, len, d->state);
}

static void drain_fill(const AbBroker *b, AbDrain *d)
{
    memset(d, 0, sizeof *d);
    d->attempt = b->epoch.attempt;
    d->fence = b->fence;
    d->publicSeq = b->publicSeq;
    d->worldRevision = b->epoch.worldRevision;
    d->lastTick = b->lastTick;
    d->serial = b->serial;
    for (unsigned s = 0; s < AB_ROOTS_MAX; s++) d->openRoots += b->root[s].used && (b->root[s].state == 1 || b->root[s].state == 2);
    for (unsigned i = 0; i < AB_TICKETS_MAX; i++) d->tickets += b->ticket[i].used != 0;
    d->held = b->nheld;
    d->queued = b->nfifo;
    drain_state(b, d);
}

int ab_drain(AbBroker *b, uint64_t fence, AbDrain *out, P3Refusal *why)
{
    if (!b->frozen || fence != b->fence) {
        p3_refuse(why, "BAD_FENCE", "broker", "drain", "", "", "");
        p3tx_refusal(b->tx, "A drain", why);
        return -1;
    }
    drain_fill(b, out);
    p3tx_line(b->tx, "A drain attempt=%llu open-roots=%u tickets=%u held=%u queued=%u seq=%llu world=%llu -> %s",
              (unsigned long long)out->attempt, out->openRoots, out->tickets, out->held, out->queued, (unsigned long long)out->publicSeq,
              (unsigned long long)out->worldRevision, out->openRoots || out->tickets || out->held || out->queued ? "outstanding" : "clean");
    return 0;
}

int ab_release(AbBroker *b, uint64_t fence, const AbDrain *d, P3Refusal *why)
{
    AbDrain now;

    if (!b->frozen || fence != b->fence || !d || d->fence != fence) {
        p3_refuse(why, "BAD_FENCE", "broker", "release", "", "", "");
        p3tx_refusal(b->tx, "A release", why);
        return -1;
    }
    drain_fill(b, &now);
    if (memcmp(now.state, d->state, 32) != 0) {
        p3_refuse(why, "DRAIN_CHANGED", "broker", "release", "", "", "");
        p3tx_refusal(b->tx, "A release", why);
        return -1;
    }
    b->frozen = 0;
    b->fence = 0;                                   /* single use: this fence opens nothing again */
    p3tx_line(b->tx, "A release attempt=%llu (same attempt, tokens and tickets go on; nothing invalidated)", (unsigned long long)b->epoch.attempt);
    return 0;
}

int ab_invalidate(AbBroker *b, uint64_t fence, const char *reason, P3Refusal *why)
{
    unsigned tickets = 0, roots = 0;

    if (!b->frozen || fence != b->fence) {
        p3_refuse(why, "BAD_FENCE", "broker", "invalidate", reason, "", "");
        p3tx_refusal(b->tx, "A invalidate", why);
        return -1;
    }
    for (unsigned i = 0; i < AB_TICKETS_MAX; i++)
        if (b->ticket[i].used) { b->ticket[i].used = 0; tickets++; }      /* settled cancelled internally, never delivered */
    for (unsigned s = 0; s < AB_ROOTS_MAX; s++)
        if (b->root[s].used) { b->root[s].used = 0; roots++; }
    b->nheld = 0;
    b->nfifo = 0;
    b->reservedFacts = 1;
    b->epoch.attempt++;
    b->frozen = 0;
    b->fence = 0;
    b->ended = 0;
    b->ticked = 0;
    p3tx_line(b->tx, "A invalidate reason=%s tickets-cancelled=%u (not delivered across epochs) roots-dropped=%u -> attempt=%llu", reason,
              tickets, roots, (unsigned long long)b->epoch.attempt);
    return 0;
}
