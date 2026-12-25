/* Entry point for p3pc. Loads the retail SLUS_216.21 image (src/image.c), patches it, and enters the game through p4pc_start
 * (src/crt.c). Izanagi's loader also started Golden mode, the mod host and the battle simulator; none of those
 * exist here. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <SDL3/SDL.h>

#include "p4pc/build_id.h"
#include "p4pc/content.h"
#include "p4pc/crt.h"
#include "p4pc/game_profile.h"
#include "p4pc/image.h"
#include "p4pc/os.h"
#include "p4pc/program_variant.h"
#include "p4pc/save_import.h"
#include "p4pc/settings.h"
#include "platform/config/p4cfg.h"
#include "platform/diag/p4diag.h"
#include "platform/diag/p4latency.h"
#include "render/p4gl_texpack.h"
#include "platform/files/mods_folder.h"
#include "platform/files/reloaded.h"
#include "platform/mod/modgate.h"
#ifdef __vita__
#include "platform/vita/env_vita.h"
#include "platform/vita/message_vita.h"
#endif

#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__vita__)
#include "platform/config/p4iso.h"
#define P4PC_PLAYER_DISC 1
#endif

#ifdef __ANDROID__
/* SDL's activity starts SDL_main (src/platform/android/android_main.c), which runs the loader on a thread with a large stack; the launcher picked the disc image. */
#define main p4pc_main
#endif

static int usage(const char *argv0)
{
    static const char *const rows[][2] = {
        {"", "play; the first run asks for your disc image"},
        {"<" P4_GAME_ELF ">", "start from an extracted game executable instead"},
        {"--mods FOLDER [DISC.iso]", "play with the loose-file mods in FOLDER (an Aemulus output folder)"},
        {"--reloaded[=WHERE] [DISC.iso]", "play with the mods enabled for Orpheus in Reloaded-II (docs/other-platforms.md)"},
        {"-elf FOLDER/x.elf [-- DISC.iso]", "what Aemulus passes: FOLDER is the mods folder (docs/other-platforms.md)"},
        {"--safe-mode [...]", "start with every mod off, whatever selects one (docs/other-platforms.md)"},
        {"--orpheus-mods check|plan [--explain]", "inspect the mods a start would use, arm nothing (docs/other-platforms.md)"},
        {"--import-save FILE_OR_FOLDER [--slot N]", "copy a PS2 save into the game's memory card"},
        {"--textures FOLDER", "play with the HD texture pack in FOLDER (docs/other-platforms.md)"},
        {"--convert-textures FOLDER [--astc]", "convert a PCSX2 texture pack once, without playing"},
        {"--texture-dump FOLDER [...]", "play, and save each texture the game shows as a PNG in FOLDER (docs/other-platforms.md)"},
        {"--version", "print the release and the commit this build came from"},
        {"--help", "this text"},
    };
    const char *program = argv0 != NULL && *argv0 ? argv0 : "p3pc";

    for (const char *p = program; *p; p++) {
        if (*p == '/' || *p == '\\') program = p + 1;
    }
    fprintf(stdout, "%s: %s (%s) on PC, played from your own disc image.\n\nusage:\n", "Orpheus", P4_GAME_TITLE, P4_GAME_REGION);
    for (size_t i = 0; i < sizeof rows / sizeof rows[0]; i++) {
        fprintf(stdout, "  %s %-40s %s\n", program, rows[i][0], rows[i][1]);
    }
    fprintf(stdout, "\nThe disc image is `iso` under [game] in orpheus.ini (or the P4PC_ISO environment variable).\n");
    return 0;
}

/* arg is one of the spellings. A byte loop: the game's own strcmp is the retail one, not for port startup. */
static int arg_is(const char *arg, const char *const *spellings, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const char *a = arg, *b = spellings[i];
        while (*a != '\0' && *a == *b) {
            a++;
            b++;
        }
        if (*a == *b) return 1;
    }
    return 0;
}

static int is_help(const char *arg)
{
    static const char *const spellings[] = {"--help", "-h", "/?"};

    return arg_is(arg, spellings, sizeof spellings / sizeof spellings[0]);
}

static int is_version(const char *arg)
{
    static const char *const spellings[] = {"--version", "-V"};

    return arg_is(arg, spellings, sizeof spellings / sizeof spellings[0]);
}

