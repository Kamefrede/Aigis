/* The model behind the PC rows of Persona 3's own Config screens (include/p4pc/cfgmenu.h, docs/platform/settings.md "In-game settings").
 *
 * What it owns: the list of PC options and their values (the INI keys, p4cfg_set_str), the extension registry other port code adds rows to (include/p4pc/settings.h:
 * the renderer's Resolution / Picture shape, the memory card Import save), the Controls list with its press-a-key capture, the SUPPORT list (crash report, update
 * check), the Esc / F1 / Select+Start request and the video changes that wait for the end of the present. What it does not own: the drawing and the input handling of the
 * screen. Those are the game's own (overrides/00155830.c and the hooks of config/mirror_fixes.txt in the camp's System > Config and the title's CONFIG); they ask this
 * module for counts, texts and results and know nothing of SDL or the INI.
 *
 * Adapted from Izanagi's src/platform/config/p4settings.c (Persona 4's Config task): the registry, the binding capture and the video queue are the same; the
 * list, the views and the bridge to the screen are new. Game-thread only, except where a function says otherwise. */
#include "p4pc/cfgmenu.h"
#include "p4pc/settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../diag/p4report.h"
#include "../diag/p4update.h"
#include "../pad/pad_sdl.h"
#include "../sound/p4snd.h"
#include "p4cfg.h"
#include "p4pc/build_id.h"
#include "p4pc/hostpath.h"
#include "p4pc/input_script.h"
#include "p4pc/os.h"

/* ---- the options ---- */

/* No Movie fit row: video.movie_fit changes nothing in Persona 3 (the Sofdec draw never goes through p4gl_movie_draw, docs/p3/WIDESCREEN.md), so a row would offer a dead choice. */
enum { B_FULLSCREEN, B_RESOLUTION, B_ASPECT, B_FIT, B_VSYNC, B_VOLUME, B_FRAMERATE, B_PARTY, B_COUNT };
static const char *const kKeys[B_COUNT] = {"video.fullscreen", "video.resolution", "video.aspect", "video.fit",
                                           "video.vsync",      "audio.volume",     "video.framerate", "game.party_control"};
/* the environment variable that wins over the file for each: a row whose variable is set cannot change anything */
static const char *const kEnvs[B_COUNT] = {"P4PC_FULLSCREEN", "P4PC_RESOLUTION", "P4PC_ASPECT", "P4PC_PRESENT_FIT",
                                            "P4PC_VSYNC",      "P4PC_VOLUME",     "P4PC_FRAMERATE", "P4PC_PARTY_CONTROL"};
static int kIndex[B_COUNT] = {0, 1, 2, 3, 4, 5, 6, 7};
/* the INI values, and what a row shows (the words of recomplauncher.json's choices) */
static const char *const kFits[] = {"stretch", "4:3", "integer"};
static const char *const kFitNames[] = {"Stretch", "Keep 4:3", "Multiples"};
static const char *const kVsyncs[] = {"auto", "on", "off"};
static const char *const kVsyncNames[] = {"Auto", "On", "Off"};
static const char *const kAspects[] = {"4:3", "16:9", "auto"};
static const char *const kAspectNames[] = {"4:3", "16:9", "Auto"};

static P4SettingsEntry gBuiltin[B_COUNT], gExt[P4_SETTINGS_EXTENSION_MAX];
static int gExtCount, gBuiltinInit;
static unsigned char gRestart[B_COUNT]; /* a live change the renderer could not make: "applies after a restart" */

/* the rows of the Controls list: 16 buttons x 2 keyboard slots, 16 pad buttons, Reset */
#define CONTROLS_ROWS (16 * 2 + 16 + 1)
static const char *const kButtons[16] = {"up", "down", "left", "right", "cross", "circle", "triangle", "square", "start", "select", "l1", "r1", "l2", "r2", "l3", "r3"};
static const char *const kDefaultKeys[16] = {"Up, W", "Down, S", "Left, A", "Right, D", "Z", "X", "C", "V", "Return", "Backspace", "Q", "E", "1", "3", "Left Shift", "Right Shift"};
static const char *const kDefaultPad[16] = {"dpup", "dpdown", "dpleft", "dpright", "south", "east", "north", "west", "start", "back", "leftshoulder", "rightshoulder", "none", "none", "leftstick", "rightstick"};

static int gView = P3CFG_VIEW_ROOT;
static int gOpen;                           /* the Config screen is up */
static int gBack, gSound = P3CFG_SOUND_NONE; /* Esc / F1 pressed; the sound the last result wants */
static char gStatus[160];
static uint64_t gStatusUntil;
static int gStatusRow = -1, gActionRow = -1; /* the row the message is about, the row an adjust runs for (a formatter may ask) */
static int gBinding = -1, gConflict = -1, gBindingSlot, gBindingRow = -1;
static char gPending[96];
static SDL_JoystickID gSelectedPad;
static int gRequest;                        /* Esc / F1 / Select+Start while the screen is closed */

typedef struct VideoAdjustment { int row, direction, view; } VideoAdjustment;
static VideoAdjustment gVideoQueue[32];
static unsigned gVideoCount;

int p3cfg_enabled(void)
{
    static int enabled = -1;

    if (enabled < 0) {
        const char *only = getenv("P4PC_SETTINGS_RETAIL_ONLY");

        if (only != NULL && only[0] != '\0' && only[0] != '0') enabled = 0;
        else enabled = p4cfg_player_run() || getenv("P4PC_SETTINGS_TEST") != NULL;
    }
    return enabled;
}

/* ---- messages ---- */

void p4_settings_message(const char *message)
{
    snprintf(gStatus, sizeof gStatus, "%s", message);
    fprintf(stderr, "p4pc settings: %s\n", message);
    gStatusRow = gActionRow;
    gStatusUntil = SDL_GetTicks() + 4000;
}

static void sound(int id)
{
    gSound = id;
}

static int save(const char *key, const char *value)
{
    if (p4cfg_set_str(key, value) != 0) {
        p4_settings_message("Save failed. Nothing changed.");
        sound(P3CFG_SOUND_BACK);
        return 0;
    }
    gStatus[0] = '\0';
    sound(P3CFG_SOUND_TOGGLE);
    return 1;
}

static int envLocked(int builtin)
{
    const char *value = p4_host_getenv(kEnvs[builtin]);

    return value != NULL && value[0] != '\0';
}

/* ---- the built-in options ---- */

static int choiceIndex(const char *const *names, int count, const char *value, int fallback)
{
    for (int i = 0; i < count; i++) if (value != NULL && !strcmp(value, names[i])) return i;
    return fallback;
}

