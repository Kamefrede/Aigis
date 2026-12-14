/* Orpheus mod API: the linked provider registry (docs/p3/MODAPI.md "Providers").
 *
 * Every provider a package can name is compiled in and listed here, reviewed with the code. There is no loader:
 * P3MOD_LINKED_PROVIDERS_ONLY (include/p3mod/policy.h). A package selects one provider by id and which of its decisions
 * it owns; nothing else about a provider can be changed from outside the executable. */
#include <string.h>
#include "p3mod_host.h"

/* ---- orpheus.noop: owns what it is given and always DEFERs; observes the events (and the published facts) and does nothing (proof B) ---- */

static int32_t noopDamage(void *state, const P3MDamageCtx *ctx, P3MDamageOut *out)
{
    (void)state; (void)ctx; (void)out;
    return P3M_DEFER;
}

static void noopEvent(void *state, uint32_t event, const P3MEpoch *epoch, const P3MValue *values, uint32_t count)
{
    (void)state; (void)event; (void)epoch; (void)values; (void)count;
}

static const P3MProviderV0 kNoop = {
    sizeof(P3MProviderV0), P3M_ABI_MAJOR, P3M_ABI_MINOR, 0,
    "orpheus.noop", 1, 0,
    P3M_DEC_BIT(P3M_DEC_DAMAGE_BEFORE_CLAMP),
    P3M_EV_BIT(P3M_EV_BATTLE_BEGIN) | P3M_EV_BIT(P3M_EV_BATTLE_END) | P3M_EV_BIT(P3M_DIAG_TRACE_BIT) | P3M_EV_BIT(P3M_EV_RAND) |
        P3M_EV_BIT(P3M_EV_FACT),
    NULL, noopDamage, noopEvent, 0, NULL, NULL};

/* ---- orpheus.demo-damage: one small visible deterministic change (proof C) ----
 * The real hit of a party member on an enemy (purpose RESOLVE, HP channel) does twice the formula damage, before the
 * game's cap, floor and spread (which still apply). Every other use of the formula (AI estimates, previews, enemy hits,
 * SP, healing, fixed damage) DEFERs. No random number is drawn or skipped: the spread draw happens after the stage. */

static const P3MSettingV0 kDemoSettings[] = {
    {sizeof(P3MSettingV0), 1, "orpheus.demo-damage.double", "Demo: double damage", "Party hits on shadows do twice the damage.", 1},
};

static const P3MHostV0 *gDemoHost;

static int32_t demoInit(const P3MHostV0 *host, void **state)
{
    if (!host || host->size < sizeof(P3MHostV0) || host->abi_major != P3M_ABI_MAJOR) return -1;
    gDemoHost = host;
    *state = NULL;
    return 0;
}

static int32_t demoDamage(void *state, const P3MDamageCtx *ctx, P3MDamageOut *out)
{
    (void)state;
    if (ctx->size < sizeof(P3MDamageCtx) || out->size < sizeof(P3MDamageOut)) return P3M_ERROR;
    if (!gDemoHost->setting(0)) return P3M_DEFER;
    if (ctx->purpose != P3M_PURPOSE_RESOLVE || ctx->channel != 1 || ctx->source_enemy || !ctx->target_enemy || ctx->work <= 0)
        return P3M_DEFER;
    out->work = ctx->work > 500000 ? 1000000 : ctx->work * 2;
    return P3M_ACCEPT;
}

static const P3MProviderV0 kDemo = {
    sizeof(P3MProviderV0), P3M_ABI_MAJOR, P3M_ABI_MINOR, 0,
    "orpheus.demo-damage", 1, 0,
    P3M_DEC_BIT(P3M_DEC_DAMAGE_BEFORE_CLAMP),
    P3M_EV_BIT(2),     /* it can run with the E0a trace on (out of band), to compare its trace with proof B's */
    demoInit, demoDamage, NULL, 1, kDemoSettings, NULL};

/* ---- orpheus.fixture-stall: TEST FIXTURE ONLY (docs/p3/MODAPI.md "Fixtures", MODAPI-PROOF.md "Stalled order head") ----
 * It owns fixture.order_hold and holds the order's head, exactly as a busy head is held, for FIXTURE_HOLD_POLLS polls: every queued
 * (interrupt) head and every third regular head of a battle. The head's own state is not touched: the fixture only makes the
 * game's busy-head branch reachable (btlOrderUpdate returns with READY still set), so the trace of a stalled order can be checked
 * (no missing or duplicate root, the held head is the one admitted next). No random number is drawn; it changes timing only. */
#define FIXTURE_HOLD_POLLS 24
static struct { uint32_t battle; int branch, id, released; uint32_t heads, holds; } gFix = {0, -1, 0, 0, 0, 0};

static int32_t fixtureHold(void *state, const P3MOrderHoldCtx *ctx)
{
    (void)state;
    if (ctx->size < sizeof(P3MOrderHoldCtx)) return P3M_ERROR;
    if (gFix.battle != ctx->epoch.battle) {
        gFix.battle = ctx->epoch.battle;
        gFix.branch = -1;
        gFix.heads = 0;
    }
    if (gFix.released || gFix.branch != (int)ctx->branch || gFix.id != (int)ctx->action_id) {
        /* a new head (or the same action admitted again: an extra turn) */
        gFix.branch = (int)ctx->branch;
        gFix.id = (int)ctx->action_id;
        gFix.released = 0;
        gFix.holds = 0;
        gFix.heads++;
    }
    if ((ctx->branch == 1 || gFix.heads % 3 == 0) && gFix.holds < FIXTURE_HOLD_POLLS) {
        gFix.holds++;
        return P3M_ACCEPT;
    }
    gFix.released = 1;
    return P3M_DEFER;
}

