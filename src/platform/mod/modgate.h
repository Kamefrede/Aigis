/* The mods gate: ONE admission point and ONE off switch for every kind of mod (docs/MODS.md "One switch for all mods",
 * docs/p3/MODAPI.md "The launch plan").
 *
 * Kinds: an Aemulus output folder (legacy: one trusted external build), Reloaded-II's enabled mods (whole-file packages), a texture
 * pack folder (presentation only) and a rules package (the mod API, linked providers only). Each is still SELECTED where it was
 * (command line, environment, [mods] in orpheus.ini, a launch by Aemulus or Reloaded-II); nothing is ARMED except through here:
 *
 *   p3gate_begin    first thing in main(), before any argument, setting or folder is looked at: safe mode (--safe-mode or
 *                   P4PC_SAFE_MODE=1) clears every selector, the inherited environment included, so the run is the plain game
 *                   whatever is set; it also installs the guard of the file layers (they register nothing the gate did not arm).
 *   p3gate_resolve  after the selection, before the file system mounts and before the mod API boots: RESOLVE BEFORE MOUNT. Scans and
 *                   hashes every selected source, resolves one immutable launch plan (modplan.h), refuses the whole set or arms the whole
 *                   set. A refusal (a bad selection, a conflict, two unfinished starts with this plan) arms NOTHING: no legacy layer is
 *                   left behind a rejected rules package. Nothing selected: Off, it returns after a few getenv()s, reads and writes nothing.
 *   p3gate_after_rules  after p3mod_boot(): a rules package the host refused disarms every other source too.
 *
 * While armed, every file a layer serves is checked against the plan before its bytes are used (size, modification and change
 * times frozen with the sha256): a file changed by another Aemulus Build or a mod update mid-run stops the game with a message
 * instead of playing bytes the plan does not describe.
 *
 * A texture pack (presentation only, outside the content hash) is admitted by file identity alone: size, modification time and change time
 * (creation time on Windows), never a read of its bytes at the start (P3HD: ~5,400 files, 4.4 GB). Its guard runs on the texture worker
 * threads: a refused file is refused at once and the stop is posted to the game thread, which stops at its next frame (p3gate_poll). */
#ifndef P3MOD_MODGATE_H
#define P3MOD_MODGATE_H

#include <stddef.h>

#include "modplan.h"

/* Safe mode and the guard. Returns the argument count after removing --safe-mode (argv is compacted in place). */
int p3gate_begin(int argc, char **argv);
int p3gate_safe(void);

/* ---- the launch: who started this process decides which profiles a request may get (docs/p3/MODAPI-CONTRACTS.md 2.1) ----
 *
 * The profile is a REQUEST (P4PC_MODS_PROFILE); it is never inferred from ambient settings (an SDL driver, a custom config, a test switch).
 *   player  the default, and the only profile of a launch by a mod manager (--mods, Aemulus's PCSX2 arguments, Reloaded-II) or of an
 *           unknown launch.
 *   dev     explicit opt-in (P4PC_MODS_PROFILE=dev) on a plain or explicit-executable launch; its saves are ISOLATED: never the player's
 *           ordinary memory card folder (P4PC_SAVE_DIR is moved to <settings folder>/save-dev when it is unset or is the ordinary one).
 *   proof   a private proof capability only the harness creates (never in a release): P4PC_MODS_PROOF names a file whose text is exactly
 *             orpheus-proof-capability 1\nsave <P4PC_SAVE_DIR>\n
 *           on a plain launch, with that scratch save folder isolated from the ordinary one. The capability is consumed: the variable is
 *           cleared at once, so a child or a restart never inherits it.
 * A request the launch cannot have refuses the WHOLE set (no mod is armed), with the reason. */