static void fullscreenFormat(char *out, size_t cap, void *unused)
{
    (void)unused;
    snprintf(out, cap, "%s", p4cfg_video()->fullscreen ? "On" : "Off");
}

static void fullscreenAdjust(int direction, void *unused)
{
    (void)direction;
    (void)unused;
    if (save("video.fullscreen", p4cfg_video()->fullscreen ? "0" : "1")) gRestart[B_FULLSCREEN] = p4gl_context_apply_settings() != 0;
    if (gRestart[B_FULLSCREEN]) p4_settings_message("Saved. Applies after a restart.");
}

static void resolutionFormat(char *out, size_t cap, void *unused)
{
    (void)unused;
    snprintf(out, cap, "%s", p4cfg_str("video.resolution", "scale:1")); /* the renderer's own row replaces this one */
}

static void resolutionAdjust(int direction, void *unused)
{
    (void)direction;
    (void)unused;
    p4_settings_message("Resolution needs a running renderer.");
    sound(P3CFG_SOUND_BACK);
}

static void aspectFormat(char *out, size_t cap, void *unused)
{
    (void)unused;
    snprintf(out, cap, "%s", kAspectNames[p4cfg_video()->aspect]);
}

static void aspectAdjust(int direction, void *unused)
{
    int mode = p4cfg_video()->aspect;

    (void)unused;
    mode = (mode + (direction < 0 ? 2 : 1)) % 3;
    save("video.aspect", kAspects[mode]);
}

static void fitFormat(char *out, size_t cap, void *unused)
{
    (void)unused;
    snprintf(out, cap, "%s", kFitNames[p4cfg_video()->fit]);
}

static void fitAdjust(int direction, void *unused)
{
    int n = p4cfg_video()->fit;

    (void)unused;
    n = (n + (direction < 0 ? 2 : 1)) % 3;
    if (save("video.fit", kFits[n])) gRestart[B_FIT] = p4gl_context_apply_settings() != 0;
    if (gRestart[B_FIT]) p4_settings_message("Saved. Applies after a restart.");
}

static int vsyncIndex(void)
{
    const int v = p4cfg_video()->vsync;

    return v == 2 ? 0 : v == 1 ? 1 : 2;
}

static void vsyncFormat(char *out, size_t cap, void *unused)
{
    (void)unused;
    snprintf(out, cap, "%s", kVsyncNames[vsyncIndex()]);
}

static void vsyncAdjust(int direction, void *unused)
{
    const int n = (vsyncIndex() + (direction < 0 ? 2 : 1)) % 3;

    (void)unused;
    if (save("video.vsync", kVsyncs[n])) gRestart[B_VSYNC] = p4gl_context_apply_settings() != 0;
    if (gRestart[B_VSYNC]) p4_settings_message("Saved. Applies after a restart.");
}

static int userVolume(void)
{
    const int volume = p4cfg_int("audio.volume", 100);

    return volume < 0 ? 0 : volume > 100 ? 100 : volume;
}

static void volumeFormat(char *out, size_t cap, void *unused)
{
    (void)unused;
    snprintf(out, cap, "%d%%", userVolume());
}

static void volumeAdjust(int direction, void *unused)
{
    int volume = userVolume();
    char text[16];

    (void)unused;
    if (direction == 0) direction = 1;
    volume += direction * 5;
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    snprintf(text, sizeof text, "%d", volume);
    if (save("audio.volume", text)) p4snd_set_user_volume((float)volume / 100.0f);
}

static void framerateFormat(char *out, size_t cap, void *unused)
{
    const char *v = p4cfg_get("video.framerate");

    (void)unused;
    snprintf(out, cap, "%s", v != NULL && atoi(v) >= 60 ? "On" : "Off");
}

static void framerateAdjust(int direction, void *unused)
{
    const char *v = p4cfg_get("video.framerate");

    (void)direction;
    (void)unused;
    save("video.framerate", v != NULL && atoi(v) >= 60 ? "30" : "60");
}

static void partyFormat(char *out, size_t cap, void *unused)
{
    (void)unused;
    snprintf(out, cap, "%s", p4cfg_int("game.party_control", 0) != 0 ? "On" : "Off");
}

static void partyAdjust(int direction, void *unused)
{
    (void)direction;
    (void)unused;
    save("game.party_control", p4cfg_int("game.party_control", 0) != 0 ? "0" : "1");
}

static void initBuiltins(void)
{
    if (gBuiltinInit) return;
    gBuiltinInit = 1;
    gBuiltin[B_FULLSCREEN] = (P4SettingsEntry){.label = "Fullscreen", .format = fullscreenFormat, .adjust = fullscreenAdjust, .userdata = (void *)&kIndex[B_FULLSCREEN],
        .flags = P4_SETTINGS_DESKTOP | P4_SETTINGS_TOGGLE, .key = "video.fullscreen", .description = "Borderless. F11 also toggles it."};
    gBuiltin[B_RESOLUTION] = (P4SettingsEntry){.label = "Resolution", .format = resolutionFormat, .adjust = resolutionAdjust, .userdata = (void *)&kIndex[B_RESOLUTION],
        .key = "video.resolution", .description = "How sharp the picture is drawn."};
    gBuiltin[B_ASPECT] = (P4SettingsEntry){.label = "Picture shape", .format = aspectFormat, .adjust = aspectAdjust, .userdata = (void *)&kIndex[B_ASPECT],
        .restart = 1, .key = "video.aspect", .description = "16:9 and Auto are experimental."};
    gBuiltin[B_FIT] = (P4SettingsEntry){.label = "Fit to window", .format = fitFormat, .adjust = fitAdjust, .userdata = (void *)&kIndex[B_FIT],
        .key = "video.fit", .description = "How the picture fills the window."};
    gBuiltin[B_VSYNC] = (P4SettingsEntry){.label = "V-Sync", .format = vsyncFormat, .adjust = vsyncAdjust, .userdata = (void *)&kIndex[B_VSYNC],
        .key = "video.vsync", .description = "Wait for the display."};
    gBuiltin[B_VOLUME] = (P4SettingsEntry){.label = "Volume", .format = volumeFormat, .adjust = volumeAdjust, .userdata = (void *)&kIndex[B_VOLUME],
        .key = "audio.volume", .description = "Master volume."};
    gBuiltin[B_FRAMERATE] = (P4SettingsEntry){.label = "60 Hz field mode", .format = framerateFormat, .adjust = framerateAdjust, .userdata = (void *)&kIndex[B_FRAMERATE],
        .restart = 1, .flags = P4_SETTINGS_TOGGLE, .key = "video.framerate",
        .description = "EXPERIMENTAL: less delay in the field."};
    gBuiltin[B_PARTY] = (P4SettingsEntry){.label = "Party control", .format = partyFormat, .adjust = partyAdjust, .userdata = (void *)&kIndex[B_PARTY],
        .flags = P4_SETTINGS_TOGGLE, .key = "game.party_control", .description = "Command every party member in battle."};
}

