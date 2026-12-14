/* The launch planner: one immutable, versioned plan of everything a run plays with (docs/p3/MODAPI.md "The launch plan",
 * player view docs/MODS.md "One switch for all mods").
 *
 * Pure: no file system, no environment, no game. The gate (modgate.c) scans the selected sources into an MpInput; the CLI
 * (`p3pc --orpheus-mods`) and the tests (tools/p3/tests/modplan_test.c, the corpus in tools/p3/tests/modplan/) feed the same
 * input from a text file. The same input always gives the same plan, whatever order the sources and files were found in.
 *
 * What it decides (whole-file layers, rules packages and, since A2, data patches; no plugin SDK):
 *   - the load order: a stable topological sort (requires / after / before), ties by the selection rank, then by kind, then ASCII id;
 *   - which source wins each file (the later file layer), and which files several sources share (identical bytes: both credited);
 *   - refusals, each naming both packages: duplicate ids, a missing requirement, a declared incompatibility, a cycle, two owners
 *     of one rules decision, an opaque file replacement of a product a rules package owns (AICALC.TBL vs an AI rules provider),
 *     more legacy builds / texture packs / rules packages than this build can arm, an unknown provider or decision;
 *   - the canonical serialization (length-delimited fields, fixed order, versioned, no absolute paths, no timestamps) and two of
 *     the three hashes: the content/rules closure (save compatibility: everything but presentation-only sources and settings)
 *     and the full plan (support). The third, the execution fixture, adds the build and run settings (modgate.c);
 *   - data patches (docs/p3/MODAPI-DATA.md, Agreement B v1 6.1): the typed patch IR of data packages against the generated schema
 *     (modschema_table.inc), merged per (row, field) from the PRISTINE values on every plan: the D4 winner among distinct sets (a
 *     recorded player pick keyed by the complete conflict set, never `after`), the exact rational product of the scales with one
 *     truncation toward zero, the exact signed sum of the adds, the atLeast/atMost clamps, the schema range, then the cross-field
 *     constraints on the merged rows. Refusals name both packages, the row, the field, the values and the source lines. Planning only:
 *     no build arms a data patch before the publisher (A3); without `data_planning` a data source is refused UNAVAILABLE. */
#ifndef P3MOD_MODPLAN_H
#define P3MOD_MODPLAN_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define MP_KEY_MAX 256
#define MP_ID_MAX 160
#define MP_VERSION_MAX 48
#define MP_LIST_MAX 8
#define MP_SOURCES_MAX 80
#define MP_SETTINGS_MAX 32
#define MP_CATALOGUE_MAX 16
#define MP_HEX 65
#define MP_PLAN_FORMAT 1
#define MP_DATA_FORMAT 1      /* the data records of a plan (`data 1 ...`): absent when no data source is selected, so such plans keep their bytes */
#define MP_PATCHES_MAX 4096   /* data patches per plan */
#define MP_CHOICES_MAX 64     /* recorded D4 picks per plan input */
#define MP_ROWKEY_MAX 64
#define MP_FIELD_MAX 32
#define MP_AT_MAX 96
#define MP_SCALE_MAX 1000000 /* |numerator| and |denominator| of one scale */

enum { MP_KIND_LEGACY = 1, MP_KIND_FILES = 2, MP_KIND_TEXTURES = 3, MP_KIND_RULES = 4, MP_KIND_DATA = 5 };
/* data patch operations (REVIEW 6.1: `.min/.max` are spelled atLeast/atMost) */
enum { MP_OP_SET = 1, MP_OP_ADD, MP_OP_SCALE, MP_OP_ATLEAST, MP_OP_ATMOST };
/* the gate's modes: Off (nothing armed), Manage (inspect only: the CLI), Legacy (the plan holds a trusted external build),
 * Checked (only admitted packages) */
enum { MP_MODE_OFF = 0, MP_MODE_MANAGE = 1, MP_MODE_LEGACY = 2, MP_MODE_CHECKED = 3 };

