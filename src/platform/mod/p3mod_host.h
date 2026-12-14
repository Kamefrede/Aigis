/* Orpheus mod API host: internal interface between the host files of src/platform/mod/ (docs/p3/MODAPI.md). */
#ifndef P3MOD_HOST_H
#define P3MOD_HOST_H
#include <stdint.h>
#include "p3mod/abi0.h"
#include "p3mod/policy.h"

/* the linked registry (p3mod_registry.c) */
const P3MProviderV0 *p3mod_registry_find(const char *id);
uint32_t p3mod_registry_count(void);
const P3MProviderV0 *p3mod_registry_at(uint32_t index);

/* the active package (p3mod_host.c): at most one in ABI 0 */
typedef struct P3ModActive {
    const P3MProviderV0 *provider;
    void *state;
    uint64_t owns;                         /* decisions the package claimed and the registry granted */
    uint64_t observes;                     /* events */
    char id[64];
    char digest[65];
    int32_t settings[P3MOD_SETTINGS_MAX];
} P3ModActive;
extern P3ModActive g_p3mod;
extern unsigned g_p3mod_on;                /* the p3m_on() bits; 0 = hard off */
extern P3MEpoch g_p3mod_epoch;
extern int g_p3mod_trace;                  /* P4PC_MODS_TRACE: one out-of-band line per decision/event */
enum { P3MOD_STATE_OFF = 0, P3MOD_STATE_REFUSED = 1, P3MOD_STATE_ACTIVE = 2 };
extern int g_p3mod_state;                  /* never enabled / a named package was refused / active */
extern uint32_t g_p3mod_battles;           /* battles started in this run (monotonic); g_p3mod_epoch.battle is 0 outside a battle */

void p3mod_log(const char *fmt, ...);
/* fail closed: withdraw a decision from its provider for the rest of the process */
void p3mod_withdraw(uint32_t decision, const char *why);
/* the event dispatcher of the bridge */
void p3mod_emit(uint32_t event, const P3MValue *values, uint32_t count);
/* site reach counters (p3mod_trace.c): kinds 1..49 are trace sites, 50..55 the bridge sites */
void p3mod_reach(int kind, int variant);
void p3mod_reach_log(const char *when);
/* a poll of btlOrderUpdate that the fixture held (p3mod_bridge.c p3m_fixture_hold): recorded as a stall poll marked held */
void p3mod_trace_held(int branch, int actionId, int state);
/* a battle begins: the battle draw ordinal restarts */
void p3mod_trace_battle(void);

/* the trace's log lines are written only when the package observes `trace` (the trace SITES also run for the fact broker) */
extern int g_p3mod_tracelog;

/* the capture-only fact broker (p3mod_broker.c; docs/p3/MODAPI.md "The fact broker"): armed by p3mod_boot when the package observes
 * `facts`; fed by the bridge (battle begin/end), the trace sites (admission, finish, settle, packets, main state) and its own sites */
typedef struct P3ModFactStats {
    uint64_t captured, published, unavailable, refused, nested, nestedPumps, duplicatePumps, cancelled, dropped, subscriberStops, stops;
    uint64_t fieldRecontrol;           /* START_CONTROL again in the field already entered (no second field.enter) */
} P3ModFactStats;
void p3mod_facts_arm(unsigned target, unsigned profile);
void p3mod_facts_disarm(void);
void p3mod_facts_battle_begin(int hasStartInfo);
void p3mod_facts_battle_end(int endMode);
void p3mod_facts_trace(int kind, int a, int b, int c, int d);
int32_t p3mod_facts_raise(uint32_t site, int32_t a);
void p3mod_facts_stats(P3ModFactStats *out);
void p3mod_facts_summary(void);
uint64_t p3mod_facts_tick(void);
const char *p3mod_fact_name(uint32_t kind);
#ifdef P3MOD_TEST_PROVIDERS
void p3mod_facts_test_observer(void (*fn)(const P3MValue *values, uint32_t count));
void p3mod_facts_test_quota(unsigned quota);
#endif

/* called once from main() before the settings model starts; does nothing unless P4PC_MODS_PACKAGE is set */
void p3mod_boot(void);

/* parsing the package text (exposed for the self test) */
typedef struct P3ModPackage {
    char id[64];
    char provider[64];
    uint32_t version;
    uint64_t owns;
    uint64_t observes;
} P3ModPackage;
int p3mod_parse_package(const char *text, size_t size, P3ModPackage *out, char *why, size_t why_size);
/* every boot check that needs no game state (parse, linked provider, ABI, fixture, claims, callbacks, observers, setting descriptors):
 * the gate calls it at plan time, p3mod_boot at arm time (check = arm). 0, or -1 with the reason. */
int p3mod_admit(const char *text, size_t size, P3ModPackage *pkg, const P3MProviderV0 **provider, char *why, size_t why_size);
/* the capability catalogue of this build: names by decision index / event bit (NULL past the end) and a mask as a comma list */
const char *p3mod_decision_name(uint32_t decision);
const char *p3mod_event_name(uint32_t bit);
void p3mod_mask_names(uint64_t mask, int events, char *out, size_t cap);
/* the package bytes the gate planned: p3mod_boot arms exactly these (no second open of the file) */
void p3mod_set_package(const char *text, size_t size);
extern int g_p3mod_fixtures_allowed;      /* derived from the profile: proof / stub only */
/* the run's profile (modcaps.h MC_P_*; docs/p3/MODAPI-CONTRACTS.md §2.1): player by default; the gate sets it from P4PC_MODS_PROFILE.
 * p3mod_admit refuses every provider, decision and event the capability catalogue does not make available for (target, profile). */
extern unsigned g_p3mod_profile;
void p3mod_set_profile(unsigned profile);
unsigned p3mod_target(void);
#ifdef P3MOD_TEST_PROVIDERS
extern int g_p3mod_test_skip_caps;
#endif
int p3mod_parse_u32(const char *s, uint32_t *out);
int p3mod_check_id(const char *v, char *why, size_t why_size);
int p3mod_selftest(void);
#endif
