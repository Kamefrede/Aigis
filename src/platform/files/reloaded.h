/* Reloaded-II as a mod manager for Orpheus: Orpheus reads Reloaded-II's own setup (its settings file, the application it set up for Orpheus with
 * the enabled mods in their order, and each mod's ModConfig.json) and plays the enabled mods' Persona 3 FES files through the mods folder layer
 * (mods_folder.h), one read-only layer per mod. Nothing of Reloaded runs in Orpheus: no injection, no Reloaded code, no mod code (DLLs).
 * Player guide docs/MODS.md ("Reloaded-II"), contract docs/p3/MODS-FILES.md ("Reloaded-II").
 *
 * Where the setup is (P4PC_RELOADED, `reloaded` under [mods], --reloaded[=WHERE], or a launch from Reloaded-II itself):
 *   "auto" / "1"           Windows: %APPDATA%\Reloaded-Mod-Loader-II\ReloadedII.json. Elsewhere: the Wine prefixes $WINEPREFIX, ~/.wine and
 *                          Steam's Proton prefixes (compatdata/<id>/pfx), each at drive_c/users/<user>/AppData/Roaming/Reloaded-Mod-Loader-II.
 *   a ReloadedII.json      that file;
 *   a folder               holding ReloadedII.json (Reloaded's settings folder), or Reloaded-II.exe with Apps/ and Mods/ (its program folder), or
 *                          a Wine prefix (holding drive_c).
 * Windows paths inside the files (C:\..., Z:\home\...) are mapped through the prefix's dosdevices on Linux.
 *
 * Which application: the one whose AppLocation is this program; else P4PC_RELOADED_APP / `reloaded_app` under [mods] (an AppId); else the one
 * AppId of p3pc.exe / p3pc (the name Reloaded-II gives an application it adds from this program). Its EnabledMods, in that order, plus the mods they
 * require (ModDependencies), sorted the way Reloaded-II's loader sorts them (a mod after what it requires). Later mods win, as in Reloaded-II
 * ("the mod lower in the list takes priority"). A mod's game files are its P3F/ folder (laid out like an Aemulus package: BTL/, DATA/, BGM/ ...);
 * a mod with no P3F/ but a Package.xml at its top is read as an Aemulus package (its folders, not its top-level files). */
#ifndef P4PC_PLATFORM_FILES_RELOADED_H
#define P4PC_PLATFORM_FILES_RELOADED_H

#include <stddef.h>

#include "mods_folder.h"

#define P4RL_MODS_MAX 62 /* the VFS holds 64 mod layers and the developer's; one is kept for an Aemulus mods folder */
#define P4RL_ID_MAX 160
#define P4RL_DATA_DIR "P3F"

enum {
    P4RL_OFF = 0,      /* not asked for: nothing is read, nothing registered */
    P4RL_READY = 1,    /* the mods below are the set to play (possibly none) */
    P4RL_REFUSED = 2,  /* asked for, but the set cannot be played as Reloaded-II would (see message): the game starts without Reloaded-II's mods */
};

typedef struct P4ReloadedMod {
    char id[P4RL_ID_MAX];
    char name[P4RL_ID_MAX];
    char version[48];
    char dir[P4MODS_PATH_MAX];  /* the mod's folder (holds ModConfig.json) */
    char data[P4MODS_PATH_MAX]; /* its game files: dir/P3F, or dir itself for an Aemulus package; "" = none */
    int package_root;           /* data is the mod folder itself (Aemulus package): only its folders count */
    int code;                   /* it names a DLL (a Reloaded code mod): that part cannot run here */
    int required_only;          /* not enabled itself: loaded because an enabled mod requires it (Reloaded-II does the same) */
    int other_app;              /* its SupportedAppId names applications, none of them this one */
    char aemulus_only[200];     /* parts only Aemulus's Build or PCSX2 can use (".pnach code patch, tblpatches"), "" = none */
} P4ReloadedMod;

typedef struct P4ReloadedPlan {
    int state;
    char config[P4MODS_PATH_MAX];  /* the ReloadedII.json that was read */
    char prefix[P4MODS_PATH_MAX];  /* the Wine prefix it lives in ("" on Windows / none) */
    char apps[P4MODS_PATH_MAX];    /* Reloaded-II's Apps and Mods folders (host paths) */
    char mods_dir[P4MODS_PATH_MAX];
    char app_id[P4RL_ID_MAX];      /* the application used */
    int enabled;                   /* EnabledMods entries of that application */
    int count;                     /* mods in load order (later wins) */
    P4ReloadedMod mods[P4RL_MODS_MAX];
    char message[2048];            /* why the state is what it is (REFUSED), or "" */
} P4ReloadedPlan;

/* Builds the plan from `where` (see above; NULL or "" = off), an AppId override (NULL/"" = none) and the path of the running program (NULL/""
 * = unknown). Reads files only; never writes. Logs nothing. Returns plan->state. */
int p4reloaded_plan_build(const char *where, const char *app_id, const char *self_exe, P4ReloadedPlan *plan);

/* The run's plan, built once from P4PC_RELOADED and P4PC_RELOADED_APP (this program's own path from the OS), and logged (`p3pc: reloaded: ...`). */
const P4ReloadedPlan *p4reloaded_plan(void);

/* A plain-language message for the player about the plan (refused, mods with code that cannot run, Aemulus-only parts, a missing app), or ""
 * when there is nothing to say. Returns the number of mods named (or 1 for a refused / unusable setup). */
int p4reloaded_notice(const P4ReloadedPlan *plan, char *message, size_t cap);

/* Whether this process was started by Reloaded-II's launcher (Windows: the parent process is Reloaded-II.exe). 0 elsewhere. */
int p4reloaded_started_by_reloaded(void);
/* Whether Reloaded-II's loader was injected into this process (its application lacks "Don't Inject Loader"; Windows only). */
int p4reloaded_injected(void);

#endif
