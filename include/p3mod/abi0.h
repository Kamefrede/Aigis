/* Orpheus mod API, ABI 0: the interface between the host and a LINKED, reviewed native provider (docs/p3/MODAPI.md).
 *
 * ABI 0 is a private development ABI. It is not promised to modders: field order, ids and names may still change until a
 * public ABI 1 is declared. There is no dynamic loading: every provider is compiled into the executable and listed in
 * src/platform/mod/p3mod_registry.c. A provider is trusted process code; this ABI does not sandbox it.
 *
 * Shape rules (the same as a future public ABI):
 *   - fixed-width integers only (no bool, long, size_t, enum-typed fields, bitfields, floats or pointers into game memory);
 *   - every struct that crosses starts with `uint32_t size` (and `version` where it can grow); the host fills `size` and a
 *     provider must check it is at least what it reads;
 *   - a decision has exactly ONE owner (the package names it, the registry refuses a second claim);
 *   - a decision callback returns P3M_DEFER (the game runs its original code once, as if no provider were there),
 *     P3M_ACCEPT (the host validates `out` and uses it) or P3M_ERROR (fail closed: the original runs, the decision is
 *     withdrawn from the provider for the rest of the process, and the reason is logged);
 *   - callbacks run on the game thread only, synchronously, never re-entrantly, and must not call back into the game.
 */
#ifndef P3MOD_ABI0_H
#define P3MOD_ABI0_H
#include <stdint.h>

#define P3M_ABI_MAJOR 0u
#define P3M_ABI_MINOR 3u   /* 2: the rand event (battle draws with their consumer id) and the fixture decision fixture.order_hold;
                    * 3: the facts event (the capture-only broker, B2a) and P3MHostV0.raise_fact (test fixtures only) */

enum { P3M_DEFER = 0, P3M_ACCEPT = 1, P3M_ERROR = 3 };

/* decisions (exclusive owner) */
enum {
    P3M_DEC_DAMAGE_BEFORE_CLAMP = 0,   /* datCalcCalcDamage: the signed formula HP/SP damage `work` before the 31000 cap, the floor and the 95-105% spread */
    P3M_DEC_FIXTURE_ORDER_HOLD = 1,    /* TEST FIXTURE ONLY (orpheus.fixture-stall): hold an admissible order head for this poll, exactly as a
                                        * busy head is held (btlOrderUpdate returns, READY stays set). Not a modder decision. */
    P3M_DEC_COUNT
};
#define P3M_DEC_BIT(d) (UINT64_C(1) << (d))

/* events (ordered copies for observers; an observer cannot change the game) */
enum {
    P3M_EV_BATTLE_BEGIN = 0,           /* btlStart, after the battle is marked active */
    P3M_EV_BATTLE_END = 1,             /* btlDestroy, before teardown */
    P3M_EV_COUNT = 2,
    P3M_EV_RAND = 3,                   /* after every battle draw (datCalcRand): its consumer id; values P3M_RAND_* below (observe only) */
    P3M_EV_FACT = 4                    /* one published FACT of the capture-only broker (B2a): values P3M_FACTV_* below, kinds P3M_FACT_* */
};
/* The facts (docs/p3/MODAPI.md "The fact broker", Agreement A v1 items 1-4 as far as capture goes). A fact is captured by its native
 * owner at its settle point, held in the broker's bounded queue of the epoch and published, in one total order, at the next named
 * barrier: a copy that cannot change (the observer gets `const` values valid for the callback only). Nothing is delivered to a script
 * (that is B2b). An observer cannot change the game and cannot raise a fact (a fixture's raise_fact is queued for the NEXT batch).
 * Values: key P3M_FACTV_KIND (u32 P3M_FACT_*), SEQ (s64: the public ordinal of the epoch, 1, 2, ... with no gap), TICK (s64: the logical
 * tick of the capture = barriers passed in this run), RUN (u32: the epoch: +1 at every title and load boundary), BATTLE (u32: the open
 * battle or 0), then the kind's payload from key P3M_FACTV_A on (documented per kind; an absent value is absent, never zero). */
