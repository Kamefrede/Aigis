/* The mods folder: a folder of loose game files laid out like an Aemulus Package Manager build for Persona 3 FES (DATA/, BTL/, BGM/ and the
 * disc root), read natively as one read-only VFS layer between the disc and the developer override directory. Player guide docs/MODS.md,
 * developer contract docs/p3/MODS-FILES.md. With no folder selected nothing here runs and the VFS is exactly the one without this file. */
#ifndef P4PC_PLATFORM_FILES_MODS_FOLDER_H
#define P4PC_PLATFORM_FILES_MODS_FOLDER_H

#include <stddef.h>

#include "p4pc/os.h"

#define P4MODS_PATH_MAX 1024
#define P4MODS_LAYERS_MAX 64 /* read-only mod layers (vfs.c holds 64 and the developer's override directory) */

/* What the command line asked for. `kind` is P4MODS_LAUNCH_NONE for every launch this file does not own (no arguments, an ELF path,
 * --help, --import-save ...): the loader then does what it did before. */
enum { P4MODS_LAUNCH_NONE = 0, P4MODS_LAUNCH_PCSX2 = 1, P4MODS_LAUNCH_MODS = 2, P4MODS_LAUNCH_RELOADED = 3 };
typedef struct P4ModsLaunch {
    int kind;
    char mods[P4MODS_PATH_MAX]; /* the mods folder ("" = none named) */
    char iso[P4MODS_PATH_MAX];  /* a disc image named on the command line ("" = none) */
    char elf[P4MODS_PATH_MAX];  /* PCSX2's -elf / --elf= argument as given ("" = none) */
    char reloaded[P4MODS_PATH_MAX]; /* --reloaded[=WHERE]: Reloaded-II's setup ("auto" for the bare option, "" = not asked; reloaded.h) */
    int ignored;                /* PCSX2 options that mean nothing here (-nogui, -fastboot, ...) */
    char error[256];            /* set when the arguments look like a PCSX2 launch but cannot be used */
} P4ModsLaunch;

/* Parses the arguments the way PCSX2 would and the way stock Aemulus passes them (docs/p3/MODS-FILES.md "What Aemulus passes"):
 *   PCSX2 (Qt) form:   -nogui -elf "<dir>\SLUS_216.21.ELF" -fastboot -- "<disc>.iso"
 *   PCSX2 1.6 form:    --nogui --elf="<dir>\SLUS_216.21.ELF" ["<disc>.iso"]
 *   Orpheus form:      --mods "<folder>" ["<disc>.iso"]
 *   Reloaded-II:       --reloaded[=<where>] ["<disc>.iso"]   (the mods enabled for Orpheus in Reloaded-II; src/platform/files/reloaded.h)
 * For a PCSX2 launch the mods folder is the folder holding the -elf file (Aemulus's output folder). Pure: no file access, no logging.
 * Returns the kind (out->kind); P4MODS_LAUNCH_NONE leaves the launch to the loader as before. */
int p4mods_parse_args(int argc, char **argv, P4ModsLaunch *out);
/* The same on this process's own command line: on Windows the UTF-8 form of GetCommandLineW (argv is in the ANSI code page there and
 * cannot name every folder), elsewhere argv. */
int p4mods_launch_args(int argc, char **argv, P4ModsLaunch *out);

/* Before the VFS mounts (sceCdInit): when P4PC_MODS_DIR names a folder, index it (every regular file and folder, matched without regard
 * to case, the Aemulus ELF/ISO at its top left out) and register it as the "mods" layer; then, when P4PC_RELOADED asks for Reloaded-II's
 * mods (reloaded.h), one layer per mod with game files, in Reloaded-II's load order (later wins), all or none. 0 when there is nothing to do
 * or it is registered; -1 when the folder is named but unusable (logged; the game then starts without it). */
