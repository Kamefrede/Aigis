/* Orpheus mod API: the capture-only native fact broker (B2a; docs/p3/MODAPI.md "The fact broker"; Agreement A v1 items 1-4 of
 * docs/p3/MODAPI-CONTRACTS.md as far as capture goes).
 *
 * Native owners SETTLE and the broker only records what they settled: a fact is captured at its settle point (the battle's
 * btlStart / btlDestroy sites, the order's admission, an action's settle after its finish, the main battle state's init, the
 * calendar's day start, the field's control and teardown), held in ONE bounded queue of the epoch and published at the next named
 * barrier (the end of a game tick, the title boundary, the load boundary) in capture order: one total order per epoch, the public
 * ordinal assigned at publication with no gap. A published fact is an immutable copy; it goes to a fixed subscriber list: the trace
 * (one `p3mod: E` line per fact in the mod log) and the package's provider when it observes `facts` (the test observer). No script
 * receives anything (B2b). No ticket, no request, no decision: capture only.
 *
 * Rules (each has a negative test: tools/p3/tests/modapi_host_test.c, and in a game run the fixture orpheus.fixture-facts):
 *   - one pump per (tick, domain); a barrier reached while a batch is being delivered is refused (never nested);
 *   - a fact raised while a batch is being delivered is queued for the NEXT batch, never delivered inside the current one;
 *   - a fact at an unknown site is refused (counted and logged once per site), never queued;
 *   - a kind the capability catalogue does not make available for (target, profile) is never captured (counted);
 *   - overflow fails closed: a batch larger than a subscriber's quota stops THAT subscriber (it is never given a partial batch); a
 *     full queue stops the broker (every subscriber, the pending facts are discarded unpublished); the game always continues;
 *   - the title and load boundaries are barriers: what was captured before them is published in the old epoch, then the epoch
 *     changes (run + 1, ordinals restart, open roots of the action ledger dropped) and the new epoch's first fact is epoch.begin.
 * Nothing here reads or writes game memory, draws a random number or calls into the game: the facts come from the scalars the
 * sites pass. With no package that observes `facts` nothing here runs (the sites' p3m_on bits are clear). */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "p3mod_host.h"
#include "p3mod/site_bridge.h"
#include "modcaps.h"

#define FB_QUEUE_MAX 128u          /* facts captured between two barriers (a tick has a handful; overflow = the broker stops) */
#define FB_VALUES 8u               /* payload values of one fact (P3M_FACTV_A ...) */
#define FB_ROOTS 24u               /* open or closed-but-unsettled roots of the action ledger */
#define FB_PROVIDER_QUOTA 32u      /* facts one batch may hold for the provider subscriber; more = that subscriber stops */
#define FB_REFUSED_LOGGED 8u       /* distinct refusal lines logged (the counters go on) */

static const char *const kKindNames[P3M_FACT_KIND_MAX] = {
    NULL, "epoch.begin", "battle.begin", "battle.end", "turn.started", "action.settled", "battle.phase", "calendar.day",
    "field.enter", "field.exit", "menu.open", "shuffle.time", "level.up", "field.teardown", NULL, "fixture.echo"};
/* menu.open, shuffle.time and level.up are names of the catalogue with no reviewed site yet: nothing captures them (UNAVAILABLE rows).
 * field.enter / field.exit are a PAIR for consumers (parent decision, the join): field.exit is published only for the field the player
 * ENTERED (took control of), once, when it is left: its root torn down (c = 1), another field taking control without that teardown
 * (c = 2) or the epoch ending at the title / load barrier (c = 3, published in the old epoch). The raw teardown of every field root
 * (also of the many fields the player never controls: event and transition maps) is the separate diagnostic kind field.teardown. A
 * second START_CONTROL of the field already entered (control regained after an event) is not a new enter. */

typedef struct FbFact {
    uint32_t kind, run, battle;
    uint64_t tick;
    uint32_t present;              /* bit i: v[i] is present (absent data is absent, never zero) */
    int32_t v[FB_VALUES];
} FbFact;

