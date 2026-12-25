/* See p4iso.h. */
#include "p4iso.h"
#include "p4pc/game_profile.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#endif
#ifndef _WIN32
#include <unistd.h>
#endif

#include "../files/disc_check.h"
#include "../files/iso9660.h"
#include "../files/mods_folder.h"
#include "../files/reloaded.h"
#include "../mod/modgate.h"
#include "p4cfg.h"
#include "p4elf_cache.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#ifdef __vita__
#include "../vita/log_vita.h"
#include "../vita/message_vita.h"
/* Where a Vita player puts the disc image: there is no file dialog to ask with, so a first start must find it without a settings file. */
#define DEFAULT_ISO "ux0:data/Orpheus/Persona3FES/p3fes.iso"
#else
#define DEFAULT_ISO NULL
#endif

#define ELF_NAME P4_GAME_ELF

/* The disc is 4.6 GB: its size and its reads go through the OS layer's 64-bit calls, as vfs.c's mount does (the Vita's stdio offsets are 32-bit). */
static long long disc_size(FILE *fp)
{
    P4OSFileIdentity identity;

    return p4_os_file_identity(fp, &identity) == 0 ? (long long)identity.size : -1;
}

int p4iso_check(const char *iso, P4DiscReport *report)
{
    FILE *fp = p4_os_fopen_rb(iso);
    int rc;

    iso_set_pread(p4_os_pread);
    p4_disc_set_size(disc_size);
    rc = p4_disc_check(fp, report);

    if (fp != NULL) {
        fclose(fp);
    }
    return rc;
}

int p4iso_locate_elf(const char *iso, long long *offset, long long *size)
{
    P4DiscReport report;

    if (p4iso_check(iso, &report) != 0) {
        return -1;
    }
    *offset = report.exe_offset;
    *size = report.exe_size;
    return 0;
}

/* A disc image that passes with a note (it is not the retail size): in the log, not in a box: the game is tried. */
static void log_warning(const char *iso, const P4DiscReport *report)
{
    if (report->warning[0] != '\0') {
        fprintf(stderr, "p4pc: disc image %s: %s\n", iso, report->warning);
    }
}

/* ---- the settings file ---------------------------------------------------------------------- */

static void settings_path(char *out, size_t cap)
{
    const char *p = p4cfg_path();

    if (p != NULL) {
        snprintf(out, cap, "%s", p);
        return;
    }
    {
        char *pref = p4cfg_pref_dir();

        snprintf(out, cap, "%sorpheus.ini", pref != NULL ? pref : "");
        SDL_free(pref);
    }
}


/* ---- asking ----------------------------------------------------------------------------------- */

typedef struct {
    volatile int done;
    char path[1024];
} Pick;

static void SDLCALL picked(void *ud, const char *const *list, int filter)
{
    Pick *p = ud;

    (void)filter;
    if (list != NULL && list[0] != NULL) {
        snprintf(p->path, sizeof p->path, "%s", list[0]);
    }
    p->done = 1;
}

static void show_problem(const char *text)
{
    fprintf(stderr, "p4pc: %s\n", text);
    if (p4cfg_player_run()) {
#ifdef __vita__
        p3vita_message(text);
#else
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Persona 3 FES", text, NULL);
#endif
    }
}

/* The dialog, until a usable disc is chosen or the player cancels. 0 with the path in out. */
static int ask(char *out, size_t cap)
{
    static const SDL_DialogFileFilter filters[] = {{"Disc images (*.iso)", "iso;ISO"}, {"All files", "*"}};

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        show_problem("There is no disc image set and no dialog can be shown. Set the P4PC_ISO environment variable, or `iso` under [game] in orpheus.ini, to the path of your Persona 3 FES (USA) disc image.");
        return -1;
    }
    for (;;) {
        Pick pick;
        P4DiscReport report;

        memset(&pick, 0, sizeof pick);
        SDL_ShowOpenFileDialog(picked, &pick, NULL, filters, 2, NULL, false);
        while (!pick.done) {
            SDL_PumpEvents();
            SDL_Delay(30);
        }
        if (pick.path[0] == '\0') {
            show_problem("No disc image was chosen. Start the game again and pick the .iso of your own " P4_GAME_TITLE " (" P4_GAME_REGION ") disc (" P4_GAME_SERIAL ").");
            return -1;
        }
        if (p4iso_check(pick.path, &report) == 0) {
            log_warning(pick.path, &report);
            snprintf(out, cap, "%s", pick.path);
            return 0;
        }
        show_problem(report.message); /* the player picks again */
    }
}

