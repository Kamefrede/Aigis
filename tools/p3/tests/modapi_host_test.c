#define _POSIX_C_SOURCE 200809L
/* Host-only test of the mod API package/registry code (docs/p3/MODAPI-PROOF.md): the parser, the digest gate, the provider
 * checks and the fail-closed withdraw, without the game. Build: tools/p3/tests/modapi_host_test.sh (in the p4pc-ci image). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "p3mod_host.h"
#include "modcaps.h"
#include "p3mod/site_bridge.h"
#include "p4pc/content_digest.h"
#include "p4pc/settings.h"

static int gRows;

/* the fact broker's test subscriber (p3mod_facts_test_observer): what was delivered, in order */
#define REC_MAX 64
static struct { uint32_t kind; int64_t seq, tick, run, battle; int32_t v[8]; uint32_t present; } gRec[REC_MAX];
static int gRecN, gRecNest;
static void rec(const P3MValue *values, uint32_t count)
{
    if (gRecN >= REC_MAX) return;
    memset(&gRec[gRecN], 0, sizeof gRec[0]);
    for (uint32_t i = 0; i < count; i++) {
        switch (values[i].key) {
        case P3M_FACTV_KIND: gRec[gRecN].kind = (uint32_t)values[i].v; break;
        case P3M_FACTV_SEQ: gRec[gRecN].seq = values[i].v; break;
        case P3M_FACTV_TICK: gRec[gRecN].tick = values[i].v; break;
        case P3M_FACTV_RUN: gRec[gRecN].run = values[i].v; break;
        case P3M_FACTV_BATTLE: gRec[gRecN].battle = values[i].v; break;
        default:
            if (values[i].key >= P3M_FACTV_A && values[i].key < P3M_FACTV_A + 8) {
                gRec[gRecN].v[values[i].key - P3M_FACTV_A] = (int32_t)values[i].v;
                gRec[gRecN].present |= 1u << (values[i].key - P3M_FACTV_A);
            }
        }
    }
    gRecN++;
    if (gRecNest) {
        /* a subscriber that raises and pumps inside its delivery: the fact is queued for the next batch, the barrier is refused */
        gRecNest = 0;
        p3m_fact(P3M_FACT_SITE_DAY, 99, 1, 0, 0);
        p3m_barrier(P3M_BARRIER_TICK);
        p3m_barrier(P3M_BARRIER_TITLE);
    }
}
int p4_settings_register(const P4SettingsEntry *entry) { (void)entry; gRows++; return 0; }
uint32_t p4pc_flip_count(void) { return 0; }

static int boot(const char *text, const char *digest)
{
    char hex[P4_CONTENT_DIGEST_HEX + 1], spec[600];

    memset(&g_p3mod, 0, sizeof g_p3mod);
    g_p3mod_on = 0;
    gRows = 0;
    snprintf(spec, sizeof spec, "inline:%s", text);
    p4_content_digest(text, strlen(text), hex);
    setenv("P4PC_MODS_PACKAGE", spec, 1);
    setenv("P4PC_MODS_SHA256", digest ? digest : hex, 1);
    p3mod_set_package(text, strlen(text)); /* the gate's approval (single use): the host arms only planned bytes */
    p3mod_boot();
    return (int)g_p3mod_on;
}