enum { P3M_FACTV_KIND = 1, P3M_FACTV_SEQ = 2, P3M_FACTV_TICK = 3, P3M_FACTV_RUN = 4, P3M_FACTV_BATTLE = 5, P3M_FACTV_A = 10 };
enum {
    P3M_FACT_EPOCH_BEGIN = 1,          /* a: the reason (2 title, 3 load) */
    P3M_FACT_BATTLE_BEGIN = 2,         /* a: btlStart had start info (1/0) */
    P3M_FACT_BATTLE_END = 3,           /* a: the end mode; b: roots that never settled (closed by the terminal or the teardown) */
    P3M_FACT_TURN_STARTED = 4,         /* a: the turn number after the admission; b: 1 = an interrupt (queued) admission, 0 = regular */
    P3M_FACT_ACTION_SETTLED = 5,       /* the action is over (MODAPI.md "Action over"): a: its turn; b: interrupt; c: outcome (1 settled
                                        * = STANDBY/DEAD/EXIT after its finish, 2 terminal = decided while its tail ran, 3 aborted = torn
                                        * down open); d: the closing (1 finish, 2 interrupt finish, 3 extra-turn finish, 4 terminal, 5
                                        * teardown); e: the final action state (absent unless settled); f: result packets applied; g: their
                                        * HP delta sum; h: their SP delta sum */
    P3M_FACT_BATTLE_PHASE = 6,         /* a: the main battle state whose init ran */
    P3M_FACT_CALENDAR_DAY = 7,         /* a: days since 4/5; b: the time of day */
    P3M_FACT_FIELD_ENTER = 8,          /* a: field major id; b: minor id (control is the player's). A PAIR with FIELD_EXIT: at most one
                                        * field is entered; control regained in it is not a new enter */
    P3M_FACT_FIELD_EXIT = 9,           /* a: major; b: minor of the field ENTERED; c: why it was left (1 its root was torn down, 2
                                        * another field took control first, 3 the epoch ended: title / load). Once per enter, never
                                        * for a field the player did not enter */
    P3M_FACT_MENU_OPEN = 10,           /* reserved: no reviewed site yet (UNAVAILABLE): the camp / COMMAND menu opens and closes */
    P3M_FACT_SHUFFLE_TIME = 11,        /* reserved: no reviewed settle site yet (UNAVAILABLE): a Shuffle Time pick */
    P3M_FACT_LEVEL_UP = 12,            /* reserved: no reviewed settle site yet (UNAVAILABLE): a level up */
    P3M_FACT_FIELD_TEARDOWN = 13,      /* DIAGNOSTIC: a: major; b: minor: any field root torn down (K_Field_DestroyRootTask), entered
                                        * or not (event and transition maps too); consumers of the field use ENTER / EXIT */
    P3M_FACT_FIXTURE_ECHO = 15,        /* TEST FIXTURE ONLY: raised by orpheus.fixture-facts during a delivery (queued for the next batch) */
    P3M_FACT_KIND_MAX = 16
};
/* Bit 2 of a package's `observes` (`trace`) is NOT a delivered event: it is a diagnostic flag that switches on the E0a trace
 * sites (src/platform/mod/p3mod_trace.c), whose lines go to the out-of-band mod log only. No provider callback receives them. */
#define P3M_DIAG_TRACE_BIT 2
/* The keys of a P3M_EV_RAND event's values (docs/p3/MODAPI.md "RNG consumer identity"). The consumer of a draw is the pair
 * (site, owner): SITE = the draw site (config/modapi/rand_sites.tsv row id * 256 + the call's ordinal in its function), PURPOSE =
 * the row's purpose class (P3M_RANDP_*), OWNER_KIND/OWNER_ID = the logical owner when it ran (P3M_OWN_*), PHASE = the battle task
 * phase, MAX = the bound, VALUE = the result, ORDINAL = the draw's index in this battle (1, 2, ...). */
enum { P3M_RAND_SITE = 1, P3M_RAND_PURPOSE = 2, P3M_RAND_OWNER_KIND = 3, P3M_RAND_OWNER_ID = 4, P3M_RAND_PHASE = 5, P3M_RAND_MAX = 6,
       P3M_RAND_VALUE = 7, P3M_RAND_ORDINAL = 8 };
/* purpose classes of a draw site */
enum { P3M_RANDP_FORMULA = 1, P3M_RANDP_AI = 2, P3M_RANDP_ORDER = 3, P3M_RANDP_VOICE = 4, P3M_RANDP_CAMERA = 5, P3M_RANDP_SETUP = 6,
       P3M_RANDP_TURN = 7, P3M_RANDP_REWARD = 8, P3M_RANDP_ANIM = 9, P3M_RANDP_SKILL = 10, P3M_RANDP_FIELD = 11 };
/* owner kinds: the innermost logical owner of the running code (an action's update or state init, a packet's update, a step of
 * the main battle state, else the battle task phase, else outside the battle task) */
enum { P3M_OWN_OUTSIDE = 0, P3M_OWN_ACTION = 1, P3M_OWN_PACKET = 2, P3M_OWN_MAIN = 3, P3M_OWN_PHASE = 4 };
#define P3M_EV_BIT(e) (UINT64_C(1) << (e))

/* a typed value: what crosses for an event or a setting */
enum { P3M_T_NONE = 0, P3M_T_S32 = 1, P3M_T_U32 = 2, P3M_T_S64 = 3, P3M_T_BOOL = 4 };
typedef struct P3MValue {
    uint32_t type;      /* P3M_T_* */
    uint32_t key;       /* the event field id (per event, documented with it) */
    int64_t v;
} P3MValue;             /* 16 bytes on every target */