/* The disc is larger than 2 GB and the executable is near its end: a positioned read with a 64-bit offset (the Vita's stdio offsets are
 * 32-bit). */
static int read_disc(const char *iso, long long offset, void *dst, size_t n)
{
    FILE *in = p4_os_fopen_rb(iso);
    const int rc = in != NULL && p4_os_pread(in, dst, n, offset) == 0 ? 0 : -1;

    if (in != NULL) {
        fclose(in);
    }
    return rc;
}

static int extract_elf(const char *iso, char *elf, size_t cap)
{
    char dir[1024], digest[P4_CONTENT_DIGEST_HEX + 1], *slash;
    P4DiscReport report;
    long long off, size;
    int rewrote, rc;

    if (p4iso_check(iso, &report) != 0) {
        char msg[1200];

        snprintf(msg, sizeof msg, "%s\n\nThe file: %s", report.message, iso);
        show_problem(msg);
        return -1;
    }
    log_warning(iso, &report);
    off = report.exe_offset;
    size = report.exe_size;
    settings_path(dir, sizeof dir);
    slash = strrchr(dir, '/');
    if (slash == NULL) {
        slash = strrchr(dir, '\\');
    }
    if (slash != NULL) {
        slash[1] = '\0';
    } else {
        dir[0] = '\0';
    }
    snprintf(elf, cap, "%s%s", dir, ELF_NAME);
    /* The copy beside the settings is the one of this disc when its bytes are the disc's (the size alone does not say: see p4elf_cache.h). */
    p4elf_cache_set_disc_read(read_disc);
    rc = p4elf_cache_sync(iso, off, size, elf, digest, &rewrote);
    if (rc == P4ELF_CACHE_READ_ERROR) {
        show_problem("The game's executable could not be read from the disc image.");
        return -1;
    }
    if (rc != 0) {
        char msg[1200];

        snprintf(msg, sizeof msg, "Cannot write the game's executable to %s.", elf);
        show_problem(msg);
        return -1;
    }
    if (rewrote) {
        fprintf(stderr, "p4pc: read %s from the disc (%lld bytes, sha256 %s) to %s\n", ELF_NAME, size, digest, elf);
    }
    return 0;
}

/* "<dir>/orpheus.log" with `tag` before the extension: "<dir>/orpheus.prev.log". 0, or -1 when it does not fit. */
static int sibling_log(const char *path, const char *tag, char *out, size_t cap)
{
    const char *slash = strrchr(path, '/'), *back = strrchr(path, '\\'), *dot = strrchr(path, '.');
    int n;

    if (back != NULL && (slash == NULL || back > slash)) {
        slash = back;
    }
    if (dot == NULL || (slash != NULL && dot < slash)) {
        dot = path + strlen(path);
    }
    n = snprintf(out, cap, "%.*s.%s%s", (int)(dot - path), path, tag, dot);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* True when the log's last lines hold the clean-exit marker: the run ended by itself (p4diag_startup writes the marker from an atexit handler). */
static int log_ended_cleanly(FILE *f, long size)
{
    char tail[1024];
    size_t got, keep = size < (long)sizeof tail - 1 ? (size_t)size : sizeof tail - 1;

    if (fseek(f, size - (long)keep, SEEK_SET) != 0) {
        return 0;
    }
    got = fread(tail, 1, keep, f);
    tail[got] = '\0';
    return strstr(tail, P4_LOG_CLEAN_EXIT) != NULL;
}

static void copy_log(const char *from, const char *to)
{
    FILE *in = p4_os_fopen_utf8(from, "rb"), *out = in != NULL ? p4_os_fopen_utf8(to, "wb") : NULL;
    char buf[8192];
    size_t got;

    while (out != NULL && (got = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, got, out) != got) {
            break;
        }
    }
    if (out != NULL) {
        fclose(out);
    }
    if (in != NULL) {
        fclose(in);
    }
}

int p4iso_rotate_log(const char *path)
{
    char prev[1100], unclean[1100];
    FILE *f = p4_os_fopen_utf8(path, "rb");
    long size = 0;
    int clean = 1;

    if (f == NULL) {
        return 0; /* the first run: nothing to keep */
    }
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
    }
    if (size > 0) {
        clean = log_ended_cleanly(f, size);
    }
    fclose(f);
    if (size <= 0) {
        return 0;
    }
    if (sibling_log(path, "prev", prev, sizeof prev) != 0 || sibling_log(path, "unclean", unclean, sizeof unclean) != 0) {
        return -1;
    }
    if (p4_os_replace_file(path, prev) != 0) {
        return -1;
    }
    if (!clean) {
        copy_log(prev, unclean); /* the next clean run must not push a crashed run's log out of reach */
    }
    return 0;
}

