/* The PC rows of the Config screen, their texts and the crash report, as the Vita and the desktop have them: p4settings.c, p4cfg.c and p4report.c are the port's own, the pad, the
 * sound, the renderer and the update check are stand-ins. Built twice by config_rows_test.sh, once with -D__vita__. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../../src/platform/config/p4cfg.h"
#include "../../../src/platform/diag/p4update.h"
#include "../../../src/platform/pad/pad_sdl.h"
#include "p4pc/cfgmenu.h"
#include "p4pc/input_script.h"
#include "p4pc/settings.h"

#ifdef __vita__
#define PLATFORM "vita"
#define ROOT_ROWS "VOLUME,PARTY CONTROL,SUPPORT,"
#define SUPPORT_ROWS "SAVE CRASH REPORT,INCLUDE MY SAVES,REPORT FOLDER,"
#define HELP_LINES 2 /* a third line runs over the page's lower border */
#define SAVED_HELP "Report saved. Attach the zip where you downloaded this version."
#else
#define PLATFORM "desktop"
#define ROOT_ROWS "FULLSCREEN,RESOLUTION,PICTURE SHAPE,FIT TO WINDOW,V-SYNC,VOLUME,60 HZ FIELD MODE,PARTY CONTROL,CONTROLS,SUPPORT,"
#define SUPPORT_ROWS "LAST RUN,SAVE CRASH REPORT,INCLUDE MY SAVES,REPORT FOLDER,OPEN REPORT FOLDER,DISMISS CRASH NOTICE,CHECK FOR UPDATES,"
#define HELP_LINES 3
#define SAVED_HELP "Report saved. Attach the zip to an issue."
#endif

static int checks, failures;

static void check(int ok, const char *what, const char *got)
{
    checks++;
    if (ok) return;
    failures++;
    fprintf(stderr, "FAIL %s: %s\n", what, got);
}

static float volume = -1.0f;

void p4snd_set_user_volume(float gain) { volume = gain; }
int p4gl_context_apply_settings(void) { return 0; }
void p4pc_pad_reload_bindings(void) {}
void p4pc_pad_settings_fence(void) {}
void p4pc_pad_keys_to_snapshot(const bool *keys, int count, P4PadSnapshot *out) { (void)keys; (void)count; memset(out, 0, sizeof *out); }
int p4pc_input_macro(const char *text) { (void)text; return 0; }
int p4pc_input_macro_running(void) { return 0; }
void p4pc_input_macro_cancel(void) {}
const char *p4_build_version(void) { return "v0"; }
const char *p4_build_id(void) { return "test"; }
#ifndef __vita__
void p4update_init(const char *dir, const char *version) { (void)dir; (void)version; }
void p4update_get(P4UpdateInfo *info) { memset(info, 0, sizeof *info); }
int p4update_managed(void) { return 0; }
int p4update_enabled(void) { return 0; }
int p4update_set_enabled(int on) { (void)on; return 0; }
int p4update_check_now(void) { return 0; }
#endif

#ifdef __vita__
static int names_pc_project(const char *text)
{
    return SDL_strcasestr(text, "github") != NULL || SDL_strcasestr(text, "raikaru") != NULL || SDL_strcasestr(text, "issue") != NULL;
}
#endif

/* the lines p3cfgHelpText (overrides/00155830.c) breaks a help text into: 35 characters, at a space; 99 when a word is longer than a line */
static int help_lines(const char *help)
{
    int lines = 0;

    while (*help != '\0') {
        size_t cut = strlen(help);

        if (cut > 35) {
            cut = 35;
            while (cut > 0 && help[cut] != ' ') cut--;
            if (cut == 0) return 99;
        }
        help += cut;
        while (*help == ' ') help++;
        lines++;
    }
    return lines;
}

static void check_help(int row)
{
    char help[160];

    p3cfg_help(row, help, sizeof help);
    check(help[0] != '\0' && help_lines(help) <= HELP_LINES, "a help text fits its box", help);
#ifdef __vita__
    check(!names_pc_project(help), "a help text does not name the PC project", help);
#endif
}

/* The labels of the list on screen, a comma after each; every row's help is checked on the way. */
static const char *rows(void)
{
    static char out[512];
    size_t used = 0;

    out[0] = '\0';
    for (int i = 0; i < p3cfg_count(); i++) {
        P3CfgRow row;

        check(p3cfg_row(i, &row) == 0, "a counted row exists", "p3cfg_row");
        used += (size_t)snprintf(out + used, sizeof out - used, "%s,", row.label);
        check_help(i);
    }
    return out;
}

static int row_named(const char *label)
{
    P3CfgRow row;

    for (int i = 0; p3cfg_row(i, &row) == 0; i++) if (!strcmp(row.label, label)) return i;
    check(0, "the row exists", label);
    return -1;
}

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");

    if (f == NULL) { perror(path); exit(2); }
    fputs(text, f);
    fclose(f);
}

static char *read_file(const char *path, size_t *length)
{
    static char data[1 << 20];
    FILE *f = fopen(path, "rb");

    *length = f != NULL ? fread(data, 1, sizeof data - 1, f) : 0;
    if (f != NULL) fclose(f);
    data[*length] = '\0';
    return data;
}

static int contains(const char *data, size_t length, const char *text)
{
    return memmem(data, length, text, strlen(text)) != NULL;
}