int p4_settings_register(const P4SettingsEntry *entry)
{
    initBuiltins();
    if (!entry || !entry->label || !entry->adjust || !memchr(entry->label, '\0', P4_SETTINGS_PAGE_LABEL_MAX) ||
        (entry->description && !memchr(entry->description, '\0', P4_SETTINGS_PAGE_HELP_MAX)))
        return -1;
    if (entry->key) {
        for (int i = 0; i < B_COUNT; i++) {
            if (!strcmp(entry->key, kKeys[i])) {
                const unsigned inherited = gBuiltin[i].flags;

                gBuiltin[i] = *entry;
                if (!entry->flags) gBuiltin[i].flags = inherited;
                if (!gBuiltin[i].userdata) gBuiltin[i].userdata = (void *)&kIndex[i];
                return 0;
            }
        }
    }
    if (gExtCount == P4_SETTINGS_EXTENSION_MAX) return -1;
    gExt[gExtCount++] = *entry;
    return 0;
}

int p4_settings_active(void) { return gOpen; }
int p4_settings_model_capturing(void) { return gBinding >= 0; }

/* ---- the lists ---- */

#define ROW_EXT 100  /* 100 + n: an extension row */
#define ROW_CONTROLS (-1)
#define ROW_SUPPORT (-2)

static int supportAvailable(void);

static int available(const P4SettingsEntry *entry)
{
    const unsigned flags = entry->flags;
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
    return (flags & (P4_SETTINGS_DESKTOP | P4_SETTINGS_MOBILE)) != P4_SETTINGS_DESKTOP;
#else
    return (flags & (P4_SETTINGS_DESKTOP | P4_SETTINGS_MOBILE)) != P4_SETTINGS_MOBILE;
#endif
}

/* The root view's PC rows in order. */
static int rootRows(int *out)
{
    int n = 0;

    initBuiltins();
#ifdef __vita__
    /* One screen, one renderer, 30 frames a second: the shape, size and pacing of the picture are not a player's to choose. */
    out[n++] = B_VOLUME;
    out[n++] = B_PARTY;
#else
    for (int i = 0; i < B_COUNT; i++) if (available(&gBuiltin[i])) out[n++] = i;
#endif
    for (int i = 0; i < gExtCount; i++) if (available(&gExt[i])) out[n++] = ROW_EXT + i;
#if !defined(SDL_PLATFORM_ANDROID) && !defined(SDL_PLATFORM_IOS) && !defined(__vita__) /* the Vita's buttons are read past the bindings (pad_sdl.c) */
    out[n++] = ROW_CONTROLS;
#endif
    if (supportAvailable()) out[n++] = ROW_SUPPORT;
    return n;
}

static const P4SettingsEntry *rootEntry(int code)
{
    return code >= ROW_EXT ? &gExt[code - ROW_EXT] : code >= 0 ? &gBuiltin[code] : NULL;
}

/* ---- Controls ---- */

static void bindingKey(int b, char *out, size_t cap)
{
    snprintf(out, cap, "input.%s.%s", b < 16 ? "kb" : "pad", kButtons[b % 16]);
}

static void keyboardSlots(int b, char slots[2][96])
{
    char key[40], copy[192], *comma;

    bindingKey(b, key, sizeof key);
    snprintf(copy, sizeof copy, "%s", p4cfg_str(key, kDefaultKeys[b]));
    comma = strchr(copy, ',');
    if (comma) *comma++ = '\0';
    snprintf(slots[0], 96, "%s", copy);
    while (comma && *comma == ' ') comma++;
    snprintf(slots[1], 96, "%s", comma ? comma : "none");
}

static int saveBindings(const P4CfgChange *changes, size_t count)
{
    if (p4cfg_set_batch(changes, count) != 0) {
        p4_settings_message("Save failed. Bindings unchanged.");
        sound(P3CFG_SOUND_BACK);
        return 0;
    }
    gStatus[0] = '\0';
    sound(P3CFG_SOUND_OK);
    p4pc_pad_reload_bindings();
    p4pc_pad_settings_fence();
    return 1;
}

static void commitBinding(void)
{
    char keys[32][40], values[32][192];
    P4CfgChange changes[32];
    size_t count = 0;

    if (gConflict >= 0) {
        for (int i = gBinding < 16 ? 0 : 16; i < (gBinding < 16 ? 16 : 32); i++) {
            char key[40];
            int changed = 0;

            if (i == gBinding) continue;
            bindingKey(i, key, sizeof key);
            if (i < 16) {
                char slots[2][96];

                keyboardSlots(i, slots);
                for (int j = 0; j < 2; j++)
                    if (!SDL_strcasecmp(slots[j], gPending)) {
                        snprintf(slots[j], 96, "none");
                        changed = 1;
                    }
                if (changed) snprintf(values[count], sizeof values[count], "%s, %s", slots[0], slots[1]);
            } else if (!SDL_strcasecmp(p4cfg_str(key, kDefaultPad[i - 16]), gPending)) {
                snprintf(values[count], sizeof values[count], "none");
                changed = 1;
            }
            if (changed) {
                snprintf(keys[count], sizeof keys[count], "%s", key);
                changes[count] = (P4CfgChange){keys[count], values[count]};
                count++;
            }
        }
    }
    bindingKey(gBinding, keys[count], sizeof keys[count]);
    if (gBinding < 16) {
        char slots[2][96];

        keyboardSlots(gBinding, slots);
        snprintf(slots[gBindingSlot], 96, "%s", gPending);
        snprintf(values[count], sizeof values[count], "%s, %s", slots[0], slots[1]);
    } else {
        snprintf(values[count], sizeof values[count], "%s", gPending);
    }
    changes[count] = (P4CfgChange){keys[count], values[count]};
    if (saveBindings(changes, count + 1)) gBinding = gConflict = gBindingRow = -1;
}