static char sLogPath[1024];

const char *p4iso_log_path(void)
{
    return sLogPath[0] != '\0' ? sLogPath : NULL;
}

void p4iso_player_log(void)
{
    char path[1024], *slash;

#ifndef __vita__
    /* a test run's stderr goes to its harness; the Vita's goes nowhere a run can read, so every Vita run keeps orpheus.log */
    if (!p4cfg_player_run()) {
        return;
    }
#endif
    p4cfg_load();
    settings_path(path, sizeof path);
    slash = strrchr(path, '/');
    if (slash == NULL) {
        slash = strrchr(path, '\\');
    }
    if (slash == NULL) {
        return;
    }
    snprintf(slash + 1, sizeof path - (size_t)(slash + 1 - path), "orpheus.log");
#ifndef _WIN32
    p4_os_setenv("P4PC_LOG_FILE", path, 1);
#endif
    /* The previous run's log is kept as orpheus.prev.log (and orpheus.unclean.log when it did not end by itself); when that fails the log is truncated as before. */
    (void)p4iso_rotate_log(path);
#ifdef __vita__
    /* newlib on the Vita has no dup2: the log is emptied, then stdout and stderr each append to it, so their lines land in order */
    if (p4_host_freopen(path, "w", stdout) == NULL || p4_host_freopen(path, "a", stdout) == NULL || p4_host_freopen(path, "a", stderr) == NULL) {
        return;
    }
    setvbuf(stdout, NULL, _IOLBF, 4096);
    setvbuf(stderr, NULL, _IONBF, 0);
    p3vita_log_start(path); /* the card is written by a thread of its own (log_vita.h) */
#else
    if (p4_host_freopen(path, "w", stdout) == NULL) {
        return;
    }
    snprintf(sLogPath, sizeof sLogPath, "%s", path);
    setvbuf(stdout, NULL, _IOLBF, 4096);
#endif
#ifdef _WIN32
    _dup2(_fileno(stdout), _fileno(stderr));
    setvbuf(stderr, NULL, _IONBF, 0);
    FreeConsole();
#elif !defined(__vita__)
    dup2(fileno(stdout), fileno(stderr));
    setvbuf(stderr, NULL, _IONBF, 0);
#endif
}

/* The memory card folder of a player: beside the settings (the game's own save screens write here); a test or a gate names its own (P4PC_SAVE_DIR). */
static void default_save_dir(void)
{
    char dir[1024], *slash;

    if (p4_host_getenv("P4PC_SAVE_DIR") != NULL && p4_host_getenv("P4PC_SAVE_DIR")[0] != '\0') {
        return;
    }
    settings_path(dir, sizeof dir);
    slash = strrchr(dir, '/');
    if (slash == NULL) {
        slash = strrchr(dir, '\\');
    }
    if (slash == NULL) {
        return;
    }
    snprintf(slash + 1, sizeof dir - (size_t)(slash + 1 - dir), "save");
    p4_os_setenv("P4PC_SAVE_DIR", dir, 0);
}

int p4iso_prepare(char *elf, size_t cap)
{
    const char *iso;
    char chosen[1024];

    p4cfg_load();
    iso = p4_host_getenv("P4PC_ISO");
    if (iso == NULL || iso[0] == '\0') {
        iso = p4cfg_str("game.iso", DEFAULT_ISO);
        if (iso != NULL) {
            P4DiscReport report;

            if (p4iso_check(iso, &report) != 0) {
                char msg[1200];

#ifdef __vita__
                snprintf(msg, sizeof msg, "The game needs the disc image of your own " P4_GAME_TITLE " (" P4_GAME_REGION ") disc (" P4_GAME_SERIAL "). %s\n\nThe file goes here:\n%s",
                         report.status == P4_DISC_UNREADABLE ? "It is missing or can't be read." : report.message, iso);
                show_problem(msg);
                return -1;
#endif
                snprintf(msg, sizeof msg, "The disc image in the settings can't be used. %s\n\nThe file: %s", report.message, iso);
                show_problem(msg);
                iso = NULL;
            }
        }
        if (iso == NULL) {
            if (!p4cfg_player_run()) {
                show_problem("No disc image: set P4PC_ISO, or `iso` under [game] in the settings file.");
                return -1;
            }
            if (ask(chosen, sizeof chosen) != 0) {
                return -1;
            }
            iso = chosen;
            if (p4cfg_set_str("game.iso", iso) != 0) {
                fprintf(stderr, "p4pc: could not save the disc image's path to the settings file\n");
            }
        }
        p4_os_setenv("P4PC_ISO", iso, 1);
    }
    if (p4cfg_player_run()) {
        default_save_dir();
    }
    return extract_elf(iso, elf, cap);
}