enum {
    MP_OK = 0,
    MP_ERR_INPUT,        /* malformed input (a key, an id, a hash) */
    MP_ERR_DUPLICATE_ID, /* two sources with one id */
    MP_ERR_ALIAS,        /* two files of one source that are one product (case / separator / container alias) */
    MP_ERR_MISSING,      /* a requirement is not selected */
    MP_ERR_INCOMPATIBLE, /* a declared incompatibility is selected */
    MP_ERR_CYCLE,        /* requires / after / before form a cycle */
    MP_ERR_LEGACY,       /* more than one trusted external build */
    MP_ERR_TEXTURES,     /* more texture packs than the renderer takes */
    MP_ERR_RULES,        /* more rules packages than the host takes */
    MP_ERR_PROVIDER,     /* a rules package names a provider or decision the catalogue does not have */
    MP_ERR_DECISION,     /* two rules packages own one decision */
    MP_ERR_PRODUCT,      /* a file layer replaces a product a rules package owns */
    MP_ERR_LIMIT,        /* too many sources / files */
    MP_ERR_LOCK,         /* the plan differs from the selected lock */
    MP_ERR_DRIFT,        /* (the gate) a source changed after it was planned */
    MP_ERR_SOURCE,       /* (the gate) a selected source cannot be read */
    MP_ERR_BOOT,         /* (the gate) two incomplete starts with this plan */
    /* data patches (A2; appended: the codes above keep their numbers) */
    MP_ERR_FIELD,        /* CONFLICT_FIELD: two data packages set one field to different values and no recorded pick matches */
    MP_ERR_DATA_KEY,     /* a row or field the schema does not offer for writing (unknown, read-only, alias, count, sentinel, unnamed, no row) */
    MP_ERR_DATA_VALUE,   /* a value, a scale or a bound the exact calculus refuses (range, overflow, zero denominator, crossed bounds) */
    MP_ERR_DATA_SEMANTIC,/* a merged row breaks a cross-field constraint of the schema */
    MP_ERR_DATA_STALE,   /* a patch made for other data: expected pristine value, schema or a recorded pick that no longer matches */
    MP_ERR_UNAVAILABLE,  /* a data patch this build cannot plan (no data planning, another scenario, new rows: zero allocatable) */
    MP_CODE_COUNT
};
const char *mp_code_name(int code);
const char *mp_kind_name(int kind);
const char *mp_mode_name(int mode);

typedef struct MpFile {
    char *key;       /* canonical product key (mp_canonical_key) */
    uint64_t size;
    char sha256[MP_HEX];
} MpFile;

/* one operation of a data package's typed patch IR (what `data/<table>.toml` and `data.luau` lower to: the D1 tool's job) */
typedef struct MpPatch {
    uint32_t serial;            /* the operation's serial inside its package (unique: a duplicate is refused) */
    char row[MP_ROWKEY_MAX];    /* the permanent row key of the schema (skill/agi), never a name or a number */
    char field[MP_FIELD_MAX];   /* the field (Power) */
    int op;                     /* MP_OP_* */
    int64_t value;              /* set / add / atLeast / atMost */
    int64_t num, den;           /* scale: num/den, den > 0 */
    int has_expect;
    int64_t expect;             /* the pristine value the author saw (a mismatch is DATA_STALE) */
    int exclusive;              /* an inseparable bundle: any other package touching the field conflicts */
    char at[MP_AT_MAX];         /* the source line in the package (data/skills.toml:3): support text, not content */
} MpPatch;