static void captureBinding(const char *value)
{
    char key[40];

    snprintf(gPending, sizeof gPending, "%s", value);
    gConflict = -1;
    if (!SDL_strcasecmp(value, "none")) {
        commitBinding();
        return;
    }
    for (int i = gBinding < 16 ? 0 : 16; i < (gBinding < 16 ? 16 : 32) && gConflict < 0; i++) {
        char copy[96];

        if (i == gBinding) continue;
        bindingKey(i, key, sizeof key);
        snprintf(copy, sizeof copy, "%s", p4cfg_str(key, i < 16 ? kDefaultKeys[i] : kDefaultPad[i - 16]));
        for (char *part = strtok(copy, ","); part; part = strtok(NULL, ",")) {
            size_t n;

            while (*part == ' ') part++;
            n = strlen(part);
            while (n && part[n - 1] == ' ') part[--n] = '\0';
            if (!SDL_strcasecmp(part, gPending)) {
                gConflict = i;
                break;
            }
        }
    }
    if (gConflict >= 0) {
        snprintf(gStatus, sizeof gStatus, "Used by %s. Confirm replaces, Back cancels.", kButtons[gConflict % 16]);
        gStatusRow = gBindingRow;
        gStatusUntil = SDL_GetTicks() + 600000;
        return;
    }
    commitBinding();
}

static void cancelCapture(void)
{
    if (gBinding < 0) return;
    gBinding = gConflict = gBindingRow = -1;
    gStatus[0] = gPending[0] = '\0';
    sound(P3CFG_SOUND_BACK);
}

static void resetBindings(void)
{
    char names[32][40];
    P4CfgChange changes[32];

    for (int i = 0; i < 32; i++) {
        bindingKey(i, names[i], sizeof names[i]);
        changes[i] = (P4CfgChange){names[i], i < 16 ? kDefaultKeys[i] : kDefaultPad[i - 16]};
    }
    if (saveBindings(changes, 32)) p4_settings_message("Default bindings restored.");
}

static void controlsRow(int index, P3CfgRow *row, int *restart)
{
    char label[48];

    (void)restart;
    row->kind = P3CFG_ROW_ACTION;
    if (index == CONTROLS_ROWS - 1) {
        snprintf(row->label, sizeof row->label, "%s", "RESET ALL BINDINGS");
        return;
    }
    const int b = index < 32 ? index / 2 : 16 + index - 32;

    if (b < 16) snprintf(label, sizeof label, "KEY %s %s", kButtons[b], index % 2 ? "(2)" : "(1)");
    else snprintf(label, sizeof label, "PAD %s", kButtons[b % 16]);
    for (char *c = label; *c; c++) *c = (char)toupper((unsigned char)*c);
    snprintf(row->label, sizeof row->label, "%s", label);
    row->kind = P3CFG_ROW_VALUE;
    if (gBinding >= 0 && index == gBindingRow) {
        snprintf(row->value, sizeof row->value, "%s", gConflict >= 0 ? "Replace?" : gBinding < 16 ? "Press key" : "Press button");
    } else if (b < 16) {
        char slots[2][96];

        keyboardSlots(b, slots);
        snprintf(row->value, sizeof row->value, "%.39s", slots[index % 2]);
    } else {
        char key[40];
        const char *assigned;

        bindingKey(b, key, sizeof key);
        assigned = p4cfg_str(key, kDefaultPad[b - 16]);
        snprintf(row->value, sizeof row->value, "%.39s", !SDL_strcasecmp(assigned, "leftshoulder") ? "L1" : !SDL_strcasecmp(assigned, "rightshoulder") ? "R1" :
                 !SDL_strcasecmp(assigned, "leftstick") ? "L3" : !SDL_strcasecmp(assigned, "rightstick") ? "R3" : assigned);
    }
}

static int activateControl(int index, int direction)
{
    if (index == CONTROLS_ROWS - 1) {
        resetBindings();
        return P3CFG_CHANGED;
    }
    gBinding = index < 32 ? index / 2 : 16 + index - 32;
    gBindingSlot = index < 32 ? index % 2 : 0;
    gBindingRow = index;
    gConflict = -1;
    gPending[0] = '\0';
    if (direction < 0) {
        captureBinding("none");
    } else {
        p4_settings_message(gBinding < 16 ? "Press a key. Back cancels." : "Press a button. Back cancels.");
        sound(P3CFG_SOUND_OK);
    }
    return P3CFG_CHANGED;
}

/* ---- SUPPORT: a crash report to attach to an issue, and the update check (docs/platform/diagnostics.md) ----
 * The Vita has the report alone. The update check would offer it a PC build, nothing there opens a folder, and every run looks crashed (LAST RUN, the NEW mark):
 * a player closes the game from the home screen, which leaves no clean-exit line. */

#ifdef __vita__
#define S_WHERE_UNSAVED "ux0:data"
#else
#define S_WHERE_UNSAVED "Folder"
#endif

enum { S_CRASH, S_SAVE, S_SAVES, S_WHERE, S_OPEN, S_DISMISS, S_UPDATE, S_UPDATE_OPEN, S_UPDATE_CHECK, S_UPDATE_ON, S_COUNT };

static struct {
    int ready;
    char dir[1100];
    char version[32];
    int pending;       /* a crash report is waiting */
    int include_saves; /* this session only: saves are never in a report unless the player turns this on */
    char saved[128];   /* the last report's file name */
    char failure[128];
    P4UpdateInfo update;
    uint64_t pending_ns;
} gSupport;

static int supportAvailable(void)
{
    return gSupport.ready;
}

static void supportRefresh(int force)
{
#ifdef __vita__
    (void)force;
#else
    const uint64_t t = p4_os_now_ns();

    if (!gSupport.ready) return;
    if (force || gSupport.pending_ns == 0 || t - gSupport.pending_ns >= 1000000000ull) {
        gSupport.pending = p4report_pending(gSupport.dir);
        gSupport.pending_ns = t;
    }
    p4update_get(&gSupport.update);
#endif
}

/* The rows of the SUPPORT list that apply: the update rows only while the check is on (the toggle is always there, to turn it on, except under RecompLauncher). */
static int supportRows(int *out)
{
    int n = 0;

#ifdef __vita__
    out[n++] = S_SAVE;
    out[n++] = S_SAVES;
    out[n++] = S_WHERE;
#else
    out[n++] = S_CRASH;
    out[n++] = S_SAVE;
    out[n++] = S_SAVES;
    out[n++] = S_WHERE;
    out[n++] = S_OPEN;
    out[n++] = S_DISMISS;
    if (gSupport.update.enabled) {
        out[n++] = S_UPDATE;
        out[n++] = S_UPDATE_OPEN;
        out[n++] = S_UPDATE_CHECK;
    }
    if (!p4update_managed()) out[n++] = S_UPDATE_ON; /* under RecompLauncher the launcher updates the game: nothing to switch on */
#endif
    return n;
}

