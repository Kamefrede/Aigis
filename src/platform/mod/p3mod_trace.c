/* Orpheus mod API, E0a: the battle trace (docs/p3/MODAPI.md "The E0a trace", REVIEW X08/X09/X14/X25).
 *
 * The trace sites of config/modapi/sites.tsv call p3m_trace(kind, a, b, c, d) when a package observes `trace` (p3m_on(4)), and
 * the consumer-identity sites (p3m_on(8): on with `trace` or `rand`) mark the owner scopes and the draw sites. This file turns those
 * scalars into ordered out-of-band lines of the mod log (P4PC_MODS_LOG, else stderr): never game state, never the screen, never a
 * save. It only observes: nothing here can change what the game does, and it draws no random number.
 *
 * Two kinds are aggregated here so that the log stays small:
 *   - the polls of btlOrderUpdate whose head cannot be admitted (a busy queued interrupt, a head that is not STANDBY, a NULL
 *     head, or a poll the stall fixture held) become one `stall` line when the streak ends;
 *   - the raw draws of the four-word effect generator (effMiscRand) are counted: shared-state draws inside datCalcRand are the
 *     battle formula's own (`raw=` on its `rand` line), shared-state draws outside it are the other consumers (particles,
 *     camera, ...: `amb=` on the next line), and draws of private generator states are `priv=`.
 *
 * RNG consumer identity (docs/p3/MODAPI.md "RNG consumer identity"): every datCalcRand call of the game is rewritten by the
 * mirror pass (tools/p3/modapi_sites.py, config/modapi/rand_sites.tsv) to pass its SITE (table row * 256 + ordinal) and the row's
 * PURPOSE through p3m_rand_site() just before the call. The OWNER is the innermost scope that runs: an action's update or state
 * init, a packet's update, a step of the main battle state, else the phase of the battle task, else "outside the battle task".
 * The `rand` line carries both; a draw whose site was not marked has site=0, which the checker refuses (an unknown draw site).
 * The checker is tools/p3/modapi_e0a_check.py. */
#include <stdint.h>
#include <stdio.h>
#include "p3mod_host.h"
#include "p3mod/site_bridge.h"
#include "p4pc/platform.h"

enum {
    TK_ADM_RESERVE = 1, TK_ADM_COMMIT = 2, TK_STATE = 3, TK_END_COUNT = 4, TK_FINISH = 5, TK_FINISH_INT = 6, TK_TERMINAL = 7,
    TK_RESULTS = 8, TK_HIT = 9, TK_PKT_CREATE = 10, TK_PKT_APPLY = 11, TK_PKT_STATE_CREATE = 12, TK_PKT_STATE_APPLY = 13,
    TK_STALL = 16, TK_PKT_DROP = 18, TK_RAND_ENTER = 20, TK_RAND = 21, TK_RAW = 22, TK_PHASE = 24, TK_PKT_ENTER = 25,
    TK_MAIN = 26, TK_PKT_LEAVE = 27, TK_PKT_REG = 28, TK_CALLER = 30, TK_CALLER_RESUME = 31,
    TK_SCRIPT_BATTLE = 32, TK_UPD_ENTER = 40, TK_UPD_LEAVE = 41, TK_INIT_LEAVE = 42
};

static const char *kindName(int kind)
{
    switch (kind) {
    case TK_ADM_RESERVE: return "adm.reserve";
    case TK_ADM_COMMIT: return "adm.commit";
    case TK_STATE: return "state";
    case TK_END_COUNT: return "end.count";
    case TK_FINISH: return "finish";
    case TK_FINISH_INT: return "finish.int";
    case TK_TERMINAL: return "terminal";
    case TK_RESULTS: return "results";
    case TK_HIT: return "hit";
    case TK_PKT_CREATE: return "pkt.create";
    case TK_PKT_APPLY: return "pkt.apply";
    case TK_PKT_STATE_CREATE: return "pkt.state.create";
    case TK_PKT_STATE_APPLY: return "pkt.state.apply";
    case TK_PKT_DROP: return "pkt.drop";
    case TK_CALLER: return "caller";
    case TK_CALLER_RESUME: return "caller.resume";
    case TK_SCRIPT_BATTLE: return "script.battle";
    default: return "?";
    }
}