typedef struct MpSource {
    int kind;
    char id[MP_ID_MAX];
    char version[MP_VERSION_MAX];
    char label[MP_ID_MAX + 40]; /* for people: "the Aemulus output", "Reloaded-II mod x" (not serialized) */
    int rank;                    /* the selection order (lower first); equal ranks fall back to kind, then id */
    char requires[MP_LIST_MAX][MP_ID_MAX];
    int n_requires;
    char incompatible[MP_LIST_MAX][MP_ID_MAX];
    int n_incompatible;
    char after[MP_LIST_MAX][MP_ID_MAX];   /* load after these when they are selected */
    int n_after;
    char before[MP_LIST_MAX][MP_ID_MAX];  /* load before these when they are selected */
    int n_before;
    /* rules packages */
    char provider[64];
    char owns[256];       /* comma list of decisions */
    char observes[256];   /* comma list of events */
    char package_sha256[MP_HEX];
    /* whole files (legacy, files, textures) */
    MpFile *files;
    int n_files, cap_files;
    int malformed;                  /* files refused by mp_add_file (the source is refused as MP_ERR_INPUT) */
    char malformed_key[MP_KEY_MAX]; /* the first of them */
    /* data packages */
    MpPatch *patches;
    int n_patches, cap_patches;
} MpSource;

/* a pristine value read from the media at prepare (the gate / publisher); the planner never computes from anything else */
typedef struct MpPristine {
    char row[MP_ROWKEY_MAX];
    char field[MP_FIELD_MAX];
    int64_t value;
} MpPristine;

/* a recorded D4 pick (the lock): for this (row, field) and exactly this conflict set (digest), the value of `owner` wins */
typedef struct MpChoice {
    char row[MP_ROWKEY_MAX];
    char field[MP_FIELD_MAX];
    char digest[MP_HEX];
    char owner[MP_ID_MAX];
} MpChoice;

typedef struct MpSetting {
    char key[64];
    char value[128];
    int cosmetic; /* presentation only: not part of the content/rules closure */
} MpSetting;

/* the catalogue: which linked provider can own which decision, and which products (files) a decision owns */
typedef struct MpProviderDef {
    char id[64];
    char decisions[256]; /* comma list */
    char events[256];    /* comma list of what a package of it may observe (events and the `trace` diagnostic flag) */
    int fixture;         /* a test fixture (P3M_PROVIDER_FIXTURE): refused unless the input allows fixtures */
    int synthetic;       /* declared by a test input, not linked */
} MpProviderDef;
typedef struct MpDecisionDef {
    char name[64];
    char products[256]; /* comma list of product names */
} MpDecisionDef;
typedef struct MpProductDef {
    char name[64];
    char keys[512]; /* comma list of canonical keys: every logical alias of the product */
} MpProductDef;

typedef struct MpInput {
    char disc_id[32];          /* "SLUS-21621" */
    char disc_sha256[MP_HEX];  /* the executable's sha256, or "-" */
    MpSource *sources;
    int n_sources, cap_sources;
    MpSetting settings[MP_SETTINGS_MAX];
    int n_settings;
    MpProviderDef providers[MP_CATALOGUE_MAX];
    int n_providers;
    MpDecisionDef decisions[MP_CATALOGUE_MAX];
    int n_decisions;
    MpProductDef products[MP_CATALOGUE_MAX];
    int n_products;
    int max_legacy, max_textures, max_rules; /* what this build can arm; 0 = no limit (planning only) */
    int allow_fixtures;        /* 0 (default, a player run): a test fixture provider is refused PROVIDER */
    char lock[MP_HEX];         /* "" = no lock; else the plan sha256 the selection was locked to */
    /* data patches */
    int data_planning;         /* 0 (default, every game start until A3): a data source is refused UNAVAILABLE; 1: plan them (CLI, tests) */
    char scenario[16];         /* "journey" (the only scenario with a schema at this pin) */
    char data_schema[MP_HEX];  /* "" or the schema sha256 the patches were lowered against (another one is DATA_STALE) */
    MpPristine *pristine;
    int n_pristine, cap_pristine;
    MpChoice choices[MP_CHOICES_MAX];
    int n_choices;
} MpInput;