static void supportRow(int code, P3CfgRow *row)
{
    char *v = row->value;
    const size_t cap = sizeof row->value;

    switch (code) {
    case S_CRASH:
        row->kind = P3CFG_ROW_INFO;
        snprintf(row->label, sizeof row->label, "LAST RUN");
        snprintf(v, cap, "%s", gSupport.pending ? "Crashed" : "No crash");
        break;
    case S_SAVE:
        row->kind = P3CFG_ROW_ACTION;
        snprintf(row->label, sizeof row->label, "SAVE CRASH REPORT");
        break;
    case S_SAVES:
        row->kind = P3CFG_ROW_TOGGLE;
        snprintf(row->label, sizeof row->label, "INCLUDE MY SAVES");
        row->on = gSupport.include_saves;
        break;
    case S_WHERE:
        row->kind = P3CFG_ROW_INFO;
        snprintf(row->label, sizeof row->label, "REPORT FOLDER");
        snprintf(v, cap, "%s", gSupport.saved[0] ? "Saved" : gSupport.failure[0] ? gSupport.failure : S_WHERE_UNSAVED); /* the zip's name is in the log and in the folder */
        break;
    case S_OPEN:
        row->kind = P3CFG_ROW_ACTION;
        snprintf(row->label, sizeof row->label, "OPEN REPORT FOLDER");
        break;
    case S_DISMISS:
        row->kind = P3CFG_ROW_ACTION;
        snprintf(row->label, sizeof row->label, "DISMISS CRASH NOTICE");
        row->flags = gSupport.pending ? 0 : P3CFG_ROW_DISABLED;
        break;
    case S_UPDATE:
        row->kind = P3CFG_ROW_INFO;
        snprintf(row->label, sizeof row->label, "UPDATES");
        if (gSupport.update.checking) snprintf(v, cap, "Checking");
        else if (gSupport.update.state == P4UPDATE_AVAILABLE) snprintf(v, cap, "%.30s", gSupport.update.latest);
        else if (gSupport.update.state == P4UPDATE_CURRENT) snprintf(v, cap, "Up to date");
        else snprintf(v, cap, "%s", gSupport.update.failed ? "Failed" : "Not yet");
        row->flags = gSupport.update.state == P4UPDATE_AVAILABLE ? P3CFG_ROW_NEW : 0;
        break;
    case S_UPDATE_OPEN:
        row->kind = P3CFG_ROW_ACTION;
        snprintf(row->label, sizeof row->label, "OPEN RELEASE PAGE");
        row->flags = gSupport.update.state == P4UPDATE_AVAILABLE ? 0 : P3CFG_ROW_DISABLED;
        break;
    case S_UPDATE_CHECK:
        row->kind = P3CFG_ROW_ACTION;
        snprintf(row->label, sizeof row->label, "CHECK FOR UPDATES NOW");
        row->flags = gSupport.update.checking ? P3CFG_ROW_DISABLED : 0;
        break;
    case S_UPDATE_ON:
        row->kind = P3CFG_ROW_TOGGLE;
        snprintf(row->label, sizeof row->label, "CHECK FOR UPDATES");
        row->on = gSupport.update.enabled;
        break;
    default:
        break;
    }
}

static const char *supportHelp(int code)
{
    switch (code) {
    case S_CRASH: return "A crash report goes with an issue.";
    case S_SAVE: return "One zip of logs and settings. Nothing is sent.";
    case S_SAVES: return "Off by default. Adds your save files.";
#ifdef __vita__
    case S_WHERE: return "In ux0:data/Orpheus/Persona3FES, folder crash-reports.";
#else
    case S_WHERE: return "The crash-reports folder.";
    case S_OPEN: return "Opens that folder.";
    case S_DISMISS: return "Hides the NEW mark.";
    case S_UPDATE: return "Newest release on GitHub. NEW means newer.";
    case S_UPDATE_OPEN: return "Opens the release page.";
    case S_UPDATE_CHECK: return "Asks GitHub now.";
    case S_UPDATE_ON: return "One request a day. Off: no network.";
#endif
    default: return "";
    }
}

#ifndef __vita__
static int defaultOpener(const char *what, int is_folder)
{
    char url[2600];
    size_t o = 0;

    if (is_folder) {
        static const char hex[] = "0123456789ABCDEF";
        const unsigned char *p = (const unsigned char *)what;

        (void)p4_host_mkdir(what);
        o = (size_t)snprintf(url, sizeof url, "file://%s", what[0] == '/' ? "" : "/");
        for (; *p != '\0' && o + 4 < sizeof url; p++) {
            if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("-._~/:", *p) != NULL) {
                url[o++] = (char)*p;
            } else if (*p == '\\') {
                url[o++] = '/';
            } else {
                url[o++] = '%';
                url[o++] = hex[*p >> 4];
                url[o++] = hex[*p & 15];
            }
        }
        url[o] = '\0';
        what = url;
    }
    return SDL_OpenURL(what) ? 0 : -1;
}
#endif

static const char *dirSetting(const char *env, const char *key, const char *fallback, char *out, size_t cap)
{
    const char *v = p4_host_getenv(env);

    if (v == NULL || v[0] == '\0') v = p4cfg_get(key);
    if (v != NULL && v[0] != '\0') snprintf(out, cap, "%s", v);
    else snprintf(out, cap, "%s/%s", gSupport.dir, fallback);
    return out;
}

static void saveReport(void)
{
    P4ReportOptions o;
    char zip[1300], err[128], mods[1100], packs[1100], saves[1100];
    const char *slash;

    memset(&o, 0, sizeof o);
    o.profile_dir = gSupport.dir;
    o.mods_dir = dirSetting("P4PC_MOD_DIR", "mods.directory", "mods", mods, sizeof mods);
    o.packs_dir = dirSetting("P4PC_PACK_DIR", "packs.directory", "packs", packs, sizeof packs);
    o.save_dir = dirSetting("P4PC_SAVE_DIR", "game.save_dir", "save", saves, sizeof saves);
    o.include_saves = gSupport.include_saves;
    o.version = gSupport.version;
    o.build = p4_build_id();
    gSupport.failure[0] = '\0';
    if (p4report_create(&o, zip, sizeof zip, err, sizeof err) != 0) {
        snprintf(gSupport.failure, sizeof gSupport.failure, "%s", "Not saved");
        p4_settings_message(err[0] != '\0' ? err : "Could not save the report.");
        supportRefresh(1);
        return;
    }
    slash = strrchr(zip, '/');
    snprintf(gSupport.saved, sizeof gSupport.saved, "%.*s", (int)sizeof gSupport.saved - 1, slash != NULL ? slash + 1 : zip);
    for (char *c = gSupport.saved; *c != '\0'; c++)
        if ((unsigned char)*c < 0x20 || (unsigned char)*c > 0x7e) *c = '?';
    (void)p4report_ack(gSupport.dir);
    fprintf(stderr, "p4support: crash report saved as %s in the crash-reports folder\n", gSupport.saved);
#ifdef __vita__
    p4_settings_message("Report saved. Attach the zip where you downloaded this version.");
#else
    p4_settings_message("Report saved. Attach the zip to an issue.");
#endif
    supportRefresh(1);
}