enum {
    P3GATE_LAUNCH_UNKNOWN = 0, /* never told: player only */
    P3GATE_LAUNCH_PLAIN = 1,   /* no arguments (a player's start, or the harness's) */
    P3GATE_LAUNCH_ELF = 2,     /* an explicit game executable on the command line */
    P3GATE_LAUNCH_MODS = 3,    /* --mods FOLDER */
    P3GATE_LAUNCH_PCSX2 = 4,   /* PCSX2's arguments (Aemulus) */
    P3GATE_LAUNCH_RELOADED = 5,/* --reloaded, or started by Reloaded-II's launcher */
    P3GATE_LAUNCH_CLI = 6      /* --orpheus-mods check|plan (inspection: arms nothing) */
};
void p3gate_set_launch(int kind);
const char *p3gate_launch_name(int kind);

typedef struct P3GateLaunchFacts {
    int launch;                 /* P3GATE_LAUNCH_* */
    const char *request;        /* P4PC_MODS_PROFILE (NULL or "" = player) */
    const char *proof;          /* P4PC_MODS_PROOF: the capability file (NULL = none) */
    const char *save_dir;       /* P4PC_SAVE_DIR (NULL = unset) */
    const char *ordinary[2];    /* the player's ordinary memory card folders (NULL = unknown) */
} P3GateLaunchFacts;
/* The pure decision (exposed for the tests). Returns the profile bit (1 player, 2 dev, 4 proof) or 0 with the reason; *dev_saves is set to 1
 * when a dev run needs its saves moved off the ordinary folder. */
unsigned p3gate_classify(const P3GateLaunchFacts *facts, int *dev_saves, char *why, size_t why_cap);

/* ---- the selection: ONE normalized set of selectors, the same for a start and for `--orpheus-mods check|plan` ----
 *
 * Precedence (docs/MODS.md): a launch by Reloaded-II = its mods, no folder; a launch with a folder (--mods, Aemulus) = that folder, and
 * Reloaded-II only when the command line asks for it too; started by Reloaded-II's launcher = no folder, Reloaded-II from the settings or
 * "auto"; otherwise [mods] folder / reloaded (the environment first, then orpheus.ini). Texture pack: --textures, else P4PC_TEXTURE_PACK, else
 * P4PC_TEXTURE_REPLACE, else [textures] pack. Safe mode: nothing. */
typedef struct P3GateSelectIn {
    int safe;
    int launch;                /* P3GATE_LAUNCH_* (MODS/PCSX2/RELOADED: the launch fields below are the command line's) */
    const char *launch_mods;   /* the folder of --mods / -elf ("" none) */
    const char *launch_reloaded; /* --reloaded[=WHERE] ("" not asked) */
    int started_by_reloaded;   /* Reloaded-II's launcher started this process (no arguments) */
    const char *cli_textures;  /* --textures FOLDER (NULL none) */
    const char *cfg_mods, *cfg_reloaded; /* mods.folder / mods.reloaded (the environment first, then the ini on desktop) */
    const char *env_texture_pack, *env_texture_replace; /* P4PC_TEXTURE_PACK, P4PC_TEXTURE_REPLACE (the prototype's name) */
    const char *ini_textures;  /* [textures] pack */
} P3GateSelectIn;
typedef struct P3GateSelection {
    char mods[1024], reloaded[1024], textures[1024];
} P3GateSelection;
void p3gate_select(const P3GateSelectIn *in, P3GateSelection *out);
/* THE selection of a start and of the CLI alike: gathers the inputs (the settings file is loaded first: read-only = never created, for the
 * CLI), selects (p3gate_select), records the launch kind (p3gate_set_launch) and applies the selection (p3gate_apply_selection). `launch`
 * NULL = no mods arguments; kind = P3GATE_LAUNCH_PLAIN / ELF for such a start. Returns 0, or -1 (the error is recorded: the gate refuses). */