typedef struct FbRoot {
    int state;                     /* 0 free, 1 reserved, 2 committed (open), 3 closed (its tail runs until it settles) */
    int id, interrupt, how;
    int turn;
    uint32_t order;                /* reservation serial: the innermost open root is the latest reserved */
    int32_t applied, hp, sp;
} FbRoot;

enum { SUB_TRACE = 0, SUB_PROVIDER = 1, SUB_TEST = 2, SUB_COUNT = 3 };

static struct {
    int armed, stopped, delivering, terminal, inBattle;
    uint32_t kinds;                /* P3M_FACT_* bits available for this (target, profile) */
    uint32_t run;
    uint64_t tick, seq;
    uint32_t reserveSerial;
    uint64_t lastPump[4];
    int pumped[4];
    FbFact q[FB_QUEUE_MAX];
    unsigned nq;
    FbFact batch[FB_QUEUE_MAX];
    unsigned nbatch;
    FbRoot root[FB_ROOTS];
    struct { int open; int32_t major, minor; } field;   /* the field the player entered (field.enter published), until its field.exit */
    int subStopped[SUB_COUNT];
    unsigned quota[SUB_COUNT];
    P3ModFactStats st;
    unsigned refusedLogged;
} B;

#ifdef P3MOD_TEST_PROVIDERS
static void (*gTestObserver)(const P3MValue *values, uint32_t count);
void p3mod_facts_test_observer(void (*fn)(const P3MValue *values, uint32_t count)) { gTestObserver = fn; }
void p3mod_facts_test_quota(unsigned quota) { B.quota[SUB_TEST] = quota; }
#endif

const char *p3mod_fact_name(uint32_t kind) { return kind < P3M_FACT_KIND_MAX ? kKindNames[kind] : NULL; }
void p3mod_facts_stats(P3ModFactStats *out) { *out = B.st; }
uint64_t p3mod_facts_tick(void) { return B.tick; }

static void diag(const char *fmt, ...)
{
    char text[320];
    va_list ap;

    /* refusal lines: bounded, the counters keep counting */
    if (B.refusedLogged >= FB_REFUSED_LOGGED) return;
    B.refusedLogged++;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    p3mod_log("%s", text);
}

/* ---- arming ---- */

void p3mod_facts_arm(unsigned target, unsigned profile)
{
    char member[64];

    memset(&B, 0, sizeof B);
    for (uint32_t k = 1; k < P3M_FACT_KIND_MAX; k++) {
        const McMember *m;
        if (!kKindNames[k]) continue;
        snprintf(member, sizeof member, "fact.%s", kKindNames[k]);
        m = mc_find(member);
        if (m && mc_available(m, target, profile)) B.kinds |= 1u << k;
    }
    B.quota[SUB_TRACE] = FB_QUEUE_MAX;
    B.quota[SUB_PROVIDER] = FB_PROVIDER_QUOTA;
    B.quota[SUB_TEST] = FB_QUEUE_MAX;
    B.armed = 1;
    p3mod_log("F armed: capture only, kinds 0x%x of the catalogue for %s/%s, queue %u, provider quota %u", (unsigned)B.kinds,
              mc_target_name(target), mc_profile_name(profile), FB_QUEUE_MAX, FB_PROVIDER_QUOTA);
}

void p3mod_facts_disarm(void)
{
    memset(&B, 0, sizeof B);
}

/* ---- capture ---- */

static void stopAll(const char *why)
{
    B.stopped = 1;
    B.st.stops++;
    p3mod_log("F STOP %s: queue %u of %u, %u facts discarded unpublished; every subscriber stopped, the game continues (fail closed)", why,
              B.nq, FB_QUEUE_MAX, B.nq);
    B.st.dropped += B.nq;
    B.nq = 0;
}