static int activateSupport(int code)
{
    switch (code) {
    case S_SAVE:
        saveReport();
        break;
    case S_SAVES:
        gSupport.include_saves = !gSupport.include_saves;
        p4_settings_message(gSupport.include_saves ? "Saves will be in the next report." : "Saves are not in reports.");
        sound(P3CFG_SOUND_TOGGLE);
        break;
#ifndef __vita__
    case S_OPEN: {
        char folder[1200];

        if (p4report_folder(gSupport.dir, folder, sizeof folder) != 0 || defaultOpener(folder, 1) != 0)
            p4_settings_message("Could not open it. Look in the crash-reports folder beside orpheus.ini.");
        break;
    }
    case S_DISMISS:
        if (gSupport.pending) {
            if (p4report_ack(gSupport.dir) != 0) {
                p4_settings_message("Could not remember that. The mark stays.");
                return P3CFG_NOTHING;
            }
            p4_settings_message("Crash notice dismissed.");
        }
        break;
    case S_UPDATE_OPEN:
        if (gSupport.update.state == P4UPDATE_AVAILABLE && defaultOpener(gSupport.update.url, 0) != 0)
            p4_settings_message("Could not open the browser. See the project's releases page on GitHub.");
        break;
    case S_UPDATE_CHECK:
        p4_settings_message(p4update_check_now() == 0 ? "Checking for a newer release." : "Cannot check now.");
        break;
    case S_UPDATE_ON: {
        const int on = !p4update_enabled();

        if (p4update_set_enabled(on) != 0) {
            p4_settings_message("Could not save the setting.");
            return P3CFG_NOTHING;
        }
        if (on) (void)p4update_check_now();
        p4_settings_message(on ? "Update check on." : "Update check off. The game will not connect.");
        sound(P3CFG_SOUND_TOGGLE);
        break;
    }
#endif
    default:
        return P3CFG_NOTHING;
    }
    supportRefresh(1);
    return P3CFG_CHANGED;
}

/* A player run only: the profile folder is where orpheus.ini is. The update check starts here when its setting is on (p4update_init decides). */
void p4settings_init(void)
{
#ifndef __ANDROID__
    const char *ini = p4cfg_path();
    char dir[1100], *slash;

    const int player = p4cfg_player_run();

    /* a settings test (P4PC_SETTINGS_TEST=1 with its own P4PC_CONFIG file) has the SUPPORT list too, but never starts the update check */
    if ((!player && getenv("P4PC_SETTINGS_TEST") == NULL) || ini == NULL || gSupport.ready) return;
    snprintf(dir, sizeof dir, "%s", ini);
    slash = strrchr(dir, '/');
    if (slash == NULL) slash = strrchr(dir, '\\');
    if (slash != NULL) *slash = '\0';
    else snprintf(dir, sizeof dir, "."); /* P4PC_CONFIG=orpheus.ini: the working folder */
    memset(&gSupport, 0, sizeof gSupport);
    snprintf(gSupport.dir, sizeof gSupport.dir, "%s", dir);
    snprintf(gSupport.version, sizeof gSupport.version, "%s", p4_build_version() != NULL ? p4_build_version() : "");
#ifndef __vita__
    if (player) p4update_init(dir, gSupport.version);
#endif
    gSupport.ready = 1;
    supportRefresh(1);
    if (gSupport.pending) fprintf(stderr, "p4support: the last run ended unexpectedly; Config > SUPPORT saves a crash report for an issue\n");
    if (gSupport.update.state == P4UPDATE_AVAILABLE) fprintf(stderr, "p4support: %s is available: %s\n", gSupport.update.latest, gSupport.update.url);
#endif
}

/* ---- the API the screen uses ---- */

void p3cfg_begin(void)
{
    gOpen = 1;
    gView = P3CFG_VIEW_ROOT;
    gBack = 0;
    gSound = P3CFG_SOUND_NONE;
    gStatus[0] = '\0';
    gBinding = gConflict = gBindingRow = -1;
    supportRefresh(1);
}

void p3cfg_end(void)
{
    gOpen = 0;
    gView = P3CFG_VIEW_ROOT;
    gBinding = gConflict = gBindingRow = -1;
    gStatus[0] = '\0';
}

int p3cfg_view(void) { return gView; }

int p3cfg_count(void)
{
    int rows[P4_SETTINGS_EXTENSION_MAX + B_COUNT + 4];

    if (!p3cfg_enabled()) return 0;
    if (gView == P3CFG_VIEW_CONTROLS) return CONTROLS_ROWS;
    if (gView == P3CFG_VIEW_SUPPORT) {
        int s[S_COUNT];

        supportRefresh(0);
        return supportRows(s);
    }
    return rootRows(rows);
}

static void entryRow(const P4SettingsEntry *entry, int builtin, P3CfgRow *row, int index)
{
    char value[P4_SETTINGS_PAGE_VALUE_MAX] = "";
    const int previous = gActionRow;

    snprintf(row->label, sizeof row->label, "%.47s", entry->label);
    for (char *c = row->label; *c; c++) *c = (char)toupper((unsigned char)*c);
    if (entry->format) {
        gActionRow = index;
        entry->format(value, sizeof value, entry->userdata);
        gActionRow = previous;
    }
    if (entry->flags & P4_SETTINGS_TOGGLE) {
        row->kind = P3CFG_ROW_TOGGLE;
        row->on = !SDL_strcasecmp(value, "on");
    } else if (entry->flags & P4_SETTINGS_ACTION) {
        row->kind = P3CFG_ROW_ACTION;
        snprintf(row->value, sizeof row->value, "%.39s", value);
    } else {
        row->kind = P3CFG_ROW_VALUE;
        snprintf(row->value, sizeof row->value, "%.39s", value);
    }
    if (entry->restart || (builtin >= 0 && gRestart[builtin])) row->flags |= P3CFG_ROW_RESTART;
}