static const P3MProviderV0 kFixtureStall = {
    sizeof(P3MProviderV0), P3M_ABI_MAJOR, P3M_ABI_MINOR, P3M_PROVIDER_FIXTURE,
    "orpheus.fixture-stall", 1, 0,
    P3M_DEC_BIT(P3M_DEC_FIXTURE_ORDER_HOLD),
    P3M_EV_BIT(P3M_EV_BATTLE_BEGIN) | P3M_EV_BIT(P3M_EV_BATTLE_END) | P3M_EV_BIT(P3M_DIAG_TRACE_BIT) | P3M_EV_BIT(P3M_EV_RAND),
    NULL, NULL, noopEvent, 0, NULL, fixtureHold};

/* ---- orpheus.fixture-facts: TEST FIXTURE ONLY (docs/p3/MODAPI.md "The fact broker", the negative tests of a game run) ----
 * It observes the published facts and, through the host's raise_fact (ABI 0.3, fixtures only), raises in the middle of a delivery:
 *   - at the first delivered battle.begin: a fact at an unknown site (refused UNKNOWN_SITE, never queued) and one fixture.echo (a nested
 *     raise: queued for the NEXT batch, never delivered inside this one);
 *   - at the first delivered battle.end: FIXTURE_FLOOD echoes, more than the broker's queue holds: the broker stops (fail closed: every
 *     subscriber stopped, the pending facts discarded), the game goes on exactly as without it.
 * It changes nothing in the game (it never calls the game; the broker only records), so a run with it is identical to the control. */
#define FIXTURE_FLOOD 200
static const P3MHostV0 *gFactsHost;
static int gFactsBegin, gFactsEnd;

static int32_t factsInit(const P3MHostV0 *host, void **state)
{
    if (!host || host->size < sizeof(P3MHostV0) || host->abi_major != P3M_ABI_MAJOR || !host->raise_fact) return -1;
    gFactsHost = host;
    gFactsBegin = gFactsEnd = 0;
    *state = NULL;
    return 0;
}

static void factsEvent(void *state, uint32_t event, const P3MEpoch *epoch, const P3MValue *values, uint32_t count)
{
    uint32_t kind = 0;

    (void)state;
    (void)epoch;
    if (event != P3M_EV_FACT || !gFactsHost) return;
    for (uint32_t i = 0; i < count; i++)
        if (values[i].key == P3M_FACTV_KIND) kind = (uint32_t)values[i].v;
    if (kind == P3M_FACT_BATTLE_BEGIN && !gFactsBegin++) {
        gFactsHost->raise_fact(999, 1);                              /* an unknown site */
        gFactsHost->raise_fact(P3M_FACT_FIXTURE_ECHO, 1);            /* nested: the next batch */
    } else if (kind == P3M_FACT_BATTLE_END && !gFactsEnd++) {
        for (int i = 0; i < FIXTURE_FLOOD; i++) gFactsHost->raise_fact(P3M_FACT_FIXTURE_ECHO, 2 + i);   /* overflow: the broker stops */
    }
}

static const P3MProviderV0 kFixtureFacts = {
    sizeof(P3MProviderV0), P3M_ABI_MAJOR, P3M_ABI_MINOR, P3M_PROVIDER_FIXTURE,
    "orpheus.fixture-facts", 1, 0,
    0,
    P3M_EV_BIT(P3M_EV_BATTLE_BEGIN) | P3M_EV_BIT(P3M_EV_BATTLE_END) | P3M_EV_BIT(P3M_EV_FACT),
    factsInit, NULL, factsEvent, 0, NULL, NULL};

#ifdef P3MOD_TEST_PROVIDERS
/* ---- test only (tools/p3/tests/modapi_host_test.c): a provider that fails, to prove fail-closed ---- */
static int32_t faultyDamage(void *state, const P3MDamageCtx *ctx, P3MDamageOut *out)
{
    (void)state;
    if (ctx->work == 13) return P3M_ERROR;
    out->work = -5;            /* an invalid ACCEPT */
    return P3M_ACCEPT;
}
static const P3MProviderV0 kFaulty = {
    sizeof(P3MProviderV0), P3M_ABI_MAJOR, P3M_ABI_MINOR, 0, "orpheus.test-faulty", 1, 0,
    P3M_DEC_BIT(P3M_DEC_DAMAGE_BEFORE_CLAMP), 0, NULL, faultyDamage, NULL, 0, NULL, NULL};
static const P3MProviderV0 *const kProviders[] = {&kNoop, &kDemo, &kFixtureStall, &kFixtureFacts, &kFaulty};
#else
static const P3MProviderV0 *const kProviders[] = {&kNoop, &kDemo, &kFixtureStall, &kFixtureFacts};
#endif

uint32_t p3mod_registry_count(void) { return (uint32_t)(sizeof kProviders / sizeof kProviders[0]); }
const P3MProviderV0 *p3mod_registry_at(uint32_t index) { return index < p3mod_registry_count() ? kProviders[index] : NULL; }

const P3MProviderV0 *p3mod_registry_find(const char *id)
{
    for (uint32_t i = 0; i < p3mod_registry_count(); i++)
        if (!strcmp(kProviders[i]->id, id)) return kProviders[i];
    return NULL;
}