/* The release and the commit this build came from (the same words as the first line of orpheus.log and a bug report need). */
static int print_version(void)
{
    const char *release = p4_build_version();

    fprintf(stdout, "Orpheus %s (commit %s)\n", release != NULL && release[0] != '\0' ? release : "(a build between releases)", p4_build_id());
    return 0;
}

static int is_orpheus_mods(const char *arg)
{
    static const char *const spellings[] = {"--orpheus-mods"};

    return arg_is(arg, spellings, sizeof spellings / sizeof spellings[0]);
}

static int is_import_save(const char *arg)
{
    static const char *const spellings[] = {"--import-save", "--convert-textures"};

    return arg_is(arg, spellings, sizeof spellings / sizeof spellings[0]);
}

/* `--textures FOLDER` (first, after --safe-mode): the texture pack for this run ([textures] pack in orpheus.ini without writing it); the two
 * arguments are taken out. The folder goes to the gate's one selection (p3gate_select_launch), never straight to the environment. */
static const char *textures_arg(int *argc, char **argv)
{
    static const char *const spellings[] = {"--textures"};
    const char *folder = NULL;

    if (*argc > 2 && arg_is(argv[1], spellings, 1)) {
        folder = argv[2];
        for (int i = 3; i <= *argc; i++) {
            argv[i - 2] = argv[i];
        }
        *argc -= 2;
    }
    return folder;
}

/* `--texture-dump FOLDER` (anywhere after the program): this run saves the original of every texture the game shows (PNG + P4TEX-V1 key + the
 * PCSX2 name, docs/p3/TEXTURE-REPLACE.md "Recolour one texture"); the two arguments are taken out. It is P4PC_TEXTURE_DUMP for this run, and like
 * it off in safe mode (the gate clears that variable: a safe run observes nothing). */
static const char *texture_dump_arg(int *argc, char **argv)
{
    static const char *const spellings[] = {"--texture-dump"};
    const char *folder = NULL;

    for (int i = 1; i + 1 < *argc; i++) {
        if (arg_is(argv[i], spellings, 1)) {
            folder = argv[i + 1];
            for (int k = i + 2; k <= *argc; k++) {
                argv[k - 2] = argv[k];
            }
            *argc -= 2;
            break;
        }
    }
    return folder;
}

#ifdef P3_MODAPI
void p3mod_boot(void);
#endif