int p3cfg_row(int index, P3CfgRow *row)
{
    int rows[P4_SETTINGS_EXTENSION_MAX + B_COUNT + 4];

    memset(row, 0, sizeof *row);
    if (!p3cfg_enabled() || index < 0) return -1;
    if (gView == P3CFG_VIEW_CONTROLS) {
        if (index >= CONTROLS_ROWS) return -1;
        controlsRow(index, row, NULL);
        return 0;
    }
    if (gView == P3CFG_VIEW_SUPPORT) {
        int s[S_COUNT];
        const int n = supportRows(s);

        if (index >= n) return -1;
        supportRow(s[index], row);
        return 0;
    }
    {
        const int n = rootRows(rows);

        if (index >= n) return -1;
        if (rows[index] == ROW_CONTROLS) {
            row->kind = P3CFG_ROW_LINK;
            snprintf(row->label, sizeof row->label, "CONTROLS");
        } else if (rows[index] == ROW_SUPPORT) {
            row->kind = P3CFG_ROW_LINK;
            snprintf(row->label, sizeof row->label, "SUPPORT");
            supportRefresh(0);
            if (gSupport.pending || gSupport.update.state == P4UPDATE_AVAILABLE) {
                snprintf(row->value, sizeof row->value, "NEW");
                row->flags |= P3CFG_ROW_NEW;
            }
        } else {
            entryRow(rootEntry(rows[index]), rows[index] < ROW_EXT ? rows[index] : -1, row, index);
        }
    }
    return 0;
}

void p3cfg_help(int index, char *out, int capacity)
{
    int rows[P4_SETTINGS_EXTENSION_MAX + B_COUNT + 4];
    const char *text = "";

    out[0] = '\0';
    if (!p3cfg_enabled() || capacity <= 0) return;
    if (gStatus[0] && (gBinding >= 0 || SDL_GetTicks() < gStatusUntil) && (gStatusRow == index || gStatusRow < 0 || gView != P3CFG_VIEW_ROOT)) {
        snprintf(out, (size_t)capacity, "%s", gStatus);
        return;
    }
    if (gView == P3CFG_VIEW_CONTROLS) {
        text = index == CONTROLS_ROWS - 1 ? "Reset every key and pad binding." : "Confirm: change it. Left: clear it. Back: cancel.";
    } else if (gView == P3CFG_VIEW_SUPPORT) {
        int s[S_COUNT];

        if (index >= 0 && index < supportRows(s)) text = supportHelp(s[index]);
    } else if (index >= 0 && index < rootRows(rows)) {
        const int code = rows[index];

        if (code == ROW_CONTROLS) {
            text = "Keys and pad buttons.";
        } else if (code == ROW_SUPPORT) {
#ifdef __vita__
            text = "A crash report to send.";
#else
            text = "Crash report, update check.";
#endif
        } else {
            const P4SettingsEntry *entry = rootEntry(code);
            const int builtin = code < ROW_EXT ? code : -1;

            if (builtin >= 0 && envLocked(builtin)) {
                snprintf(out, (size_t)capacity, "%s is set in the environment: this row cannot change it.", kEnvs[builtin]);
                return;
            }
            if (entry->description) text = entry->description;
            if (entry->restart || (builtin >= 0 && gRestart[builtin])) {
                snprintf(out, (size_t)capacity, "%.120s (applies after a restart)", text);
                return;
            }
        }
    }
    snprintf(out, (size_t)capacity, "%s", text);
}

/* Video rows run at the end of the present: a window, fullscreen or render target must not change while the game is half way through drawing a frame. */
void p4_settings_native_frame_end(void)
{
    for (unsigned i = 0; i < gVideoCount; ++i) {
        const VideoAdjustment a = gVideoQueue[i];
        int rows[P4_SETTINGS_EXTENSION_MAX + B_COUNT + 4];
        const int previousView = gView;

        gView = a.view;
        if (a.view == P3CFG_VIEW_ROOT && a.row < rootRows(rows)) {
            const P4SettingsEntry *entry = rows[a.row] >= 0 ? rootEntry(rows[a.row]) : NULL;

            if (entry != NULL) {
                gActionRow = a.row;
                gSound = P3CFG_SOUND_TOGGLE;
                entry->adjust(a.direction, entry->userdata);
            }
        }
        gView = previousView;
    }
    gVideoCount = 0;
}

int p3cfg_activate(int index, int direction)
{
    int rows[P4_SETTINGS_EXTENSION_MAX + B_COUNT + 4];

    if (!p3cfg_enabled() || index < 0) return P3CFG_NOTHING;
    if (gView == P3CFG_VIEW_CONTROLS) {
        if (index >= CONTROLS_ROWS) return P3CFG_NOTHING;
        gActionRow = index;
        return activateControl(index, direction);
    }
    if (gView == P3CFG_VIEW_SUPPORT) {
        int s[S_COUNT];

        if (index >= supportRows(s) || direction != 0) return P3CFG_NOTHING;
        gActionRow = index;
        return activateSupport(s[index]);
    }
    if (index >= rootRows(rows)) return P3CFG_NOTHING;
    {
        const int code = rows[index];
        const P4SettingsEntry *entry;

        if (code == ROW_CONTROLS || code == ROW_SUPPORT) {
            if (direction != 0) return P3CFG_NOTHING;
            gView = code == ROW_CONTROLS ? P3CFG_VIEW_CONTROLS : P3CFG_VIEW_SUPPORT;
            if (gView == P3CFG_VIEW_SUPPORT) supportRefresh(1);
            sound(P3CFG_SOUND_OK);
            return P3CFG_ENTERED;
        }
        entry = rootEntry(code);
        if (code < ROW_EXT && envLocked(code)) {
            gActionRow = index;
            snprintf(gStatus, sizeof gStatus, "%s is set in the environment: this row cannot change it.", kEnvs[code]);
            gStatusRow = index;
            gStatusUntil = SDL_GetTicks() + 4000;
            sound(P3CFG_SOUND_BACK);
            return P3CFG_NOTHING;
        }
        if ((entry->flags & P4_SETTINGS_TOGGLE) == 0 && (entry->flags & P4_SETTINGS_ACTION) && direction != 0) return P3CFG_NOTHING;
        if (code < ROW_EXT && code != B_VOLUME && code != B_FRAMERATE && code != B_ASPECT && code != B_PARTY) {
            /* the video rows: queued to the end of the present, in order */
            if (gVideoCount == sizeof gVideoQueue / sizeof gVideoQueue[0]) {
                fputs("p4pc settings: video adjustment queue overflow\n", stderr);
                exit(1);
            }
            gVideoQueue[gVideoCount++] = (VideoAdjustment){index, direction, P3CFG_VIEW_ROOT};
            return P3CFG_CHANGED;
        }
        gActionRow = index;
        gSound = P3CFG_SOUND_OK;
        entry->adjust(direction, entry->userdata);
        return P3CFG_CHANGED;
    }
}