/* identity of the moment a callback sees */
typedef struct P3MEpoch {
    uint32_t size;
    uint32_t run;       /* 1 for the process (a later step adds load/title epochs) */
    uint32_t battle;    /* the open battle: 1, 2, ... per btlStart in this run; 0 outside a battle (between battle.end and the next begin) */
    uint32_t serial;    /* a per-battle decision serial (1, 2, ...) */
} P3MEpoch;

/* P3M_DEC_DAMAGE_BEFORE_CLAMP */
enum { P3M_PURPOSE_UNKNOWN = 0, P3M_PURPOSE_RESOLVE = 1 };
typedef struct P3MDamageCtx {
    uint32_t size, version;            /* version 1 */
    P3MEpoch epoch;
    uint32_t purpose;                  /* P3M_PURPOSE_RESOLVE only from btlTargetCalcActionResults; every AI estimate, preview and camp use is UNKNOWN */
    uint32_t hit_index;                /* the result row of the target (RESOLVE only) */
    uint32_t channel;                  /* 1 HP, 2 SP */
    uint32_t skill_id;
    uint32_t hit_kind, outcome;
    int32_t options;
    uint32_t source_enemy, source_id;  /* source_enemy 1: an enemy (source_id = enemy table id); 0: a party unit (PC id) */
    uint32_t target_enemy, target_id;
    int32_t work;                      /* the game's value: signed, before the cap, floor and spread */
} P3MDamageCtx;
typedef struct P3MDamageOut {
    uint32_t size;
    int32_t work;                      /* the value the game continues with; the host refuses values outside [1, 1000000] */
} P3MDamageOut;

/* P3M_DEC_FIXTURE_ORDER_HOLD (test fixture only): ACCEPT = hold this poll (the head is treated as busy), DEFER = the game's own test */
typedef struct P3MOrderHoldCtx {
    uint32_t size, version;            /* version 1 */
    P3MEpoch epoch;
    uint32_t branch;                   /* 0 the regular head (actions[0]), 1 the queued (interrupt) head */
    uint32_t action_id;
    uint32_t state;                    /* the head's current action state */
} P3MOrderHoldCtx;

/* a provider setting: one Config row while the package is active (host-owned storage, session only in ABI 0) */
typedef struct P3MSettingV0 {
    uint32_t size;
    uint32_t kind;                     /* 1 = toggle */
    const char *key;                   /* static; namespaced by the provider id */
    const char *label;                 /* static; the Config row text (the game's font: ASCII) */
    const char *description;           /* static; one line */
    int32_t default_value;
} P3MSettingV0;

/* P3MProviderV0.flags */
#define P3M_PROVIDER_FIXTURE 1u        /* a TEST FIXTURE, never a mod: admitted only outside player runs (docs/p3/MODAPI.md "Fixtures") */

struct P3MHostV0;
typedef struct P3MProviderV0 {
    uint32_t size, abi_major, abi_minor, flags;
    const char *id;                    /* static, e.g. "orpheus.demo-damage" */
    uint32_t version;
    uint32_t reserved;
    uint64_t decisions;                /* P3M_DEC_BIT() of every decision it CAN own (the package selects which it does) */
    uint64_t events;                   /* P3M_EV_BIT() of the events it observes */
    int32_t (*init)(const struct P3MHostV0 *host, void **state);
    int32_t (*damage_before_clamp)(void *state, const P3MDamageCtx *ctx, P3MDamageOut *out);
    void (*event)(void *state, uint32_t event, const P3MEpoch *epoch, const P3MValue *values, uint32_t count);
    uint32_t setting_count;
    const P3MSettingV0 *settings;
    /* ABI 0.2 (appended; NULL in older initialisers) */
    int32_t (*order_hold)(void *state, const P3MOrderHoldCtx *ctx);
} P3MProviderV0;

typedef struct P3MHostV0 {
    uint32_t size, abi_major, abi_minor, flags;
    /* a bounded line for the out-of-band mod log (never the game's state, saves or screen) */
    void (*log)(const char *line);
    /* the current value of one of the provider's own settings (by index into its settings[]) */
    int32_t (*setting)(uint32_t index);
    /* ABI 0.3 (appended), TEST FIXTURES ONLY (P3M_PROVIDER_FIXTURE): raise a fact at fact site `site` (P3M_FACT_SITE_* or
     * P3M_FACT_FIXTURE_ECHO). Returns 0 = queued (for the next barrier: never delivered inside the current delivery), else a refusal
     * code (1 not a fixture, 2 unknown site, 3 the broker is stopped or off). It exists so that the proof can raise an unknown site,
     * a nested raise and an overflow in a real game run; a mod provider is refused. */
    int32_t (*raise_fact)(uint32_t site, int32_t a);
} P3MHostV0;

#endif