static void capture(uint32_t kind, unsigned n, const int32_t *v, uint32_t present)
{
    FbFact *f;

    if (!B.armed || B.stopped) return;
    if (kind >= P3M_FACT_KIND_MAX || !kKindNames[kind]) { B.st.refused++; return; }
    if (!(B.kinds & (1u << kind))) { B.st.unavailable++; return; }
    if (B.delivering) {
        B.st.nested++;
        diag("F nested raise during a delivery: %s queued for the next batch (never delivered inside this one)", kKindNames[kind]);
    }
    if (B.nq >= FB_QUEUE_MAX) { stopAll("OVERFLOW"); return; }
    f = &B.q[B.nq++];
    memset(f, 0, sizeof *f);
    f->kind = kind;
    f->run = B.run;
    f->battle = B.inBattle ? g_p3mod_epoch.battle : 0;
    f->tick = B.tick;
    for (unsigned i = 0; i < n && i < FB_VALUES; i++) f->v[i] = v[i];
    f->present = present & ((1u << (n < FB_VALUES ? n : FB_VALUES)) - 1u);
    B.st.captured++;
}

static void capture2(uint32_t kind, int32_t a, int32_t b, unsigned n)
{
    int32_t v[2] = {a, b};
    capture(kind, n, v, 3u);
}

/* ---- publication: one pump per (tick, domain), never nested ---- */

static void deliver(const FbFact *f, uint64_t seq)
{
    P3MValue v[5 + FB_VALUES];
    uint32_t n = 0;
    char text[300];
    size_t used;
    const P3MProviderV0 *p = g_p3mod.provider;

    v[n++] = (P3MValue){P3M_T_U32, P3M_FACTV_KIND, f->kind};
    v[n++] = (P3MValue){P3M_T_S64, P3M_FACTV_SEQ, (int64_t)seq};
    v[n++] = (P3MValue){P3M_T_S64, P3M_FACTV_TICK, (int64_t)f->tick};
    v[n++] = (P3MValue){P3M_T_U32, P3M_FACTV_RUN, f->run};
    v[n++] = (P3MValue){P3M_T_U32, P3M_FACTV_BATTLE, f->battle};
    for (unsigned i = 0; i < FB_VALUES; i++)
        if (f->present & (1u << i)) v[n++] = (P3MValue){P3M_T_S32, P3M_FACTV_A + i, f->v[i]};
    /* subscriber 0: the trace. The line has no presentation time (no flip): it is the transcript the proof compares across targets */
    if (!B.subStopped[SUB_TRACE]) {
        used = (size_t)snprintf(text, sizeof text, "E %llu r=%u t=%llu b=%u %s", (unsigned long long)seq, (unsigned)f->run,
                                (unsigned long long)f->tick, (unsigned)f->battle, kKindNames[f->kind]);
        for (unsigned i = 0; i < FB_VALUES && used < sizeof text - 20; i++)
            if (f->present & (1u << i)) used += (size_t)snprintf(text + used, sizeof text - used, " %c=%d", 'a' + i, (int)f->v[i]);
        p3mod_log("%s", text);
    }
    /* subscriber 1: the package's provider (the test observer of B2a), a const copy valid for the call */
    if (!B.subStopped[SUB_PROVIDER] && p && p->event && (g_p3mod.observes & P3M_EV_BIT(P3M_EV_FACT))) {
        P3MEpoch e = g_p3mod_epoch;
        p->event(g_p3mod.state, P3M_EV_FACT, &e, v, n);
        /* the DELIVERY witness (as p3mod_emit's `ret ev`): written after the provider's callback returned; the `E` line above is the
         * trace subscriber's publication, never a provider delivery (docs/p3/MODPROOF.md "deliveries") */
        if (g_p3mod_trace || (g_p3mod_on & P3M_ON_TRACE))
            p3mod_log("ret ev fact.%s b=%u n=%llu", kKindNames[f->kind], (unsigned)f->battle, (unsigned long long)seq);
    }
#ifdef P3MOD_TEST_PROVIDERS
    if (!B.subStopped[SUB_TEST] && gTestObserver) gTestObserver(v, n);
#endif
}