int p3cfg_back(void)
{
    if (gBinding >= 0) {
        cancelCapture();
        return 1;
    }
    if (gView != P3CFG_VIEW_ROOT) {
        gView = P3CFG_VIEW_ROOT;
        gStatus[0] = '\0';
        sound(P3CFG_SOUND_BACK);
        return 1;
    }
    return 0;
}

int p3cfg_take_back(void)
{
    const int r = gBack;

    gBack = 0;
    return r;
}

int p3cfg_capturing(void) { return gBinding >= 0; }

int p3cfg_take_sound(void)
{
    const int r = gSound;

    gSound = P3CFG_SOUND_NONE;
    return r;
}

/* ---- the request to open the screen, and the keys and buttons ---- */

/* Esc or F1 while the screen is closed asks for it; the request is served by p4_settings_service, which drives the real path (the camp's COMMAND menu > System > Config, or the
 * title's second list) with the input-script engine's state-keyed presses: a request the game's own gates refuse (an event, a battle, a locked field) times out and is dropped,
 * never forced or replayed. */
void p4_settings_open(void)
{
    if (p3cfg_enabled()) gRequest = 1;
}

/* Where a request starts from, as the input-script engine reads the game: a field with the hero free, or one of the title's lists. */
static const char kOpenMacro[] =
    "goto field if control\n"
    "goto t8 if title=8\n"
    "goto t17 if title=17\n"
    "goto t9 if title=9\n"
    "goto end\n"
    "label field\n"
    "press triangle\n"
    "wait tw=H_CampRootDraw:0:6 tw=H_CampRootDraw:0x28:1 timeout=900\n"
    "sleep 6\n"
    "spam down every=12 hold=2 until tw=H_CampRootDraw:0x10:6 timeout=900\n"
    "wait tw=H_CampRootDraw:0x28:1 timeout=300\n"
    "sleep 6\n"
    "press cross\n"
    "wait tw=H_CampSystemMenuDraw:0:3 tw=H_CampSystemMenuDraw:0x30:1 timeout=900\n"
    "spam down every=12 hold=2 until tw=H_CampSystemMenuDraw:4:4 timeout=900\n"
    "wait tw=H_CampSystemMenuDraw:0x30:1 timeout=300\n"
    "sleep 6\n"
    "press cross\n"
    "goto end\n"
    "label t8\n"
    "spam start every=30 until title=17 timeout=3000\n"
    "label t17\n"
    "wait title=17 title_ready stable=3 timeout=900\n"
    "press cross\n"
    "label t9\n"
    "wait title=9 title_ready stable=3 timeout=900\n"
    "spam down every=12 hold=2 until title=9 title_cursor=2 timeout=600\n"
    "wait title=9 title_ready title_cursor=2 stable=3 timeout=300\n"
    "press cross\n"
    "label end\n";

void p4_settings_service(void)
{
    if (!gRequest) return;
    gRequest = 0;
    if (gOpen) return;
    if (p4pc_input_macro(kOpenMacro) != 0) fprintf(stderr, "p4pc settings: another scripted input is running; the Config request is dropped\n");
}

static int mappedPadButton(int index)
{
    char key[40];

    bindingKey(16 + index, key, sizeof key);
    return SDL_GetGamepadButtonFromString(p4cfg_str(key, kDefaultPad[index]));
}

static void captureKey(SDL_Scancode key)
{
    if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_F1) {
        cancelCapture();
    } else if (key == SDL_SCANCODE_DELETE) {
        if (gBinding >= 0) captureBinding("none");
    } else if (gConflict >= 0) {
        bool keys[SDL_SCANCODE_COUNT] = {false};
        P4PadSnapshot pad;

        memset(&pad, 0, sizeof pad);
        keys[key] = true;
        p4pc_pad_keys_to_snapshot(keys, SDL_SCANCODE_COUNT, &pad);
        if (key == SDL_SCANCODE_RETURN || (pad.buttons & P4PC_PAD_CROSS)) {
            if (gBinding >= 0 && gPending[0]) commitBinding();
        } else if (pad.buttons & P4PC_PAD_CIRCLE) {
            cancelCapture();
        }
    } else if (gBinding < 16) {
        captureBinding(SDL_GetScancodeName(key));
    }
}

int p4_settings_event(const SDL_Event *event)
{
    if (!p3cfg_enabled()) return 0;
    if (event->type == SDL_EVENT_KEY_DOWN) {
        const SDL_Scancode key = event->key.scancode;

        if (gBinding >= 0) {
            if (!event->key.repeat && key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT) captureKey(key);
            return 1;
        }
        if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_F1) {
            if (!event->key.repeat) {
                if (gOpen) gBack = 1;
                else if (p4pc_input_macro_running()) p4pc_input_macro_cancel(); /* Esc again while the screen is being opened: never mind */
                else p4_settings_open();
            }
            return 1;
        }
        return 0; /* the game's own pad code owns navigation, confirm and cancel */
    }
    if (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && event->gaxis.which == gSelectedPad) return gBinding >= 0;
    if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        const int b = event->gbutton.button;

        if (gBinding < 0) return 0;
        if (gConflict >= 0) {
            if (b == mappedPadButton(4)) {
                if (gPending[0]) commitBinding();
            } else if (b == mappedPadButton(5)) {
                cancelCapture();
            }
        } else if (gBinding >= 16) {
            captureBinding(SDL_GetGamepadStringForButton((SDL_GamepadButton)b));
        } else if (b == mappedPadButton(5)) {
            cancelCapture();
        }
        return 1;
    }
    return gBinding >= 0 && event->type == SDL_EVENT_GAMEPAD_BUTTON_UP;
}

/* Select + Start held for 0.6 s. */
void p4_settings_pad(SDL_Gamepad *pad)
{
    static Uint64 held;
    static int triggered;
    const Uint64 now = SDL_GetTicks();

    gSelectedPad = pad ? SDL_GetGamepadID(pad) : 0;
    if (!p3cfg_enabled()) return;
    if (pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK) && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START)) {
        if (!held) held = now;
        if (!triggered && now - held >= 600) {
            if (gBinding >= 0) cancelCapture();
            else if (gOpen) gBack = 1;
            else p4_settings_open();
            triggered = 1;
        }
    } else {
        held = 0;
        triggered = 0;
    }
}