int main(void)
{
    int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
    /* profiles (docs/p3/MODAPI-CONTRACTS.md 2.1): the player profile (the default) refuses what the catalogue keeps for dev / proof */
    CHECK(g_p3mod_profile == MC_P_PLAYER && !g_p3mod_fixtures_allowed);
    CHECK(boot("orpheus-mod=0\nid=pl.n\nversion=1\nprovider=orpheus.noop\nowns=damage.before_clamp\nobserves=battle.begin,battle.end\n", NULL) != 0 &&
          g_p3mod_state == P3MOD_STATE_ACTIVE);                                                       /* noop: every profile */
    CHECK(boot("orpheus-mod=0\nid=pl.c\nversion=1\nprovider=orpheus.demo-damage\nowns=damage.before_clamp\n", NULL) == 0 &&
          g_p3mod_state == P3MOD_STATE_REFUSED);                                                      /* demo: dev + proof only */
    CHECK(boot("orpheus-mod=0\nid=pl.t\nversion=1\nprovider=orpheus.noop\nobserves=trace\n", NULL) == 0);      /* trace: dev + proof */
    CHECK(boot("orpheus-mod=0\nid=pl.r\nversion=1\nprovider=orpheus.noop\nobserves=rand\n", NULL) == 0);       /* rand: dev + proof */
    CHECK(boot("orpheus-mod=0\nid=pl.s\nversion=1\nprovider=orpheus.fixture-stall\nowns=fixture.order_hold\n", NULL) == 0);
    p3mod_set_profile(MC_P_DEV);
    CHECK(boot("orpheus-mod=0\nid=dv.c\nversion=1\nprovider=orpheus.demo-damage\nowns=damage.before_clamp\nobserves=trace\n", NULL) != 0);
    CHECK(boot("orpheus-mod=0\nid=dv.s\nversion=1\nprovider=orpheus.fixture-stall\nowns=fixture.order_hold\n", NULL) == 0); /* proof only */
    p3mod_set_profile(MC_P_PROOF);    /* the rest is a proof run */
    /* the example of docs/p3/MODAPI.md, exactly as printed there (modapi_host_test.sh extracts it) */
    if (getenv("DOC_PACKAGE") && getenv("DOC_SHA256")) {
        setenv("P4PC_MODS_PACKAGE", getenv("DOC_PACKAGE"), 1);
        setenv("P4PC_MODS_SHA256", getenv("DOC_SHA256"), 1);
        if (!strncmp(getenv("DOC_PACKAGE"), "inline:", 7)) p3mod_set_package(getenv("DOC_PACKAGE") + 7, strlen(getenv("DOC_PACKAGE") + 7));
        p3mod_boot();
        CHECK(g_p3mod_state == P3MOD_STATE_ACTIVE);
        memset(&g_p3mod, 0, sizeof g_p3mod);
        g_p3mod_on = 0;
        g_p3mod_state = P3MOD_STATE_OFF;
    }
    CHECK(p3mod_selftest() == 0);
    unsetenv("P4PC_MODS_PACKAGE");
    p3mod_boot();
    CHECK(g_p3mod_on == 0 && g_p3mod.provider == NULL && g_p3mod_state == P3MOD_STATE_OFF);   /* hard off, never enabled */
    {
        /* stage0fix: the host arms only the gate's approved bytes, once; the environment's package alone never arms */
        static const char t[] = "orpheus-mod=0\nid=pl.n\nversion=1\nprovider=orpheus.noop\nowns=damage.before_clamp\n";
        char hex[P4_CONTENT_DIGEST_HEX + 1], spec[200];
        unsigned saved = g_p3mod_profile;
        p4_content_digest(t, strlen(t), hex);
        snprintf(spec, sizeof spec, "inline:%s", t);
        setenv("P4PC_MODS_PACKAGE", spec, 1);
        setenv("P4PC_MODS_SHA256", hex, 1);
        p3mod_boot();
        CHECK(g_p3mod_state == P3MOD_STATE_REFUSED && g_p3mod_on == 0);   /* no approval */
        p3mod_set_package(t, strlen(t));
        p3mod_boot();
        CHECK(g_p3mod_state == P3MOD_STATE_ACTIVE);
        p3mod_boot();
        CHECK(g_p3mod_state == P3MOD_STATE_REFUSED && g_p3mod_on == 0);   /* consumed: single use */
        p3mod_set_package(t, strlen(t));
        p3mod_set_package(NULL, 0);
        p3mod_boot();
        CHECK(g_p3mod_state == P3MOD_STATE_REFUSED);                      /* revoked */
        p3mod_set_profile(MC_P_PROOF | MC_P_DEV);
        CHECK(g_p3mod_profile == MC_P_PLAYER && !g_p3mod_fixtures_allowed); /* never a wider profile than one */
        p3mod_set_profile(saved);
        unsetenv("P4PC_MODS_PACKAGE");
        memset(&g_p3mod, 0, sizeof g_p3mod);
        g_p3mod_on = 0;
        g_p3mod_state = P3MOD_STATE_OFF;
    }
    CHECK(p3m_on(1) == 0 && p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 77);
    const char *b = "orpheus-mod=0\nid=proof.b\nversion=1\nprovider=orpheus.noop\nowns=damage.before_clamp\nobserves=battle.begin,battle.end,trace\n";
    CHECK(boot(b, NULL) == (P3M_ON_ANY | P3M_ON_DAMAGE | P3M_ON_TRACE | P3M_ON_RAND));   /* the trace brings the consumer identity */
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 77);       /* noop DEFERs */
    CHECK(boot(b, "0000000000000000000000000000000000000000000000000000000000000000") == 0);   /* digest mismatch refuses */
    CHECK(boot("orpheus-mod=0\nid=x\nversion=1\nprovider=orpheus.absent\n", NULL) == 0);       /* not linked */
    CHECK(boot("orpheus-mod=0\nid=x\nversion=1\nprovider=orpheus.demo-damage\nobserves=battle.begin\n", NULL) == 0); /* not an observer of that */
    const char *c = "orpheus-mod=0\nid=proof.c\nversion=1\nprovider=orpheus.demo-damage\nowns=damage.before_clamp\n";
    CHECK(boot(c, NULL) == (P3M_ON_ANY | P3M_ON_DAMAGE) && gRows == 1);
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 77);       /* purpose UNKNOWN: DEFER */
    p3m_purpose_enter(P3M_PURPOSE_RESOLVE, 0);
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 154);      /* party -> enemy, HP, RESOLVE: x2 */
    CHECK(p3m_damage_before_clamp(77, 1, 2, 1, 1, 0, 0, 0, 1, 5) == 77);       /* SP channel */
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 1, 9, 0, 0) == 77);       /* enemy -> party */
    g_p3mod.settings[0] = 0;
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 77);       /* setting off */
    g_p3mod.settings[0] = 1;
    p3m_purpose_leave();
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 77);       /* scope closed */
    p3m_purpose_enter(P3M_PURPOSE_RESOLVE, 0);
    CHECK(p3m_damage_before_clamp(600000, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 1000000);
    CHECK(p3m_damage_before_clamp(0, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 0);         /* nothing to scale: DEFER */
    p3m_purpose_leave();
    /* the version is a canonical bounded decimal, the same on every target; ids are bounded and not reserved file names */
    {
        static const char *const badVersions[] = {"-1", "+1", " 1", "01", "0", "4294967296", "99999999999", "1x", "", "0x10"};
        static const char *const badIds[] = {".", "..", "a..b", ".a", "a.", "-a", "con", "nul.x", "com1", "lpt9.mod", "Abc", "a/b", "a b"};
        uint32_t v = 0;
        char why[160];

        CHECK(p3mod_parse_u32("4294967295", &v) == 0 && v == 4294967295u);
        CHECK(p3mod_parse_u32("1", &v) == 0 && v == 1 && p3mod_parse_u32("0", &v) == 0 && v == 0);
        for (unsigned i = 0; i < sizeof badVersions / sizeof badVersions[0]; i++) {
            char text[128];
            P3ModPackage pkg;

            snprintf(text, sizeof text, "orpheus-mod=0\nid=x\nversion=%s\nprovider=orpheus.noop\n", badVersions[i]);
            if (!p3mod_parse_package(text, strlen(text), &pkg, why, sizeof why)) { printf("FAIL version '%s' accepted\n", badVersions[i]); fails++; }
        }
        for (unsigned i = 0; i < sizeof badIds / sizeof badIds[0]; i++)
            if (!p3mod_check_id(badIds[i], why, sizeof why)) { printf("FAIL id '%s' accepted\n", badIds[i]); fails++; }
        CHECK(p3mod_check_id("orpheus.demo-damage", why, sizeof why) == 0 && p3mod_check_id("com10", why, sizeof why) == 0 &&
              p3mod_check_id("console", why, sizeof why) == 0);
    }
    /* the epoch: the battle number is 0 outside a battle, the counter keeps counting; purpose frames restore the outer one */
    CHECK(boot(b, NULL) != 0);
    g_p3mod_epoch.battle = 0;
    p3m_battle_begin(1);
    CHECK(g_p3mod_epoch.battle == g_p3mod_battles && g_p3mod_battles >= 1);
    p3m_battle_end(1);
    CHECK(g_p3mod_epoch.battle == 0);
    p3m_battle_begin(1);
    CHECK(g_p3mod_epoch.battle == g_p3mod_battles && g_p3mod_battles >= 2);
    p3m_battle_end(1);
    CHECK(boot(c, NULL) != 0);
    p3m_purpose_enter(P3M_PURPOSE_RESOLVE, 3);
    p3m_purpose_enter(P3M_PURPOSE_RESOLVE, 4);                           /* illegal nesting: the inner scope is UNKNOWN */
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 77);
    p3m_purpose_leave();
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 154);   /* the outer RESOLVE is restored */
    p3m_purpose_leave();
    CHECK(p3m_damage_before_clamp(77, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 77);
    /* never enabled vs a refused attempt */
    CHECK(boot(b, "0000000000000000000000000000000000000000000000000000000000000000") == 0 && g_p3mod_state == P3MOD_STATE_REFUSED);
    CHECK(boot(b, NULL) != 0 && g_p3mod_state == P3MOD_STATE_ACTIVE);
    /* fail closed: an ERROR runs the original and withdraws the decision; so does an invalid ACCEPT */
    const char *f = "orpheus-mod=0\nid=proof.f\nversion=1\nprovider=orpheus.test-faulty\nowns=damage.before_clamp\n";
    CHECK(boot(f, NULL) == 0);         /* the test provider is in no profile of the catalogue */
    g_p3mod_test_skip_caps = 1;        /* (host test only) the fail-closed checks below need it armed */
    CHECK(boot(f, NULL) == (P3M_ON_ANY | P3M_ON_DAMAGE));
    CHECK(p3m_damage_before_clamp(13, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 13 && p3m_on(P3M_ON_DAMAGE) == 0);
    CHECK(boot(f, NULL) == (P3M_ON_ANY | P3M_ON_DAMAGE));
    CHECK(p3m_damage_before_clamp(40, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 40 && p3m_on(P3M_ON_DAMAGE) == 0);
    CHECK(p3m_damage_before_clamp(40, 1, 1, 1, 1, 0, 0, 0, 1, 5) == 40);   /* withdrawn: never asked again */
    g_p3mod_test_skip_caps = 0;
    /* the rand event: an observer of `rand` alone gets the consumer identity sites (bit 8), not the trace (bit 4); the site mark is
     * an identity transform of the bound and is consumed by the draw */
    {
        const char *r = "orpheus-mod=0\nid=proof.r\nversion=1\nprovider=orpheus.noop\nobserves=rand\n";

        CHECK(boot(r, NULL) == (P3M_ON_ANY | P3M_ON_RAND));
        CHECK(p3m_rand_site(71 * 256 + 3, 1, 100) == 100 && p3m_rand_site(1, 1, 0xffffffffu) == 0xffffffffu);
        p3m_trace(21, 100, 42, 7, 0);    /* a draw: consumes the mark, emits the event (noop observes it) */
        CHECK(boot("orpheus-mod=0\nid=x\nversion=1\nprovider=orpheus.demo-damage\nobserves=rand\n", NULL) == 0);   /* demo does not take rand */
    }
    /* the stall fixture: only orpheus.fixture-stall can own fixture.order_hold; it holds every queued head and every third regular
     * head for 24 polls, then lets it through; no other provider's package can claim it */
    {
        const char *x = "orpheus-mod=0\nid=proof.stall\nversion=1\nprovider=orpheus.fixture-stall\nowns=fixture.order_hold\nobserves=trace\n";
        int held = 0, polls = 0;

        CHECK(boot("orpheus-mod=0\nid=x\nversion=1\nprovider=orpheus.noop\nowns=fixture.order_hold\n", NULL) == 0);
        CHECK(p3m_fixture_hold(1, 5, 1) == 0);                                  /* hard off: never holds */
        CHECK(boot(x, NULL) == (P3M_ON_ANY | P3M_ON_FIXTURE | P3M_ON_TRACE | P3M_ON_RAND));
        g_p3mod_epoch.battle = 0;
        p3m_battle_begin(1);
        while (polls < 100 && p3m_fixture_hold(1, 9, 1)) { held++; polls++; }
        CHECK(held == 24);                                                      /* a queued head: held 24 polls, then admitted */
        held = 0;
        for (int head = 1; head <= 6; head++)
            for (polls = 0; polls < 100 && p3m_fixture_hold(0, head, 1); polls++) held++;
        CHECK(held == 48);                                                      /* heads 2 and 5 of the regular list (every third) */
        p3m_battle_end(1);
    }
    /* the capture-only fact broker (B2a, p3mod_broker.c): kinds by profile, one total order with no gap, settle after finish, the
     * terminal and teardown closes, a fact at an unknown site, a nested raise and a nested / duplicate pump, a subscriber over its quota,
     * a full queue (fail closed: the broker stops, the caller goes on), the title boundary (epoch + 1, ordinals restart) */
    {
        const char *fx = "orpheus-mod=0\nid=proof.f\nversion=1\nprovider=orpheus.noop\nobserves=battle.begin,battle.end,facts\n";
        P3ModFactStats st;

        p3mod_set_profile(MC_P_PLAYER);
        CHECK(boot(fx, NULL) == 0);                                             /* facts: proof (and stub) only */
        p3mod_set_profile(MC_P_DEV);
        CHECK(boot(fx, NULL) == 0);
        p3mod_set_profile(MC_P_PROOF);
        unsetenv("P4PC_MODS_PACKAGE");
        p3mod_boot();
        CHECK(g_p3mod_on == 0);
        p3m_barrier(P3M_BARRIER_TICK);                                          /* hard off: the broker does nothing */
        p3mod_facts_stats(&st);
        CHECK(st.captured == 0 && st.published == 0);
        CHECK(boot(fx, NULL) == (P3M_ON_ANY | P3M_ON_TRACE | P3M_ON_RAND | P3M_ON_FACTS) && g_p3mod_tracelog == 0);
        p3mod_facts_test_observer(rec);
        gRecN = 0;
        p3m_barrier(P3M_BARRIER_TICK);                                          /* tick 0: nothing captured, nothing published */
        CHECK(gRecN == 0 && p3mod_facts_tick() == 1);
        g_p3mod_epoch.battle = 0;
        p3m_battle_begin(1);
        p3m_trace(26, 3, 1, 0, 0);                                              /* main state 3's init: battle.phase */
        p3m_trace(26, 3, 0, 0, 0);                                              /* its update: no fact */
        p3m_trace(1, 0, 7, 0, 1);                                               /* reserve action 7 (regular) */
        p3m_trace(5, 9, 0, 0, 0);                                               /* a finish with no root (a startup rotation): nothing */
        p3m_trace(2, 0, 7, 1, 0);                                               /* commit: turn 1 */
        p3m_trace(11, 7, 9, -30, -2);                                           /* its result packet applied */
        p3m_trace(5, 7, 0, 0, 0);                                               /* finish (READY): not yet over */
        p3m_trace(11, 7, 8, -12, 0);                                            /* the tail's packet belongs to the closed root */
        CHECK(gRecN == 0);                                                      /* nothing is delivered before a barrier */
        p3m_barrier(P3M_BARRIER_TICK);
        p3m_trace(3, 7, 2, 1, 0);                                               /* a state that is not STANDBY/DEAD/EXIT: still its tail */
        p3m_trace(3, 7, 1, 2, 0);                                               /* STANDBY: settled, the action is over */
        p3m_fact(P3M_FACT_SITE_DAY, 17, 4, 0, 0);
        p3m_fact(99, 1, 2, 0, 0);                                               /* an unknown site: refused, never queued */
        p3m_barrier(P3M_BARRIER_TICK);
        CHECK(gRecN == 5);
        CHECK(gRecN == 5 && gRec[0].kind == P3M_FACT_BATTLE_BEGIN && gRec[1].kind == P3M_FACT_BATTLE_PHASE && gRec[1].v[0] == 3 &&
              gRec[2].kind == P3M_FACT_TURN_STARTED && gRec[2].v[0] == 1 && gRec[2].v[1] == 0 && gRec[3].kind == P3M_FACT_ACTION_SETTLED &&
              gRec[3].v[0] == 1 && gRec[3].v[2] == 1 && gRec[3].v[3] == 1 && gRec[3].v[4] == 1 && gRec[3].v[5] == 2 && gRec[3].v[6] == -42 &&
              gRec[3].v[7] == -2 && gRec[3].present == 0xff && gRec[4].kind == P3M_FACT_CALENDAR_DAY && gRec[4].v[0] == 17 && gRec[4].v[1] == 4);
        for (int i = 0; i < gRecN; i++) CHECK(gRec[i].seq == i + 1 && gRec[i].run == 0);    /* one total order, no gap */
        CHECK(gRec[0].battle == (int64_t)g_p3mod_epoch.battle && gRec[0].tick == 1 && gRec[3].tick == 2 && gRec[4].battle == gRec[0].battle);
        p3mod_facts_stats(&st);
        CHECK(st.refused == 1 && st.published == 5);
        /* the terminal: action 8 decided the battle while its tail ran; action 9 was torn down open; a reservation never committed */
        gRecN = 0;
        p3m_trace(1, 0, 8, 0, 2);
        p3m_trace(2, 0, 8, 2, 0);
        p3m_trace(1, 1, 9, 0, 2);                                               /* an interrupt on top */
        p3m_trace(2, 1, 9, 2, 0);
        p3m_trace(1, 0, 10, 0, 2);                                              /* reserved, never committed: cancelled, no fact */
        p3m_trace(7, 8, 1, 0, 0);
        gRecNest = 1;                                                           /* the observer raises and pumps inside its delivery */
        p3m_battle_end(1);
        p3m_barrier(P3M_BARRIER_TICK);
        CHECK(gRecN == 5 && gRec[0].kind == P3M_FACT_TURN_STARTED && gRec[1].kind == P3M_FACT_TURN_STARTED && gRec[1].v[1] == 1);
        CHECK(gRecN == 5 && gRec[2].kind == P3M_FACT_ACTION_SETTLED && gRec[2].v[2] == 2 && gRec[2].v[3] == 4 && !(gRec[2].present & 16) &&
              gRec[3].kind == P3M_FACT_ACTION_SETTLED && gRec[3].v[2] == 3 && gRec[3].v[3] == 5 && gRec[3].v[1] == 1 &&
              gRec[4].kind == P3M_FACT_BATTLE_END && gRec[4].v[0] == 1 && gRec[4].v[1] == 2);
        p3mod_facts_stats(&st);
        CHECK(st.cancelled == 1 && st.nested == 1 && st.nestedPumps == 2);    /* the observer's raise queued, both its barriers refused */
        p3m_barrier(P3M_BARRIER_TICK);
        CHECK(gRecN == 6 && gRec[5].kind == P3M_FACT_CALENDAR_DAY && gRec[5].v[0] == 99 && gRec[5].seq == gRec[4].seq + 1);   /* the NEXT batch */
        /* the title boundary: the pending fact publishes in the old epoch, then run 1 starts with epoch.begin, ordinals restart */
        gRecN = 0;
        p3m_fact(P3M_FACT_SITE_FIELD_EXIT, 5, 1, 0, 0);                         /* a field never entered: its teardown only, no exit */
        p3m_barrier(P3M_BARRIER_TITLE);
        p3m_barrier(P3M_BARRIER_TITLE);                                         /* a second title barrier in the same tick: refused */
        p3m_barrier(P3M_BARRIER_TICK);
        CHECK(gRecN == 2 && gRec[0].kind == P3M_FACT_FIELD_TEARDOWN && gRec[0].run == 0 && gRec[1].kind == P3M_FACT_EPOCH_BEGIN && gRec[1].run == 1 &&
              gRec[1].seq == 1 && gRec[1].v[0] == P3M_BARRIER_TITLE);
        p3mod_facts_stats(&st);
        CHECK(st.duplicatePumps == 1);
        /* a subscriber over its quota stops alone (never a partial batch); the trace subscriber and the caller go on */
        gRecN = 0;
        p3mod_facts_test_quota(2);
        for (int i = 0; i < 3; i++) p3m_fact(P3M_FACT_SITE_DAY, i, 0, 0, 0);
        p3m_barrier(P3M_BARRIER_TICK);
        p3m_fact(P3M_FACT_SITE_DAY, 9, 0, 0, 0);
        p3m_barrier(P3M_BARRIER_TICK);
        p3mod_facts_stats(&st);
        CHECK(gRecN == 0 && st.subscriberStops == 1 && st.published == 5 + 6 + 2 + 3 + 1 && st.stops == 0);
        /* a full queue: the broker stops (fail closed), the pending facts are never published, nothing more is captured */
        for (int i = 0; i < 200; i++) p3m_fact(P3M_FACT_SITE_DAY, i, 0, 0, 0);
        p3m_barrier(P3M_BARRIER_TICK);
        p3m_fact(P3M_FACT_SITE_DAY, 1, 1, 0, 0);
        p3m_barrier(P3M_BARRIER_TICK);
        p3mod_facts_stats(&st);
        CHECK(st.stops == 1 && st.published == 17 && st.dropped == 128);
        /* raise_fact is for test fixtures only; the fixture provider is proof-only */
        CHECK(p3mod_facts_raise(P3M_FACT_FIXTURE_ECHO, 1) == 1);                /* noop is not a fixture */
        CHECK(boot("orpheus-mod=0\nid=proof.ff\nversion=1\nprovider=orpheus.fixture-facts\nobserves=facts\n", NULL) != 0);
        gRecN = 0;
        CHECK(p3mod_facts_raise(999, 1) == 2 && p3mod_facts_raise(P3M_FACT_FIXTURE_ECHO, 5) == 0);
        p3m_barrier(P3M_BARRIER_TICK);
        CHECK(gRecN == 1 && gRec[0].kind == P3M_FACT_FIXTURE_ECHO && gRec[0].v[0] == 5);
        g_p3mod_epoch.battle = 0;
        p3m_battle_begin(0);
        p3m_barrier(P3M_BARRIER_TICK);                                          /* the fixture: unknown site + one nested echo */
        p3m_barrier(P3M_BARRIER_TICK);
        p3m_battle_end(2);
        p3m_barrier(P3M_BARRIER_TICK);                                          /* the fixture floods: the broker stops */
        p3m_barrier(P3M_BARRIER_TICK);
        p3mod_facts_stats(&st);
        CHECK(st.refused == 2 && st.nested == 130 && st.stops == 1 && gRecN == 4);
        p3mod_set_profile(MC_P_DEV);
        CHECK(boot("orpheus-mod=0\nid=proof.ff\nversion=1\nprovider=orpheus.fixture-facts\nobserves=facts\n", NULL) == 0);
        p3mod_set_profile(MC_P_PROOF);
        /* field.enter / field.exit are a PAIR (mods3-join2): exit only for the field the player entered, once; the raw teardown of every
         * field root is field.teardown; control regained in the entered field is no new enter; another field's control closes the first
         * (c = 2); the title barrier closes it in the OLD epoch (c = 3) */
        CHECK(boot(fx, NULL) == (P3M_ON_ANY | P3M_ON_TRACE | P3M_ON_RAND | P3M_ON_FACTS));
        p3mod_facts_test_observer(rec);
        gRecN = 0;
        gRecNest = 0;
        p3m_fact(P3M_FACT_SITE_FIELD_EXIT, 15, 6, 0, 0);                        /* an event map torn down, never entered: teardown only */
        p3m_fact(P3M_FACT_SITE_FIELD_ENTER, 7, 2, 0, 0);                        /* enter 7/2 */
        p3m_fact(P3M_FACT_SITE_FIELD_ENTER, 7, 2, 0, 0);                        /* control regained in 7/2: no second enter */
        p3m_fact(P3M_FACT_SITE_FIELD_EXIT, 7, 3, 0, 0);                         /* another root torn down: 7/2 stays entered */
        p3m_fact(P3M_FACT_SITE_FIELD_EXIT, 7, 2, 0, 0);                         /* 7/2 torn down: teardown, then its exit (c = 1) */
        p3m_fact(P3M_FACT_SITE_FIELD_EXIT, 7, 2, 0, 0);                         /* torn down again: no second exit */
        p3m_fact(P3M_FACT_SITE_FIELD_ENTER, 6, 1, 0, 0);
        p3m_fact(P3M_FACT_SITE_FIELD_ENTER, 6, 4, 0, 0);                        /* 6/4 takes control first: exit 6/1 (c = 2), enter 6/4 */
        p3m_barrier(P3M_BARRIER_TICK);
        CHECK(gRecN == 9 && gRec[0].kind == P3M_FACT_FIELD_TEARDOWN && gRec[0].v[0] == 15 && gRec[1].kind == P3M_FACT_FIELD_ENTER &&
              gRec[1].v[0] == 7 && gRec[1].v[1] == 2 && gRec[2].kind == P3M_FACT_FIELD_TEARDOWN && gRec[2].v[1] == 3 &&
              gRec[3].kind == P3M_FACT_FIELD_TEARDOWN && gRec[3].v[1] == 2 && gRec[4].kind == P3M_FACT_FIELD_EXIT && gRec[4].v[0] == 7 &&
              gRec[4].v[1] == 2 && gRec[4].v[2] == 1 && gRec[4].present == 7 && gRec[5].kind == P3M_FACT_FIELD_TEARDOWN &&
              gRec[6].kind == P3M_FACT_FIELD_ENTER && gRec[6].v[1] == 1 && gRec[7].kind == P3M_FACT_FIELD_EXIT && gRec[7].v[0] == 6 &&
              gRec[7].v[1] == 1 && gRec[7].v[2] == 2 && gRec[8].kind == P3M_FACT_FIELD_ENTER && gRec[8].v[1] == 4);
        p3mod_facts_stats(&st);
        CHECK(st.fieldRecontrol == 1);
        gRecN = 0;
        p3m_barrier(P3M_BARRIER_TITLE);                                         /* the epoch ends with 6/4 entered */
        p3m_fact(P3M_FACT_SITE_FIELD_EXIT, 6, 4, 0, 0);                         /* its teardown after the boundary: no exit in the new epoch */
        p3m_barrier(P3M_BARRIER_TICK);
        CHECK(gRecN == 3 && gRec[0].kind == P3M_FACT_FIELD_EXIT && gRec[0].v[0] == 6 && gRec[0].v[1] == 4 && gRec[0].v[2] == 3 &&
              gRec[0].run == 0 && gRec[1].kind == P3M_FACT_EPOCH_BEGIN && gRec[1].run == 1 && gRec[2].kind == P3M_FACT_FIELD_TEARDOWN &&
              gRec[2].run == 1);
        /* every published field.exit has exactly one earlier field.enter of the same field in its epoch (the consumer's pair) */
        p3mod_facts_test_observer(NULL);
    }
    printf("modapi_host_test: %s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