/* ---- the mods folder (docs/MODS.md) ----------------------------------------------------------- */

void p4iso_mods_launch(const P4ModsLaunch *launch)
{
    long long off, size;

    if (launch->kind == P4MODS_LAUNCH_RELOADED) {
        fprintf(stderr, "p3pc: mods: started with --reloaded (Reloaded-II's mods, setup %s)\n", launch->reloaded);
    } else {
        fprintf(stderr, "p3pc: mods: started %s (mods folder %s%s%s)\n", launch->kind == P4MODS_LAUNCH_PCSX2 ? "with PCSX2's arguments (a mod manager such as Aemulus)" : "with --mods",
                launch->mods[0] ? launch->mods : "none", launch->elf[0] ? ", from -elf " : "", launch->elf);
    }
    if (launch->error[0]) {
        fprintf(stderr, "p3pc: mods: %s\n", launch->error);
    }
    if (launch->iso[0] == '\0') {
        return;
    }
    if (p4iso_locate_elf(launch->iso, &off, &size) != 0) {
        fprintf(stderr, "p3pc: mods: the disc image %s on the command line is not a " P4_GAME_SHORT_TITLE " disc image; using the one in the settings\n", launch->iso);
        return;
    }
    /* this run's disc; the settings file keeps its own */
    p4_os_setenv("P4PC_ISO", launch->iso, 1);
}

/* A short id of a text (FNV-1a), to tell one notice from another. */
static void text_id(const char *text, char out[9])
{
    unsigned h = 2166136261u;

    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        h = (h ^ *p) * 16777619u;
    }
    snprintf(out, 9, "%08x", h);
}

/* Shows a notice once per different text (the id is kept under `key` in the settings). */
static void notice_once(const char *key, const char *notice)
{
    const char *seen = p4cfg_get(key);
    char id[9];

    text_id(notice, id);
    if (p4cfg_player_run() && (seen == NULL || strcmp(seen, id) != 0)) {
#ifdef __vita__
        p3vita_message_continue(notice);
#else
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Persona 3 FES: mods", notice, NULL);
#endif
        (void)p4cfg_set_str(key, id);
    }
}

/* What the launch selected (the mods gate's one selection, p3gate_select_launch: it set P4PC_MODS_DIR / P4PC_RELOADED and checks them with the
 * rest of the plan): the log lines and the player's notices, once per different text. Selects nothing itself. */
void p4iso_mods_notices(const char *mods, const char *reloaded, int started_by_reloaded)
{
    char notice[2048];

    if (p3gate_safe()) {
        /* safe mode (src/platform/mod/modgate.h): no selection is read at all: not the command line's, not [mods], not a launch by Reloaded-II */
        fprintf(stderr, "p3pc: mods: safe mode: the mods selection is not read\n");
        return;
    }
    if (started_by_reloaded) {
        fprintf(stderr, "p3pc: mods: started by Reloaded-II\n");
        if (p4reloaded_injected()) {
            const char *warn = "Reloaded-II loaded its mod loader into Orpheus. Orpheus does not need it and runs no Reloaded-II code: in Reloaded-II, open "
                               "Edit Application for Orpheus and turn on \"Don't Inject Loader\". Your mods' game files are used either way.";
            fprintf(stderr, "p3pc: reloaded: %s\n", warn);
            notice_once("mods.reloaded_notice", warn);
        }
    }
    if (mods == NULL || mods[0] == '\0') {
        fprintf(stderr, "p3pc: mods: off (no mods folder)\n");
    } else {
        fprintf(stderr, "p3pc: mods: mods folder %s\n", mods);
        if (p4mods_aemulus_notice(mods, notice, sizeof notice) > 0) {
            fprintf(stderr, "p3pc: mods: %s\n", notice);
            /* told once per different list: the box comes back only when the packages that need PCSX2 change */
            notice_once("mods.notice", notice);
        }
    }
    if (reloaded == NULL || reloaded[0] == '\0') {
        fprintf(stderr, "p3pc: mods: Reloaded-II: off\n");
    } else if (p4reloaded_notice(p4reloaded_plan(), notice, sizeof notice) > 0) {
        fprintf(stderr, "p3pc: reloaded: %s\n", notice);
        notice_once("mods.reloaded_notice", notice);
    }
}

void p4iso_mods_loose_voices(void)
{
    const char *notice = p3gate_loose_voices_notice();

    if (notice != NULL) {
        fprintf(stderr, "p3pc: mods: %s\n", notice);
        notice_once("mods.voices_notice", notice);
    }
}