int p4mods_register(void);
/* After the mount: the logged list of what the folder replaces or adds (one line per file, in orpheus.log; nothing on screen). */
void p4mods_report(void);
/* Number of files the registered layers hold (0 = no mods layer). */
int p4mods_file_count(void);
/* Whether a mounted mod layer holds this file of DATA.CVM ("OPED/OP_TITLE.BIN": upper case, '/', without DATA/; a layer may name it with or without). */
int p4mods_replaces_data(const char *key);
/* Number of registered mod layers (the mods folder and each Reloaded-II mod with game files). */
int p4mods_layer_count(void);

/* Whether `mods` is `protected_dir` or holds it (case-insensitive on Windows, separators either way). Aemulus empties its output folder
 * when it builds, so a mods folder must never be, or contain, Orpheus's own data or install folder; a folder inside them is fine. */
int p4mods_overlaps(const char *mods, const char *protected_dir);

/* Aemulus packages whose effect Orpheus cannot reproduce: PCSX2 code patches (.pnach in cheats/ or cheats_ws/ or at the package's top),
 * PCSX2 texture replacements (texture_override/), and IRX modules in the mods folder. Looks for Aemulus (Config/Config.xml) in the current
 * folder, then (Windows) in the folder of the program that started this one, reads the selected Persona 3 FES loadout and checks its enabled
 * packages. Writes a plain-language message (empty when there is nothing to say) and returns the number of packages named. */
int p4mods_aemulus_notice(const char *mods_dir, char *message, size_t cap);

/* ---- the gate (src/platform/mod/modgate.h): additive; with no guard set everything above works as before ---- */

/* Indexes `dir` exactly as a layer would be indexed (the same files left out, the same case collisions resolved) and visits every file:
 * its canonical key, its host spelling relative to `dir` and its facts from the listing. `package`/`folders_only` as for a Reloaded-II mod (1/1 = an Aemulus
 * package at the mod's top). 0, or -1 when the folder cannot be read. Registers nothing. */
typedef void (*P4ModsVisit)(const char *key, const char *relative, const P4OSEntryFacts *facts, void *user);
int p4mods_scan(const char *dir, int package, int folders_only, P4ModsVisit visit, void *user);

/* The launch plan's guard. armed: 0 = register no layer at all. layer: called for each layer before it joins the VFS, in mount order
 * (position 0, 1, ...) with its files; nonzero refuses the mount (the gate stops the game). open: called the first time and every later
 * time the game resolves a file of a layer, with the file's host path; nonzero = the file is not the planned one (the gate stops).
 * commit: called once after the mount with the number of layers that joined the VFS (-1: the set could not be mounted whole, nothing
 * joined); nonzero = not the plan's set (the gate stops the game).
 *
 * With a guard set, p4mods_register mounts the STAGED layers only (p4mods_stage: the indices the gate planned, never a second scan of the
 * folders), all of them or none. */
typedef struct P4ModsGuard {
    int (*armed)(void *user);
    int (*layer)(const char *provider, int position, int files, const char *const *keys, const long long *sizes, void *user);
    int (*open)(const char *provider, const char *key, const char *host_path, void *user);
    int (*commit)(int layers, void *user);
    void *user;
} P4ModsGuard;
void p4mods_set_guard(const P4ModsGuard *guard);

/* The gate's staging: indexes `dir` like p4mods_scan, visits every file, and KEEPS the index as the next staged layer (mount position =
 * the number staged before it). 0, or -1 (folder unusable, too many layers, out of memory: nothing staged for it). */
int p4mods_stage(const char *dir, const char *label, const char *provider, int package, int folders_only, P4ModsVisit visit, void *user);
/* Drops every staged layer that has not been mounted (a refused plan). */
void p4mods_unstage_all(void);
int p4mods_staged_count(void);
/* The sha256 of a set of layers in the gate's canonical form ("orpheus-mount-set 1", then per layer its position, provider and file count, then
 * every file's key and size in key order): of the mounted layers (mounted = 1) or of the staged ones. 0, or -1. */
int p4mods_set_digest(int mounted, char out[65]);

#endif