struct P4ModsLaunch;
int p3gate_select_launch(int kind, const struct P4ModsLaunch *launch, const char *cli_textures, int readonly, P3GateSelection *out);
/* Writes the selection to the selectors the gate reads (P4PC_MODS_DIR, P4PC_RELOADED, P4PC_TEXTURE_PACK; P4PC_TEXTURE_REPLACE cleared).
 * 0, or -1 when the environment could not be set (the gate then refuses the whole set). */
int p3gate_apply_selection(const P3GateSelection *sel);
/* A selection the launch could not honour (a mods folder that is Orpheus's own folder, ...): the gate refuses the WHOLE set with this
 * reason instead of starting with the rest. */
void p3gate_selection_error(const char *why);
/* The Vita's mod folder: `chosen` ([mods] folder), else `mods` in the settings folder, or the one folder inside it that holds the mod. "" = no mod. */
void p3gate_vita_folder(const char *chosen, const char *settings_dir, char *out);
/* After p3gate_resolve: what to tell a player whose mod holds loose voices the game never asks for, or NULL. */
const char *p3gate_loose_voices_notice(void);

/* ---- why nothing is armed: distinct reasons, never three ways of saying "fine" ---- */
enum { P3GATE_STATE_OFF = 0, P3GATE_STATE_SAFE = 1, P3GATE_STATE_REFUSED = 2, P3GATE_STATE_ARMED = 3, P3GATE_STATE_EMPTY = 4 };
int p3gate_state(void);
const char *p3gate_state_name(int state);

/* ---- the mount fence (sceCdInit) ----
 * The file layers are indexed ONCE, when the plan is made (the gate's scan): the layers that mount are those very indices. At the mount
 * p3gate_commit_mount() checks the mounted set (every planned layer, in plan order, with the planned keys and sizes: its sha256 must be the
 * plan's) and writes the admission receipt (state folder, admission.txt): the plan, the profile, the launch, the mounted set and the
 * texture pack's start. Any difference: the game stops with a message before the game reads a file. */
int p3gate_commit_mount(int mounted_layers);
/* The texture pack's readers (src/render/p4gl_texpack.c): the planned pack folder (NULL: no pack this run, whatever the environment says),
 * and their start (a pack that cannot start is shown as the original textures; the receipt says so). */
const char *p3gate_texture_root(void);
void p3gate_texture_started(int on, const char *why);
/* The plan of this run. elf_path: the game executable read from the disc (its sha256 is the disc profile). Returns the mode
 * (MP_MODE_OFF when nothing is armed). */
int p3gate_resolve(const char *elf_path);
void p3gate_after_rules(void);
int p3gate_mode(void);
int p3gate_armed(void);
const MpPlan *p3gate_plan(void);

/* The planner catalogue of this build: replaces in's provider rows by the linked registry's (no-op without P3_MODAPI). Returns the
 * provider count. The gate test requires it to equal mp_input_init's static rows (the CLI corpus plans against those). */
int p3gate_catalogue(MpInput *in);

/* The texture pack's per-file check (p4gl_texreplace.c through p4gl_texreplace_guard): 0 = the file is the planned one. */
int p3gate_texture_file(const char *path);
/* The game thread, once a frame (through p4gl_texreplace_guard_poll): acts on a stop the texture guard posted from another thread. */
void p3gate_poll(void);

/* `p3pc --orpheus-mods check|plan [--explain] ...` (Manage: inspect the selection without arming anything). Returns the exit
 * status, or -1 when argv is not this command. */
int p3gate_cli(int argc, char **argv);

/* The boot record (exposed for the tests): `starts` counts the starts of one plan that have not reached BOOT_FLIPS frames. Before
 * arming: 1 = refuse (two unfinished starts with this plan; the record is reset so that the next start tries again), 0 = go. */
#define P3GATE_BOOT_FLIPS 600
#define P3GATE_BOOT_TRIES 2
int p3gate_boot_check(const char *state_dir, const char *plan_sha256);
void p3gate_boot_done(const char *state_dir, const char *plan_sha256);

#endif
