/* p3script: the restricted deterministic Luau profile for gameplay mod scripts (lane the interpreter work = order 1 B1 + E1;
 * DESIGN-v2 §2.4, REVIEW §3.1 "determinism is a runtime property, not a lint", owner decisions D5 and N1).
 * Prototype host: one Luau VM per mod (Luau 0.744 built with LUAU_P3_PROFILE, third_party/luau_patches/0002), no game
 * hooks (B2/B3 bind it later). Not linked into the game. docs/p3/MODAPI-SCRIPT.md describes the profile.
 *
 *  - Admission = check + compile + run, all in-process: p3s_mod_load runs the checker (refusals in plain English naming
 *    mod/file/line) and the VM boundary enforces the same rules (removed libraries are absent, not hidden).
 *  - Numbers: IEEE binary64 with deterministic parse/print/rounding (p3num.h); `^`, libm functions, float formats refused.
 *  - Iteration: lists only (1..n) and Data.SortedPairs; pairs/next refused; a map loop is a runtime error.
 *  - Randomness: Random streams v1 (SHA-256 over the run seed, mod id, stream name and a counter); never the game RNG.
 *  - Budgets: VM instructions and logical work units metered inside the interpreter, per call; a stop is sticky (pcall
 *    cannot swallow it) and stops the whole mod at the next safe point (p3s_safe_point), with its hard dependents.
 *  - Stateless: after the module has loaded it is sealed: globals and captured variables can't change, module tables are
 *    frozen. Rules (rule = 1) additionally can't draw random numbers. */
#ifndef P3SCRIPT_H
#define P3SCRIPT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct P3sHost P3sHost;
typedef struct P3sMod P3sMod;

typedef void (*P3sSink)(void *ud, const char *line);

typedef struct P3sLimits {
    int64_t load_steps, load_work; /* start-up: running the module body */
    int64_t call_steps, call_work; /* every callback / rule call */
    size_t heap_bytes;             /* real allocator bytes: exceeding it is an infrastructure stop, never a branch */
} P3sLimits;

enum {
    P3S_OK = 0,
    P3S_CHECK = 1,   /* refused by the checker (nothing ran) */
    P3S_ERROR = 2,   /* the script raised an error */
    P3S_BUDGET = 3,  /* the script ran out of steps or work */
    P3S_STOPPED = 4, /* the mod was already poisoned/stopped: nothing ran */
    P3S_INFRA = 5    /* the real memory cap was hit (infrastructure stop) */
};

enum { P3S_NUMBERS_DECIMAL = 0, P3S_NUMBERS_INTEGER = 1 };

P3sHost *p3s_host_new(P3sSink sink, void *ud);
void p3s_host_free(P3sHost *host);
/* Number profile of every mod loaded afterwards: decimals (N1 proven) or the integer-only fallback. */
void p3s_host_set_numbers(P3sHost *host, int numbers);

/* The checker alone (the `check` tool): every refusal as "<file>:<line>: <text>" to diag. Returns the count. */
int p3s_check(const char *file, const char *source, size_t len, int numbers, P3sSink diag, void *ud);

/* Load a mod: check, compile, run the module body under load limits, seal. Always returns a mod (status says how it
 * went; a failed load leaves the mod poisoned). display = the name players see ("Moon Tracker"). */
P3sMod *p3s_mod_load(P3sHost *host, const char *mod_id, const char *display, uint64_t run_seed, const P3sLimits *limits,
                     const char *file, const char *source, size_t len);
/* A hard dependency: when `on` stops, `dependent` stops at the same safe point. */
void p3s_mod_depends(P3sMod *dependent, P3sMod *on);

/* Call global function fn with numeric args. rule = 1 runs it as a rule (no random draws). On P3S_OK, *ret holds the
 * first result when it is a number (*has_ret = 1). */
int p3s_call(P3sMod *mod, const char *fn, const double *args, int nargs, int rule, double *ret, int *has_ret);

int p3s_mod_status(const P3sMod *mod);        /* status of the last load/call */
const char *p3s_mod_message(const P3sMod *mod); /* the player-facing text of the stop, "" when running */
int p3s_mod_running(const P3sMod *mod);       /* 1 = callbacks are dispatched; 0 = poisoned or stopped */
int64_t p3s_mod_last_steps(const P3sMod *mod); /* steps used by the last load/call */
int64_t p3s_mod_last_work(const P3sMod *mod);
uint64_t p3s_mod_stream_counter(const P3sMod *mod, const char *name); /* draws so far (for saves/tests) */

/* The safe point (barrier): poisoned mods become stopped, their hard dependents too (transitively); each stop is
 * reported once through the host sink as the player-facing text. Returns how many mods stopped here. */
int p3s_safe_point(P3sHost *host);

/* Stream v1 word (A v1 §7): the first little-endian 32-bit word of SHA-256(LP("p3.stream/1") LP(LE64 seed) LP(mod id)
 * LP(name) LE64(counter)), LP(x) = LE32(len) x. */
uint32_t p3s_stream_word(uint64_t seed, const char *mod_id, const char *name, uint64_t counter);

/* Test hook (the harness only, never a game build): mods loaded afterwards get a global TestHash(v) that feeds v into two
 * SHA-256 digests: canonical (every NaN = 0x7FF8000000000000) and raw bits. */
void p3s_host_enable_test_hash(P3sHost *host);
void p3s_mod_test_hash(const P3sMod *mod, char canon[65], char raw[65]);

/* SHA-256 hex of the bytecode p3s_mod_load actually compiled and loaded for this mod ("" when the checker refused it). */
void p3s_mod_bytecode_digest(const P3sMod *mod, char hex[65]);

/* SHA-256 hex of the bytecode the profile compiles from this source ("" + message on a compile error). */
void p3s_bytecode_digest(const char *source, size_t len, char hex[65]);

#ifdef __cplusplus
}
#endif
#endif