static int only_zip(const char *dir, char *out, size_t cap)
{
    int count = 0;
    char **names = SDL_GlobDirectory(dir, "*.zip", 0, &count);

    if (names != NULL && count > 0) snprintf(out, cap, "%s/%s", dir, names[0]);
    SDL_free(names);
    return count;
}

int main(void)
{
    char root[] = "/tmp/config_rows_XXXXXX", ini[64], path[128], zip[256] = "", help[160];
    P3CfgRow row;
    size_t length;
    char *data;

    if (mkdtemp(root) == NULL) { perror("mkdtemp"); return 2; }
    snprintf(ini, sizeof ini, "%s/orpheus.ini", root);
    write_file(ini, "[video]\nframerate = 60\n[audio]\nvolume = 100\n");
    snprintf(path, sizeof path, "%s/orpheus.log", root);
    write_file(path, "the run's log\n");
    snprintf(path, sizeof path, "%s/save", root);
    mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/save/card.bin", root);
    write_file(path, "a save\n");
    unsetenv("P4PC_FRAMERATE");
    unsetenv("P4PC_VOLUME");
    unsetenv("P4PC_PARTY_CONTROL");
    unsetenv("P4PC_SAVE_DIR");
    setenv("P4PC_SETTINGS_TEST", "1", 1);
    setenv("P4PC_CONFIG", ini, 1);
    p4cfg_load();
    p4settings_init();
    p3cfg_begin();

    check(!strcmp(rows(), ROOT_ROWS), "the rows of Config", rows());

    /* 60 in the file is a desktop setting; the variable is the test tools' on both */
#ifdef __vita__
    check(p4cfg_get("video.framerate") == NULL, "orpheus.ini cannot turn the 60 Hz mode on", "video.framerate is set");
    check(!names_pc_project(p4cfg_template()) && strstr(p4cfg_template(), "framerate") == NULL && strstr(p4cfg_template(), "updates") == NULL,
          "the first settings file holds the Vita's keys", p4cfg_template());
#else
    check(p4cfg_int("video.framerate", 30) == 60, "orpheus.ini turns the 60 Hz mode on", "video.framerate is not 60");
#endif
    setenv("P4PC_FRAMERATE", "60", 1);
    check(p4cfg_int("video.framerate", 30) == 60, "P4PC_FRAMERATE turns the 60 Hz mode on", "video.framerate is not 60");
    unsetenv("P4PC_FRAMERATE");

    p3cfg_activate(row_named("VOLUME"), -1);
    check(volume > 0.94f && volume < 0.96f, "VOLUME is heard", "not 0.95");
    data = read_file(ini, &length);
    check(contains(data, length, "volume = 95"), "VOLUME is saved", data);

    check(p3cfg_row(row_named("PARTY CONTROL"), &row) == 0 && !row.on, "PARTY CONTROL is off by default", "on");
    p3cfg_activate(row_named("PARTY CONTROL"), 0);
    check(p3cfg_row(row_named("PARTY CONTROL"), &row) == 0 && row.on, "PARTY CONTROL turns on", "off");
    data = read_file(ini, &length);
    check(contains(data, length, "party_control = 1"), "PARTY CONTROL is saved", data);
    p3cfg_activate(row_named("PARTY CONTROL"), 0);
    data = read_file(ini, &length);
    check(contains(data, length, "party_control = 0"), "PARTY CONTROL turns off", data);

    check(p3cfg_activate(row_named("SUPPORT"), 0) == P3CFG_ENTERED, "SUPPORT opens", "no list");
    check(!strcmp(rows(), SUPPORT_ROWS), "the rows of SUPPORT", rows());

    snprintf(path, sizeof path, "%s/crash-reports", root);
    p3cfg_activate(row_named("SAVE CRASH REPORT"), 0);
    p3cfg_help(row_named("SAVE CRASH REPORT"), help, sizeof help);
    check(!strcmp(help, SAVED_HELP), "the report is saved", help);
    check_help(row_named("SAVE CRASH REPORT"));
    check(only_zip(path, zip, sizeof zip) == 1, "one zip is written", path);
    data = read_file(zip, &length);
    check(contains(data, length, "report.txt") && contains(data, length, "orpheus.log") && contains(data, length, "the run's log"), "the zip holds the log", zip);
    check(!contains(data, length, "card.bin"), "the zip holds no saves unasked", zip);
#ifdef __vita__
    check(contains(data, length, "Kamefrede/Aigis/issues") && !contains(data, length, "Raikaru"), "the report names this port's issues, not the PC project's", zip);
#endif
    unlink(zip);

    p3cfg_activate(row_named("INCLUDE MY SAVES"), 0);
    check(p3cfg_row(row_named("INCLUDE MY SAVES"), &row) == 0 && row.on, "INCLUDE MY SAVES turns on", "off");
    check_help(row_named("INCLUDE MY SAVES"));
    p3cfg_activate(row_named("SAVE CRASH REPORT"), 0);
    check(only_zip(path, zip, sizeof zip) == 1, "a second zip is written", path);
    data = read_file(zip, &length);
    check(contains(data, length, "card.bin"), "the zip holds the saves when asked", zip);

    check(p3cfg_back() == 1 && p3cfg_view() == P3CFG_VIEW_ROOT, "Back leaves SUPPORT", "still in it");
    check(p3cfg_back() == 0, "Back at the root is the screen's", "taken");

    if (failures == 0) printf("config_rows_test (%s): ok (%d checks)\n", PLATFORM, checks);
    else printf("config_rows_test (%s): %d of %d checks failed, files in %s\n", PLATFORM, failures, checks, root);
    return failures != 0;
}