int main(int argc, char **argv) {
    /* The options that print (the Windows executable has no console of its own): show it in the terminal that started it */
    if (argc > 1 && (is_help(argv[1]) || is_version(argv[1]) || is_import_save(argv[1]) || is_orpheus_mods(argv[1]))) p4_os_console_attach();
    if (argc > 1 && is_help(argv[1])) return usage(argv[0]);
    if (argc > 1 && is_version(argv[1])) return print_version();
    if (p4_os_restart_init(argc, argv) != 0) return 1;
#ifdef __vita__
    p3vita_env_load(); /* before the first setting, log or video policy is read */
#endif
    p4_os_crash_build_set(p4_build_id()); /* the native crash report names the build */
    int import_status = p4save_import_cli(argc, argv);
    if (import_status >= 0) return import_status;
    import_status = p4gl_texpack_cli(argc, argv);
    if (import_status >= 0) return import_status;
    int mods_status = p3gate_cli(argc, argv); /* Manage: inspect the mods a start would use; arms nothing */
    if (mods_status >= 0) return mods_status;
    /* THE admission point of every mod kind (src/platform/mod/modgate.h): safe mode is decided here, before any argument, setting or folder
     * is looked at (--safe-mode is taken out of argv; the restart above keeps it). */
    argc = p3gate_begin(argc, argv);
    const char *cli_textures = textures_arg(&argc, argv);
    {
        const char *dump = texture_dump_arg(&argc, argv);
        if (dump != NULL && p3gate_safe()) {
            fprintf(stderr, "p3pc: --texture-dump is off in safe mode (a safe run observes nothing)\n");
        } else if (dump != NULL && p4_os_setenv("P4PC_TEXTURE_DUMP", dump, 1) != 0) {
            fprintf(stderr, "p3pc: --texture-dump %s cannot be set\n", dump);
            return 1;
        }
    }
    /* A launch by a mod manager (PCSX2's arguments, as Aemulus passes them) or with --mods is a player's launch with a mods folder. */
    static P4ModsLaunch launch;
    const int mods_kind = p4mods_launch_args(argc, argv, &launch);
    const int mods_launch = mods_kind != P4MODS_LAUNCH_NONE;
    const char *path = argc > 1 && !mods_launch ? argv[1] : P4_GAME_ELF;
    /* the launch decides which profiles a mods request may get (modgate.h): never the environment's test switches */
    const int launch_kind = mods_kind == P4MODS_LAUNCH_PCSX2 ? P3GATE_LAUNCH_PCSX2 : mods_kind == P4MODS_LAUNCH_MODS ? P3GATE_LAUNCH_MODS
                            : mods_kind == P4MODS_LAUNCH_RELOADED ? P3GATE_LAUNCH_RELOADED : argc > 1 ? P3GATE_LAUNCH_ELF : P3GATE_LAUNCH_PLAIN;
#ifdef P4PC_PLAYER_DISC
    /* Started with no arguments, as a player does: the disc is the player's own (asked for once), and the executable is read from it. */
    char elf[1100];

    if (argc <= 1 || mods_launch) {
        p4iso_player_log();
        fprintf(stderr, "p3pc: build %s\n", p4_build_id()); /* first line of the log */
        if (mods_launch) {
            p4iso_mods_launch(&launch);
        }
        if (p4iso_prepare(elf, sizeof elf) != 0) {
            return 1;
        }
        path = elf;
    }
#endif
    {
        /* ONE selection (the CLI makes the same): the settings file loaded first, then the launch's precedence; an error refuses the whole set */
        P3GateSelection sel;
        (void)p3gate_select_launch(launch_kind, mods_launch ? &launch : NULL, cli_textures, 0, &sel);
#ifdef P4PC_PLAYER_DISC
        if (argc <= 1 || mods_launch) {
            p4iso_mods_notices(sel.mods, sel.reloaded, !mods_launch && p4reloaded_started_by_reloaded());
        }
#endif
    }
    /* resolve before mount: one launch plan of everything selected, armed whole or not at all (nothing selected: nothing happens) */
    (void)p3gate_resolve(path);
#ifdef P4PC_PLAYER_DISC
    if (argc <= 1 || mods_launch) p4iso_mods_loose_voices();
#endif
    p4lat_install(); /* P4PC_LATENCY_TRACE: the pad-to-blank latency trace (before the first frame) */
    {
        const int gate = p3gate_state();
        const char *mods = gate == P3GATE_STATE_ARMED ? "on" : gate == P3GATE_STATE_SAFE ? "off (safe mode)" : gate == P3GATE_STATE_REFUSED ? "off (refused)" : "off";

        p4diag_startup(path, mods); /* the compact start block (always) and the header: build, system, settings, the disc check (player runs only) */
    }
    p4pc_trap_configure();
    /* P4PC_TEXTURE_DUMP=<folder>: the original-texture dump with P4TEX-V1 keys (docs/platform/content_packs.md, docs/p3/TEXTURE-REPLACE.md "For pack
     * authors"). Unset (always, in play): returns after one getenv, nothing observed or written. */
    if (p4_content_init() != 0) {
        return 1;
    }

    uint32_t entry = p4pc_load_image(path);
    /* before the patches: the functions are compared as they are on the disc (src/platform/files/program_variant.c) */
    p3_program_scan((const uint8_t *)P4_G2H(0x00100000u), p4pc_image_top());
    if (p3_program_notice() != NULL && p4cfg_player_run()) {
#ifdef __vita__
        p3vita_message_continue(p3_program_notice());
#else
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Orpheus", p3_program_notice(), NULL);
#endif
    }
    size_t patched = p4pc_apply_patches();
    fprintf(stderr, "p3pc: patched %zu function pointers\n", patched);
    fprintf(stderr, "p3pc: entering game (PS2 entry 0x%08x)\n", (unsigned)entry);

#ifndef __vita__
    p4save_import_settings_init(); /* its Config row opens the system's file dialog, which the Vita does not have */
#endif
#ifdef P3_MODAPI
    p3mod_boot(); /* the mod API (docs/p3/MODAPI.md): only with P4PC_MODS_PACKAGE; otherwise it returns at once (hard off) */
    p3gate_after_rules(); /* a rules package the host refused disarms the file layers and the texture pack too */
#endif
    p4settings_init();
    char *game_argv[] = { (char *)path, NULL };
    p4pc_start(1, game_argv);
    return 0;
}