static int pump(int domain)
{
    static const char *const kDomain[4] = {"?", "tick", "title", "load"};

    if (!B.armed) return -1;
    if (domain < 1 || domain > 3) {
        B.st.refused++;
        diag("F refused BAD_BARRIER domain=%d", domain);
        return -1;
    }
    if (B.delivering) {
        B.st.nestedPumps++;
        diag("F refused NESTED_PUMP: a %s barrier while the batch of tick %llu is being delivered (one pump, never nested)", kDomain[domain],
             (unsigned long long)B.tick);
        return -1;
    }
    if (B.pumped[domain] && B.lastPump[domain] == B.tick) {
        B.st.duplicatePumps++;
        diag("F refused DUPLICATE_PUMP: a second %s barrier in tick %llu", kDomain[domain], (unsigned long long)B.tick);
        return -1;
    }
    B.pumped[domain] = 1;
    B.lastPump[domain] = B.tick;
    if (!B.stopped && B.nq) {
        /* seal the queue: the batch is what was captured before this barrier, in capture order */
        memcpy(B.batch, B.q, B.nq * sizeof B.q[0]);
        B.nbatch = B.nq;
        B.nq = 0;
        for (unsigned s = SUB_PROVIDER; s < SUB_COUNT; s++)
            if (!B.subStopped[s] && B.nbatch > B.quota[s]) {
                B.subStopped[s] = 1;
                B.st.subscriberStops++;
                p3mod_log("F STOP SUBSCRIBER %s OVERFLOW: a batch of %u facts over its quota %u; it gets nothing more (never a partial batch), "
                          "the other subscribers and the game continue", s == SUB_PROVIDER ? (g_p3mod.id[0] ? g_p3mod.id : "provider") : "test",
                          B.nbatch, B.quota[s]);
            }
        B.delivering = 1;
        for (unsigned i = 0; i < B.nbatch; i++) {
            B.st.published++;
            deliver(&B.batch[i], ++B.seq);
        }
        B.delivering = 0;
        B.nbatch = 0;
    }
    if (domain == P3M_BARRIER_TICK) B.tick++;
    return 0;
}

static void dropRoots(void)
{
    memset(B.root, 0, sizeof B.root);
}

/* ---- the field pair: enter / exit of the field the player controls (the raw teardown is field.teardown) ---- */

static void fieldExit(int how)
{
    int32_t v[3] = {B.field.major, B.field.minor, how};

    B.field.open = 0;
    capture(P3M_FACT_FIELD_EXIT, 3, v, 7u);
}

static void fieldEnter(int32_t major, int32_t minor)
{
    if (B.field.open && B.field.major == major && B.field.minor == minor) {
        B.st.fieldRecontrol++;              /* control regained in the field already entered: not a new enter */
        return;
    }
    if (B.field.open) fieldExit(2);         /* another field took control without the teardown of this one */
    B.field.open = 1;
    B.field.major = major;
    B.field.minor = minor;
    capture2(P3M_FACT_FIELD_ENTER, major, minor, 2);
}

static void fieldTeardown(int32_t major, int32_t minor)
{
    capture2(P3M_FACT_FIELD_TEARDOWN, major, minor, 2);
    if (B.field.open && B.field.major == major && B.field.minor == minor) fieldExit(1);
}

static void boundary(int domain)
{
    /* the title / load boundary is a named barrier: the old epoch's facts publish first, then the epoch changes. An entered field is
     * left at the boundary: its field.exit (c = 3) is captured first, so it publishes in the OLD epoch (a pair never spans epochs) */
    if (B.armed && B.field.open && !B.delivering && !(B.pumped[domain] && B.lastPump[domain] == B.tick)) fieldExit(3);
    if (pump(domain) != 0) return;          /* refused (nested, duplicate): the epoch does not change either */
    B.field.open = 0;
    B.run++;
    B.seq = 0;
    B.terminal = 0;
    dropRoots();
    capture2(P3M_FACT_EPOCH_BEGIN, domain, 0, 1);
}

void p3m_barrier(int domain)
{
    p3mod_reach(56, domain);
    if (domain == P3M_BARRIER_TITLE || domain == P3M_BARRIER_LOAD) boundary(domain);
    else pump(domain);
}

/* ---- the fact sites (config/modapi/sites.tsv facts.*) ---- */