static unsigned gAmbient, gPrivate, gInside, gRandDepth;
static int gStallBranch = -1, gStallId, gStallState;
static unsigned gStallPolls, gStallHeld, gStallFlip;
static int gResumeLogged;
/* reach counters: how often each site ran, logged or not (`p3mod: reach` lines at battle begin/end and at exit), so that a site
 * that is placed but never executed is visible (tools/p3/modapi_e0a_check.py --coverage). Index kind*32 + variant. */
#define REACH_VARIANTS 32u
#define REACH_MAX (64u * REACH_VARIANTS)
static uint32_t gReach[REACH_MAX];
/* the draw sites that ran (`p3mod: rreach` lines): a small open-addressed table site -> count */
#define RREACH_MAX 1024u
static struct { int32_t site; uint32_t n; } gRReach[RREACH_MAX];

void p3mod_reach(int kind, int variant)
{
    unsigned i = (unsigned)kind * REACH_VARIANTS + ((unsigned)variant & (REACH_VARIANTS - 1u));

    if (i < REACH_MAX) gReach[i]++;
}

static void rreach(int site)
{
    unsigned h = ((unsigned)site * 2654435761u) & (RREACH_MAX - 1u);

    for (unsigned probe = 0; probe < RREACH_MAX; probe++, h = (h + 1u) & (RREACH_MAX - 1u)) {
        if (gRReach[h].site == site) { gRReach[h].n++; return; }
        if (gRReach[h].n == 0) { gRReach[h].site = site; gRReach[h].n = 1; return; }
    }
}

/* the counters in lines of at most ~400 characters (p3mod_log bounds a line); the counters are cumulative, so the checker keeps
 * the largest value of each key it sees */
void p3mod_reach_log(const char *when)
{
    char text[440];
    size_t n = 0;

    text[0] = '\0';
    for (unsigned i = 0; i < REACH_MAX; i++) {
        if (!gReach[i]) continue;
        n += (size_t)snprintf(text + n, sizeof text - n, " %u.%u=%u", i / REACH_VARIANTS, i % REACH_VARIANTS, (unsigned)gReach[i]);
        if (n > 380) { p3mod_log("reach %s%s", when, text); n = 0; text[0] = '\0'; }
    }
    if (n) p3mod_log("reach %s%s", when, text);
    n = 0;
    text[0] = '\0';
    for (unsigned i = 0; i < RREACH_MAX; i++) {
        if (!gRReach[i].n) continue;
        n += (size_t)snprintf(text + n, sizeof text - n, " %d=%u", (int)gRReach[i].site, (unsigned)gRReach[i].n);
        if (n > 380) { p3mod_log("rreach %s%s", when, text); n = 0; text[0] = '\0'; }
    }
    if (n) p3mod_log("rreach %s%s", when, text);
}

/* the scope stack: the logical owners that run, innermost last. An action's update or state init (a state init can run inside
 * another action's update: a child), or a packet's update. */
#define SCOPE_MAX 12
static struct { int kind, id; } gScope[SCOPE_MAX];
static unsigned gScopeDepth, gScopeLost;
static int gPhase;                  /* the battle task phase that runs (1..14; 0 = not inside the battle task's chain) */
static int gMainState = -1, gMainStep;
static uint32_t gDraws;             /* the battle draw ordinal */
static int gRandSite, gRandPurpose;

static void scopePush(int kind, int id)
{
    if (gScopeDepth < SCOPE_MAX) {
        gScope[gScopeDepth].kind = kind;
        gScope[gScopeDepth].id = id;
    } else {
        gScopeLost++;
    }
    gScopeDepth++;
}

static void scopePop(int kind, int id)
{
    if (gScopeDepth == 0) {
        gScopeLost++;
        return;
    }
    gScopeDepth--;
    if (gScopeDepth < SCOPE_MAX && (gScope[gScopeDepth].kind != kind || gScope[gScopeDepth].id != id)) gScopeLost++;
}

