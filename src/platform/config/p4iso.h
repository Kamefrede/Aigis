/* The player's disc: where the game finds its files when started with no arguments (docs/platform/playing.md).
 *
 * The disc image is the player's own, named by P4PC_ISO, else by `iso` in the `[game]` section of orpheus.ini, else asked for with the system's file dialog
 * (the answer is checked by the disc check, src/platform/files/disc_check.h: a plain .iso of the US disc with SLUS_216.21 in its root, and is saved to orpheus.ini; what is wrong with a file that fails is said in a box). The game's executable is read from that disc
 * (SLUS_217.82, the PS2 boot file) and kept beside orpheus.ini (p4elf_cache.h: a copy is the disc's only when its SHA-256 is), so the player never handles it. Started with an executable path (every test and gate does),
 * nothing here runs. */
#ifndef P4PC_PLATFORM_CONFIG_P4ISO_H
#define P4PC_PLATFORM_CONFIG_P4ISO_H

#include <stddef.h>
#include "../files/disc_check.h"
#include "p4cfg.h"

/* Makes P4PC_ISO point at the player's disc (asking when it is not known) and writes the executable's path into elf (cap bytes). Returns 0, or -1 when there
 * is no usable disc (the reason has been shown to the player, in a box when there is a desktop, and on stderr). */
int p4iso_prepare(char *elf, size_t cap);

/* Desktop player run: stdout/stderr go to orpheus.log beside the INI; the previous run's log is kept as orpheus.prev.log (and as orpheus.unclean.log when it
 * did not end with the clean-exit line below), so a crash followed by a restart does not lose the crash's log. Windows also closes its console.
 * Linux names that path for native crash reports. Automated runs leave their runner's streams untouched. Call before anything prints. */
void p4iso_player_log(void);

/* The log file p4iso_player_log opened, or NULL (no player log: the streams are the runner's). */
const char *p4iso_log_path(void);

/* The line the player writes last when the run ends by itself (an atexit handler in src/platform/diag/p4diag.c); a log without it is an unclean end. */
#define P4_LOG_CLEAN_EXIT "p4diag: clean exit"

/* Moves the log at `path` ( .../orpheus.log, .../boot.log ) aside before a new run writes it: to .../orpheus.prev.log, replacing the one there, and, when the
 * old log lacks P4_LOG_CLEAN_EXIT, also to .../orpheus.unclean.log. No file, or an empty one, is not an error. Returns 0, or -1 when the old log could not
 * be moved (the caller then truncates it as before). */
int p4iso_rotate_log(const char *path);

/* The disc check (disc_check.h) of the file at `iso`: 0 when it is usable, else -1 with `report->message` saying what is wrong, in words for the player. */
int p4iso_check(const char *iso, P4DiscReport *report);

/* The executable's place on the disc image at `iso` (an ISO 9660 volume with SLUS_216.21 in its root): 0 with its byte offset and size in the image, or -1 when the image does not
 * pass the disc check. */
int p4iso_locate_elf(const char *iso, long long *offset, long long *size);

/* A launch by a mod manager (src/platform/files/mods_folder.h): logs what the command line said and, when it named a usable disc image, makes it
 * this run's disc (P4PC_ISO; orpheus.ini is not changed). Call after p4iso_player_log and before p4iso_prepare. */
struct P4ModsLaunch;
void p4iso_mods_launch(const struct P4ModsLaunch *launch);
/* The mods of a player run (docs/MODS.md) are selected by the mods gate (p3gate_select_launch: one selection for a start and for
 * `--orpheus-mods check|plan`; a mods folder that is or holds Orpheus's own folders refuses the whole set there). This writes the log lines
 * and tells the player once about mods that cannot fully work here. */
/* After p3gate_resolve: tells the player once that the mod was copied without Aemulus's Build. */
void p4iso_mods_loose_voices(void);
void p4iso_mods_notices(const char *mods, const char *reloaded, int started_by_reloaded);


#endif