static int factSite(int site, int a, int b)
{
    switch (site) {
    case P3M_FACT_SITE_DAY: capture2(P3M_FACT_CALENDAR_DAY, a, b, 2); return 0;
    case P3M_FACT_SITE_FIELD_ENTER: fieldEnter(a, b); return 0;
    case P3M_FACT_SITE_FIELD_EXIT: fieldTeardown(a, b); return 0;
    default:
        B.st.refused++;
        diag("F refused UNKNOWN_SITE site=%d (a fact site the broker does not know: never queued)", site);
        return 2;
    }
}

void p3m_fact(int site, int a, int b, int c, int d)
{
    (void)c;
    (void)d;
    p3mod_reach(57, site);
    if (!B.armed) return;
    factSite(site, a, b);
}

/* P3MHostV0.raise_fact: test fixtures only (abi0.h). Queued like any capture: inside a delivery it goes to the next batch. */
int32_t p3mod_facts_raise(uint32_t site, int32_t a)
{
    const P3MProviderV0 *p = g_p3mod.provider;

    if (!p || !(p->flags & P3M_PROVIDER_FIXTURE)) return 1;
    if (!B.armed || B.stopped) return 3;
    if (site == P3M_FACT_FIXTURE_ECHO) {
        capture2(P3M_FACT_FIXTURE_ECHO, a, 0, 1);
        return 0;
    }
    if (site > 0x7fffffffu) site = 0x7fffffffu;
    return factSite((int)site, a, 0);
}

/* ---- the battle: the action ledger (MODAPI.md "Action over"; the root rules of tools/p3/modapi_e0a_check.py) ---- */

static int openOf(int id, int interrupt)
{
    for (int i = (int)FB_ROOTS - 1; i >= 0; i--)
        if ((B.root[i].state == 1 || B.root[i].state == 2) && B.root[i].id == id && (interrupt < 0 || B.root[i].interrupt == interrupt)) return i;
    return -1;
}

static int closedOf(int id)
{
    for (int i = 0; i < (int)FB_ROOTS; i++)
        if (B.root[i].state == 3 && B.root[i].id == id) return i;
    return -1;
}

static int topOpen(void)
{
    /* the innermost open root: the most recently reserved one still open (roots take the lowest free slot: the serial orders them) */
    int best = -1;
    for (int i = 0; i < (int)FB_ROOTS; i++)
        if ((B.root[i].state == 1 || B.root[i].state == 2) && (best < 0 || B.root[i].order > B.root[best].order)) best = i;
    return best;
}

static void settle(FbRoot *r, int outcome, int finalState)
{
    int32_t v[8] = {r->turn, r->interrupt, outcome, r->how, finalState, r->applied, r->hp, r->sp};
    uint32_t present = 0xffu;

    if (outcome != 1) present &= ~(1u << 4);       /* no final state: the action never settled */
    capture(P3M_FACT_ACTION_SETTLED, 8, v, present);
    memset(r, 0, sizeof *r);
}

void p3mod_facts_battle_begin(int hasStartInfo)
{
    if (!B.armed) return;
    dropRoots();
    B.terminal = 0;
    B.inBattle = 1;
    capture2(P3M_FACT_BATTLE_BEGIN, hasStartInfo != 0, 0, 1);
}

void p3mod_facts_battle_end(int endMode)
{
    int unsettled = 0;

    if (!B.armed) return;
    /* pre-teardown after the final flush: every root closes exactly once; a reservation never committed is cancelled (private) */
    for (int i = 0; i < (int)FB_ROOTS; i++) {
        FbRoot *r = &B.root[i];
        if (r->state == 1) { memset(r, 0, sizeof *r); B.st.cancelled++; continue; }
        if (r->state == 2) { r->how = 5; unsettled++; settle(r, 3, 0); continue; }
        if (r->state == 3) { unsettled++; settle(r, B.terminal ? 2 : 3, 0); }
    }
    capture2(P3M_FACT_BATTLE_END, endMode, unsettled, 2);
    B.inBattle = 0;
}