/* the innermost action (who) and the action below it (up: the parent of a child init), 0 when none; -1 when the stack overflowed */
static void actors(int *who, int *up)
{
    *who = 0;
    *up = 0;
    if (gScopeDepth > SCOPE_MAX || gScopeLost) {
        *who = -1;
        return;
    }
    for (unsigned i = gScopeDepth; i-- > 0;) {
        if (gScope[i].kind != P3M_OWN_ACTION) continue;
        if (!*who) *who = gScope[i].id;
        else { *up = gScope[i].id; return; }
    }
}

static int innermostPacket(void)
{
    for (unsigned i = gScopeDepth < SCOPE_MAX ? gScopeDepth : SCOPE_MAX; i-- > 0;)
        if (gScope[i].kind == P3M_OWN_PACKET) return gScope[i].id;
    return 0;
}

static void owner(int *kind, int *id)
{
    if (gScopeDepth > 0 && gScopeDepth <= SCOPE_MAX) {
        *kind = gScope[gScopeDepth - 1].kind;
        *id = gScope[gScopeDepth - 1].id;
    } else if (gPhase == 3 && gMainState >= 0) {
        *kind = P3M_OWN_MAIN;
        *id = gMainState * 2 + gMainStep;
    } else if (gPhase > 0) {
        *kind = P3M_OWN_PHASE;
        *id = gPhase;
    } else {
        *kind = P3M_OWN_OUTSIDE;
        *id = 0;
    }
}

static void stallFlush(void)
{
    if (gStallBranch >= 0)
        p3mod_log("T f=%u stall branch=%d id=%d st=%d polls=%u from=%u held=%u", (unsigned)p4pc_flip_count(), gStallBranch, gStallId,
                  gStallState, gStallPolls, gStallFlip, gStallHeld);
    gStallBranch = -1;
    gStallPolls = 0;
    gStallHeld = 0;
}

static void stallPoll(int branch, int id, int state, int held)
{
    if (!(gStallBranch == branch && gStallId == id && gStallState == state)) {
        stallFlush();
        gStallBranch = branch;
        gStallId = id;
        gStallState = state;
        gStallFlip = (unsigned)p4pc_flip_count();
    }
    gStallPolls++;
    if (held) gStallHeld++;
}

void p3mod_trace_held(int branch, int actionId, int state)
{
    if (g_p3mod_tracelog) stallPoll(branch, actionId, state, 1);
}

static void line(int kind, int a, int b, int c, int d)
{
    p3mod_log("T f=%u b=%u %s %d %d %d %d amb=%u priv=%u", (unsigned)p4pc_flip_count(), (unsigned)g_p3mod_epoch.battle, kindName(kind), a, b, c, d,
              gAmbient, gPrivate);
    gAmbient = 0;
    gPrivate = 0;
}

/* the draw site of the next datCalcRand call (the mirror passes it inside the call's argument, after the bound was evaluated) */
unsigned p3m_rand_site(int site, int purpose, unsigned max)
{
    gRandSite = site;
    gRandPurpose = purpose;
    rreach(site);
    return max;
}

static void drawn(int max, int value, int prev)
{
    int who, up, okind, oid, site = gRandSite, purpose = gRandPurpose;

    gRandSite = 0;
    gRandPurpose = 0;
    if (g_p3mod_epoch.battle) gDraws++;
    actors(&who, &up);
    owner(&okind, &oid);
    if (g_p3mod_tracelog) {
        p3mod_log("T f=%u b=%u rand %d %d %d raw=%u amb=%u priv=%u who=%d up=%d site=%d p=%d own=%d:%d ph=%d pkt=%d n=%u", (unsigned)p4pc_flip_count(),
                  (unsigned)g_p3mod_epoch.battle, max, value, prev, gInside, gAmbient, gPrivate, who, up, site, purpose, okind, oid, gPhase,
                  innermostPacket(), (unsigned)(g_p3mod_epoch.battle ? gDraws : 0));
        gAmbient = 0;
        gPrivate = 0;
    }
    if (g_p3mod.observes & P3M_EV_BIT(P3M_EV_RAND)) {
        P3MValue v[8] = {{P3M_T_S32, P3M_RAND_SITE, site}, {P3M_T_S32, P3M_RAND_PURPOSE, purpose}, {P3M_T_S32, P3M_RAND_OWNER_KIND, okind},
                         {P3M_T_S32, P3M_RAND_OWNER_ID, oid}, {P3M_T_S32, P3M_RAND_PHASE, gPhase}, {P3M_T_U32, P3M_RAND_MAX, (uint32_t)max},
                         {P3M_T_U32, P3M_RAND_VALUE, (uint32_t)value}, {P3M_T_U32, P3M_RAND_ORDINAL, g_p3mod_epoch.battle ? gDraws : 0}};
        p3mod_emit(P3M_EV_RAND, v, 8);
    }
}