typedef struct MpPlan {
    int code;                 /* MP_OK or the first refusal in canonical order */
    char refusal[1024];       /* the reason, naming both packages */
    int mode;
    int order[MP_SOURCES_MAX]; /* indices into the input's sources, in load order */
    int n;
    char *canonical;          /* the full plan text (malloc) */
    size_t canonical_len;
    char *closure;            /* the content/rules closure text (malloc) */
    size_t closure_len;
    char plan_sha256[MP_HEX];
    char content_sha256[MP_HEX];
    int shared_keys;          /* files in more than one file layer */
    int identical_keys;       /* ... of them with the same bytes everywhere */
    /* data patches */
    int data_values;          /* (row, field) values the data patches resolve */
    int data_changed;         /* ... of them that differ from pristine */
    char conflict_row[MP_ROWKEY_MAX], conflict_field[MP_FIELD_MAX]; /* a CONFLICT_FIELD refusal: what the launcher asks the player to pick */
    char conflict_digest[MP_HEX];                                   /* ... and the conflict set a recorded pick must name */
} MpPlan;

/* The input: the built-in catalogue (the linked providers, the decisions and their products) and the default limits. The game's gate
 * replaces the provider rows by the ones of the build's linked registry (modgate.c p3gate_catalogue) and the gate test requires both to
 * be equal, so the CLI's `--input` corpus and a start plan against the same catalogue. */
void mp_input_init(MpInput *in);
void mp_input_free(MpInput *in);
MpSource *mp_add_source(MpInput *in, int kind, const char *id, const char *version);
/* Adds a file under its canonical key; 0, -1 for a malformed key or hash (the source is then refused as MP_ERR_INPUT). */
int mp_add_file(MpSource *s, const char *key, uint64_t size, const char *sha256);
int mp_add_setting(MpInput *in, const char *key, const char *value, int cosmetic);
/* appends to a comma-list field ("requires", "incompatible", "after", "before") */
int mp_add_relation(MpSource *s, const char *field, const char *id);
/* Data patches. mp_add_patch copies the patch (0, -1 malformed / out of memory: the source is then refused INPUT); mp_add_pristine records a
 * pristine value (0 / -1); mp_add_choice a recorded pick (0 / -1). mp_parse_patch_value: "60", "-2", "5/4" for a scale. */
int mp_add_patch(MpSource *s, const MpPatch *p);
int mp_add_pristine(MpInput *in, const char *row, const char *field, int64_t value);
int mp_add_choice(MpInput *in, const char *row, const char *field, const char *digest, const char *owner);
int mp_op_parse(const char *word);
const char *mp_op_name(int op);
/* the data schema built into this planner (modschema_table.inc): its sha256 and the decomp pin it was generated from */
const char *mp_schema_sha256(void);
const char *mp_schema_pin(void);

/* The canonical product key of a file path: '/'-separated, upper case, no "./", no leading '/', no ISO ";1" version, the CVM container
 * spelled as its folder ("BTL.CVM/X" and "BTL:X" are "BTL/X", "DATA.CVM" / "VOL:" are "DATA", "BGM.CVM" "BGM", "CDV:" the root).
 * Refuses "..", empty or control characters and anything over MP_KEY_MAX - 1. 0 / -1. */
int mp_canonical_key(const char *in, char *out, size_t cap);
/* An id: 1..159 of a-z A-Z 0-9 . - _ : + (Reloaded-II ModIds keep their case), no "..", no separators. 0 / -1. */
int mp_check_id(const char *id);

int mp_resolve(const MpInput *in, MpPlan *plan);
void mp_plan_free(MpPlan *plan);
/* `plan --explain`: what combined, in which order, which source wins each shared file and why, refusals naming both packages. */
void mp_explain(const MpInput *in, const MpPlan *plan, FILE *out);

/* The text input of the CLI and the corpus (format in tools/p3/tests/modplan/README.md). `expect` lines are returned in *expect
 * (may be NULL). 0, or -1 with the reason. */
int mp_parse_input(const char *text, MpInput *in, char *expect, size_t expect_cap, char *why, size_t why_cap);

/* sha256 hex of bytes (content_digest.c) */
void mp_sha256(const void *data, size_t size, char out[MP_HEX]);

#endif