/* the E0a trace sites (p3mod_trace.c p3m_trace), seen by the broker when it is armed */
void p3mod_facts_trace(int kind, int a, int b, int c, int d)
{
    int i;

    (void)d;
    if (!B.armed || !B.inBattle) return;
    switch (kind) {
    case 1:     /* adm.reserve: a = 1 queued (interrupt) head / 0 regular, b = action id: reserved before the synchronous init */
        if (closedOf(b) >= 0) {
            B.st.refused++;
            diag("F action %d admitted again before its previous root settled (action over violated)", b);
        }
        for (i = 0; i < (int)FB_ROOTS && B.root[i].state; i++) {}
        if (i == (int)FB_ROOTS) { B.st.refused++; diag("F refused ROOTS_FULL action %d", b); return; }
        memset(&B.root[i], 0, sizeof B.root[i]);
        B.root[i].state = 1;
        B.root[i].id = b;
        B.root[i].interrupt = a == 1;
        B.root[i].order = ++B.reserveSerial;
        return;
    case 2:     /* adm.commit: a = interrupt, b = action id, c = the turn number: the admission is published */
        i = topOpen();
        if (i < 0 || B.root[i].id != b || B.root[i].interrupt != (a == 1) || B.root[i].state != 1) {
            B.st.refused++;
            diag("F commit of action %d matches no open reservation", b);
            return;
        }
        B.root[i].state = 2;
        B.root[i].turn = c;
        capture2(P3M_FACT_TURN_STARTED, c, a == 1, 2);
        return;
    case 5:     /* finish: a = action id, b = queued-turn flag */
    case 6:     /* finish.int: an interrupt closes, or an extra turn keeps the head */
        i = openOf(a, b == 1);
        if (i < 0 || B.root[i].state != 2) return;      /* a startup rotation (no root), or a reservation not committed */
        B.root[i].state = 3;
        B.root[i].how = kind == 5 ? 1 : b == 1 ? 2 : 3;
        return;
    case 7:     /* terminal: the battle is decided at the end of action a */
        B.terminal = 1;
        i = openOf(a, -1);
        if (i >= 0 && B.root[i].state == 2) {
            B.root[i].state = 3;
            B.root[i].how = 4;
        }
        return;
    case 3:     /* state: action a changes to state b. STANDBY / DEAD / EXIT after its finish = settled: the action is over */
        if (b == 1 || b == 33 || b == 34) {
            i = closedOf(a);
            if (i >= 0) settle(&B.root[i], 1, b);
        }
        return;
    case 11:    /* pkt.apply: a result packet of source action a is applied (c HP delta, d SP delta) */
        i = openOf(a, -1);
        if (i < 0) i = closedOf(a);
        if (i >= 0) {
            B.root[i].applied++;
            B.root[i].hp += c;
            B.root[i].sp += d;
        }
        return;
    case 26:    /* own.main: the main battle state a; b = 1 its init runs (a phase change) */
        if (b == 1) capture2(P3M_FACT_BATTLE_PHASE, a, 0, 1);
        return;
    default:
        return;
    }
}

/* the summary at exit (when armed): counters only, never a witness */
void p3mod_facts_summary(void)
{
    if (!B.armed && !B.st.captured) return;
    p3mod_log("F summary: run %u, tick %llu, published %llu, captured %llu, unavailable %llu, refused %llu, nested %llu, "
              "nested pumps %llu, duplicate pumps %llu, cancelled %llu, discarded %llu, subscriber stops %llu, stops %llu, field recontrol %llu",
              (unsigned)B.run,
              (unsigned long long)B.tick, (unsigned long long)B.st.published, (unsigned long long)B.st.captured, (unsigned long long)B.st.unavailable,
              (unsigned long long)B.st.refused, (unsigned long long)B.st.nested, (unsigned long long)B.st.nestedPumps,
              (unsigned long long)B.st.duplicatePumps, (unsigned long long)B.st.cancelled, (unsigned long long)B.st.dropped,
              (unsigned long long)B.st.subscriberStops, (unsigned long long)B.st.stops, (unsigned long long)B.st.fieldRecontrol);
}