void p3m_trace(int kind, int a, int b, int c, int d)
{
    int trace = g_p3mod_tracelog;      /* the lines; the sites also run for the fact broker (p3mod_broker.c) without them */

    if (g_p3mod_on & P3M_ON_FACTS) p3mod_facts_trace(kind, a, b, c, d);

    /* the variant tells the sites of one kind apart: the branch (1 adm.reserve, 16 stall, 30/31 caller), the state path (3), the init
     * path (42), the phase (24), init/update (26) */
    p3mod_reach(kind, kind == 3 ? d : kind == 42 ? b : kind == 26 ? b : kind == 24 ? a : (kind == 1 || kind == 16 || kind == 30 || kind == 31) ? a : 0);
    switch (kind) {
    case TK_RAW:
        if (!a) gPrivate++;
        else if (gRandDepth) gInside++;
        else gAmbient++;
        return;
    case TK_RAND_ENTER:
        gRandDepth++;
        gInside = 0;
        return;
    case TK_RAND:
        if (gRandDepth) gRandDepth--;
        drawn(a, b, c);
        return;
    case TK_PHASE:
        gPhase = a;
        gMainState = -1;
        return;
    case TK_MAIN:
        gMainState = a;
        gMainStep = b;
        return;
    case TK_PKT_ENTER:
        scopePush(P3M_OWN_PACKET, a);
        return;
    case TK_PKT_LEAVE:
        /* the packet may be freed by its update: the site reads nothing of it, the innermost packet scope is popped */
        scopePop(P3M_OWN_PACKET, gScopeDepth > 0 && gScopeDepth <= SCOPE_MAX ? gScope[gScopeDepth - 1].id : 0);
        return;
    case TK_PKT_REG:
        /* a packet is registered: its uid and who registered it (the action, the packet, the main state or the phase), so that the
         * draws of its update can be given to the root that made it */
        if (trace) {
            int who, up, okind, oid;

            actors(&who, &up);
            owner(&okind, &oid);
            p3mod_log("T f=%u b=%u pkt.reg %d %d %d who=%d own=%d:%d ph=%d pkt=%d", (unsigned)p4pc_flip_count(), (unsigned)g_p3mod_epoch.battle, a, b, c,
                      who, okind, oid, gPhase, innermostPacket());
        }
        return;
    case TK_STALL:
        if (!trace) return;
        /* a: 0 regular head, 1 queued head, 2 NULL regular head; b: action id; c: 1 when the head cannot be admitted; d: its state */
        if (!c) stallFlush();
        else stallPoll(a, b, d, 0);
        return;
    case TK_CALLER_RESUME:
        /* adminiSeqCheckBtl is polled every frame of a sequencer battle (b: 1 when the battle task is gone): every poll is reached
         * (counted), the first true poll per battle number is logged */
        if (a == 2) {
            if (!b || gResumeLogged == (int)g_p3mod_battles) return;
            gResumeLogged = (int)g_p3mod_battles;
        }
        break;
    case TK_UPD_ENTER:
        scopePush(P3M_OWN_ACTION, a);
        return;
    case TK_UPD_LEAVE:
    case TK_INIT_LEAVE:
        scopePop(P3M_OWN_ACTION, a);
        return;
    case TK_STATE:
        if (trace) line(kind, a, b, c, d);
        scopePush(P3M_OWN_ACTION, a);     /* the init that follows runs as this action */
        return;
    case TK_ADM_RESERVE:
        if (trace) stallFlush();
        break;
    default:
        break;
    }
    if (trace) line(kind, a, b, c, d);
}

/* battle begin: the draw ordinal restarts (p3mod_bridge.c) */
void p3mod_trace_battle(void)
{
    gDraws = 0;
}
