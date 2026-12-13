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
#include "p4cfg.h"
#include "p4elf_cache.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"

#define ELF_NAME P4_GAME_ELF

int p4iso_check(const char *iso, P4DiscReport *report)
{
    FILE *fp = p4_host_fopen(iso, "rb");
    int rc = p4_disc_check(fp, report);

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
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Persona 3 FES", text, NULL);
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

void p4iso_player_log(void)
{
    char path[1024], *slash;

    if (!p4cfg_player_run()) {
        return;
    }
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
    if (p4_host_freopen(path, "w", stdout) == NULL) {
        return;
    }
    setvbuf(stdout, NULL, _IOLBF, 4096);
#ifdef _WIN32
    _dup2(_fileno(stdout), _fileno(stderr));
    setvbuf(stderr, NULL, _IONBF, 0);
    FreeConsole();
#else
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
        iso = p4cfg_str("game.iso", NULL);
        if (iso != NULL) {
            P4DiscReport report;

            if (p4iso_check(iso, &report) != 0) {
                char msg[1200];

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
