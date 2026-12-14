/* The game side of the Orpheus mod API bridge (docs/p3/MODAPI.md "Sites").
 *
 * tools/p3/modapi_sites.py (the mirror pass bridge.generate) prepends the block between BEGIN and END UNIT DECLS to every
 * decomp unit that receives a site, and inserts the reviewed calls of config/modapi/sites.tsv. Every call is guarded by
 * p3m_on(bit): with no package (hard off) p3m_on() returns 0 and no other bridge function runs.
 *
 * Rules of this boundary (ABI P3M_SITE_ABI):
 *   - only 32-bit integer scalars cross it: never a guest pointer, a host pointer, a float or a struct;
 *   - a bridge function never reads or writes game memory; it returns a value that the site writes back (a transform) or nothing;
 *   - an identity provider returns its input unchanged: the site then leaves the game's value exactly as it was.
 * The host side is src/platform/mod/p3mod_bridge.c. Changing a declaration here changes P3M_SITE_ABI. */
#ifndef P3MOD_SITE_BRIDGE_H
#define P3MOD_SITE_BRIDGE_H

#define P3M_SITE_ABI 4   /* 4: p3m_barrier and p3m_fact (the capture-only broker, B2a) */

/* BEGIN UNIT DECLS */
/* p3mod site bridge (include/p3mod/site_bridge.h, ABI 4) */
extern int p3m_on(unsigned bit);
extern void p3m_battle_begin(int hasStartInfo);
extern void p3m_battle_end(int endMode);
extern void p3m_purpose_enter(int purpose, int hitIndex);
extern void p3m_purpose_leave(void);
extern int p3m_damage_before_clamp(int work, int skillId, int channel, int hitKind, int outcome, int options,
                                   int sourceEnemy, int sourceId, int targetEnemy, int targetId);
extern void p3m_trace(int kind, int a, int b, int c, int d);
extern unsigned p3m_rand_site(int site, int purpose, unsigned max);
extern int p3m_fixture_hold(int branch, int actionId, int state);
extern void p3m_barrier(int domain);
extern void p3m_fact(int site, int a, int b, int c, int d);
/* END UNIT DECLS */

/* p3m_on() bits (the generated calls spell the numbers; these names are for the host) */
#define P3M_ON_ANY 1u          /* a package is active */
#define P3M_ON_DAMAGE 2u       /* a provider owns damage.before_clamp */
#define P3M_ON_TRACE 4u        /* an observer of the E0a trace events (step 2) */
#define P3M_ON_RAND 8u         /* the consumer identity of the battle draws: the draw sites of config/modapi/rand_sites.tsv and the
                                * owner scopes (task phase, packet, main state, action); on with `trace` or `rand` */
#define P3M_ON_FIXTURE 16u     /* a test fixture owns fixture.order_hold (never a modder decision; docs/p3/MODAPI.md "Fixtures") */
#define P3M_ON_FACTS 32u       /* the capture-only native broker (B2a, docs/p3/MODAPI.md "The fact broker"): its barriers (the end of a game
                                * tick, the title and load boundaries) and its fact sites (calendar day, field enter/exit); on with `facts` */

/* purposes a caller states (p3m_purpose_enter) */
#define P3M_PURPOSE_UNKNOWN 0
#define P3M_PURPOSE_RESOLVE 1  /* btlTargetCalcActionResults: the real result of an action's hit */

/* p3m_barrier domains (the named barriers of Agreement A v1 item 4 that have a linked site) */
#define P3M_BARRIER_TICK 1     /* the end of kwlnTaskMain: every task of this game tick ran (both battle packet pumps included), none runs */
#define P3M_BARRIER_TITLE 2    /* gmRootStartOpeningTask: the title boundary (teardown of the epoch) */
#define P3M_BARRIER_LOAD 3     /* datApplySaveImage: the load boundary (teardown of the epoch) */
/* p3m_fact sites (the first argument: the broker refuses any other value as an unknown site) */
#define P3M_FACT_SITE_DAY 1        /* clndStartDay: a calendar day starts (a = daysSinceApr5, b = the time of day) */
#define P3M_FACT_SITE_FIELD_ENTER 2 /* K_Field_UpdateRootTask START_CONTROL: the player has control of the field (a = major, b = minor) */
#define P3M_FACT_SITE_FIELD_EXIT 3  /* K_Field_DestroyRootTask: the field root is torn down (a = major, b = minor): the broker records
                                     * field.teardown and derives field.exit for the field the player entered */

#endif
