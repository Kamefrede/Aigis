/* See mods_folder.h, docs/MODS.md (players) and docs/p3/MODS-FILES.md (the contract).
 *
 * The folder is indexed once, before the VFS mounts, into a sorted table of canonical keys (upper case, '/'-separated, relative to the
 * folder: "DATA/FIELD/F001.BIN", "BTL/BATTLE/MSG.TBL", "BGM/01.ADX") with the name each has on the host. vfs.c asks the table through
 * its indexed-layer interface (P4VfsPathIndex): a key the table does not hold is never looked up on the host, so a missing mod file costs
 * a binary search and nothing else, and case never matters (Aemulus upper-cases its output on Windows; a folder copied to Linux keeps
 * whatever case it has). The layout is the one the PCSX2 HostFS patch reads: one folder per CVM container named after it, the disc root
 * at the top; vfs.c already qualifies every disc file with its container, so the keys need no translation. */
#define _POSIX_C_SOURCE 200809L

#include "mods_folder.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vfs.h"
#include "reloaded.h"
#include "p4pc/content_digest.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif

#define MODS_KEY_MAX 512
#define MODS_DEPTH_MAX 24
#define MODS_ENTRIES_MAX 400000
#define MODS_REPORT_MAX 4000

typedef struct {
    char *key;      /* canonical: upper case, '/'-separated */
    char *relative; /* host spelling, '/'-separated */
    P4OSEntryFacts facts;
    unsigned char directory, reported;
} ModEntry;


static char upper_ascii(char c) { return (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c); }

static int ascii_casecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = (unsigned char)upper_ascii(*a), y = (unsigned char)upper_ascii(*b);
        if (x != y || x == 0) return x - y;
    }
}

static int ascii_casecmp_n(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int x = (unsigned char)upper_ascii(a[i]), y = (unsigned char)upper_ascii(b[i]);
        if (x != y || x == 0) return x - y;
    }
    return 0;
}

static int ends_with_ci(const char *name, const char *suffix)
{
    size_t n = strlen(name), s = strlen(suffix);
    return n >= s && ascii_casecmp(name + n - s, suffix) == 0;
}

/* ---- the command line ------------------------------------------------------------------------------------------------------------- */

static void copy_arg(char *out, const char *value)
{
    snprintf(out, P4MODS_PATH_MAX, "%s", value);
}

/* The folder part of a path ("" for a bare name: the current folder). */
static void parent_dir(const char *path, char *out, size_t cap)
{
    const char *slash = strrchr(path, '/'), *back = strrchr(path, '\\');
    if (back != NULL && (slash == NULL || back > slash)) slash = back;
    if (slash == NULL) {
        snprintf(out, cap, ".");
        return;
    }
    if (slash == path) {
        snprintf(out, cap, "%c", *slash);
        return;
    }
    snprintf(out, cap, "%.*s", (int)(slash - path), path);
    if (strlen(out) == 2 && out[1] == ':') snprintf(out, cap, "%.*s", (int)(slash - path + 1), path); /* "C:\" */
}

/* PCSX2 options that take the next argument as their value, and the ones that take none. Both are accepted and do nothing here. */
static int pcsx2_option(const char *arg, int *takes_value)
{
    static const char *const flags[] = {"-nogui", "--nogui", "-fastboot", "-slowboot", "-fullscreen", "--fullscreen", "-nofullscreen",
                                        "--windowed", "-batch", "-bigpicture", "-portable", "-earlyconsolelog", "--console", "-console",
                                        "--noguiprompt", "-setupwizard", "--fullboot", "-nofastboot"};
    static const char *const valued[] = {"-bios", "-state", "-statefile", "-logfile", "-gameargs", "-disc", "--cfg", "--cfgpath"};
    *takes_value = 0;
    for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++)
        if (strcmp(arg, flags[i]) == 0) return 1;
    for (size_t i = 0; i < sizeof valued / sizeof valued[0]; i++)
        if (strcmp(arg, valued[i]) == 0) { *takes_value = 1; return 1; }
    return 0;
}

int p4mods_parse_args(int argc, char **argv, P4ModsLaunch *out)
{
    int i, pcsx2 = 0, mods = 0, reloaded = 0, takes;

    memset(out, 0, sizeof *out);
    if (argc < 2 || argv == NULL || argv[1] == NULL) return P4MODS_LAUNCH_NONE;
    /* Only a launch that starts with one of these is ours; anything else (an ELF path, --help, --import-save) stays the loader's. */
    if (strcmp(argv[1], "--mods") == 0 || strncmp(argv[1], "--mods=", 7) == 0) {
        mods = 1;
    } else if (strcmp(argv[1], "--reloaded") == 0 || strncmp(argv[1], "--reloaded=", 11) == 0) {
        reloaded = 1;
    } else if (strcmp(argv[1], "-elf") == 0 || strncmp(argv[1], "--elf=", 6) == 0 || strcmp(argv[1], "--") == 0 ||
               pcsx2_option(argv[1], &takes)) {
        pcsx2 = 1;
    } else {
        return P4MODS_LAUNCH_NONE;
    }
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--mods") == 0) {
            if (i + 1 >= argc) { snprintf(out->error, sizeof out->error, "--mods needs a folder"); break; }
            copy_arg(out->mods, argv[++i]);
            mods = 1;
        } else if (strncmp(a, "--mods=", 7) == 0) {
            copy_arg(out->mods, a + 7);
            mods = 1;
        } else if (strcmp(a, "--reloaded") == 0) {
            copy_arg(out->reloaded, "auto"); /* Reloaded-II's own settings, found where Reloaded-II keeps them (reloaded.h) */
            reloaded = 1;
        } else if (strncmp(a, "--reloaded=", 11) == 0) {
            copy_arg(out->reloaded, a[11] ? a + 11 : "auto");
            reloaded = 1;
        } else if (strcmp(a, "-elf") == 0) {
            if (i + 1 >= argc) { snprintf(out->error, sizeof out->error, "-elf needs a file"); break; }
            copy_arg(out->elf, argv[++i]);
            pcsx2 = 1;
        } else if (strncmp(a, "--elf=", 6) == 0) {
            copy_arg(out->elf, a + 6);
            pcsx2 = 1;
        } else if (strcmp(a, "--") == 0) {
            if (i + 1 < argc) copy_arg(out->iso, argv[++i]);
            pcsx2 = 1;
        } else if (strcmp(a, "-disc") == 0 && i + 1 < argc) {
            copy_arg(out->iso, argv[++i]);
        } else if (pcsx2_option(a, &takes)) {
            out->ignored++;
            if (takes && i + 1 < argc) i++;
        } else if (a[0] == '-' && a[1] != '\0') {
            out->ignored++; /* a PCSX2 option of another version: harmless here */
        } else if (a[0] != '\0') {
            copy_arg(out->iso, a); /* PCSX2's positional argument: the disc */
        }
    }
    if (out->mods[0] == '\0' && out->elf[0] != '\0') parent_dir(out->elf, out->mods, sizeof out->mods);
    out->kind = pcsx2 ? P4MODS_LAUNCH_PCSX2 : mods ? P4MODS_LAUNCH_MODS : reloaded ? P4MODS_LAUNCH_RELOADED : P4MODS_LAUNCH_NONE;
    return out->kind;
}

#ifdef _WIN32
/* The Microsoft C runtime's rules (CommandLineToArgvW without shell32): 2n backslashes + quote = n backslashes and a quote toggle,
 * 2n+1 backslashes + quote = n backslashes and a literal quote, other backslashes as they are; "" inside quotes is a literal quote. */
static int split_command_line(const wchar_t *line, char ***out_argv)
{
    size_t length = wcslen(line);
    wchar_t *buffer = malloc((length + 1) * sizeof *buffer);
    char **list = calloc(length / 2 + 2, sizeof *list);
    int count = 0;
    const wchar_t *p = line;

    if (buffer == NULL || list == NULL) {
        free(buffer);
        free(list);
        return -1;
    }
    /* argv[0]: up to the first space, quotes only grouping (no backslash rules) */
    while (*p == L' ' || *p == L'\t') p++;
    for (int pass = 0; *p != L'\0'; pass++) {
        size_t n = 0;
        int quoted = 0;
        while (*p == L' ' || *p == L'\t') p++;
        if (*p == L'\0') break;
        if (pass == 0) {
            while (*p != L'\0' && (quoted || (*p != L' ' && *p != L'\t'))) {
                if (*p == L'"') quoted = !quoted;
                else buffer[n++] = *p;
                p++;
            }
        } else {
            while (*p != L'\0' && (quoted || (*p != L' ' && *p != L'\t'))) {
                if (*p == L'\\') {
                    size_t slashes = 0;
                    while (*p == L'\\') { slashes++; p++; }
                    if (*p == L'"') {
                        for (size_t k = 0; k < slashes / 2; k++) buffer[n++] = L'\\';
                        if (slashes % 2) { buffer[n++] = L'"'; p++; }
                    } else {
                        for (size_t k = 0; k < slashes; k++) buffer[n++] = L'\\';
                    }
                } else if (*p == L'"') {
                    if (quoted && p[1] == L'"') { buffer[n++] = L'"'; p += 2; }
                    else { quoted = !quoted; p++; }
                } else {
                    buffer[n++] = *p++;
                }
            }
        }
        buffer[n] = L'\0';
        int bytes = WideCharToMultiByte(CP_UTF8, 0, buffer, -1, NULL, 0, NULL, NULL);
        char *utf8 = bytes > 0 ? malloc((size_t)bytes) : NULL;
        if (utf8 == NULL || WideCharToMultiByte(CP_UTF8, 0, buffer, -1, utf8, bytes, NULL, NULL) <= 0) {
            free(utf8);
            for (int k = 0; k < count; k++) free(list[k]);
            free(list);
            free(buffer);
            return -1;
        }
        list[count++] = utf8;
    }
    free(buffer);
    *out_argv = list;
    return count;
}
#endif

int p4mods_launch_args(int argc, char **argv, P4ModsLaunch *out)
{
#ifdef _WIN32
    char **wide_argv = NULL;
    int wide_argc = split_command_line(GetCommandLineW(), &wide_argv);
    if (wide_argc == argc && wide_argc > 0) {
        int kind = p4mods_parse_args(wide_argc, wide_argv, out);
        for (int i = 0; i < wide_argc; i++) free(wide_argv[i]);
        free(wide_argv);
        return kind;
    }
    if (wide_argc > 0) {
        for (int i = 0; i < wide_argc; i++) free(wide_argv[i]);
        free(wide_argv);
    }
#endif
    return p4mods_parse_args(argc, argv, out);
}

int p4mods_overlaps(const char *mods, const char *protected_dir)
{
    char a[P4MODS_PATH_MAX], b[P4MODS_PATH_MAX];
    size_t la, lb, shorter;

    if (mods == NULL || protected_dir == NULL || !mods[0] || !protected_dir[0]) return 0;
    if (p4_os_resolved_path(mods, a, sizeof a) != 0) snprintf(a, sizeof a, "%s", mods);
    if (p4_os_resolved_path(protected_dir, b, sizeof b) != 0) snprintf(b, sizeof b, "%s", protected_dir);
    for (char *p = a; *p; p++) if (*p == '\\') *p = '/';
    for (char *p = b; *p; p++) if (*p == '\\') *p = '/';
    la = strlen(a);
    lb = strlen(b);
    while (la > 1 && a[la - 1] == '/') a[--la] = '\0';
    while (lb > 1 && b[lb - 1] == '/') b[--lb] = '\0';
    shorter = la < lb ? la : lb;
#ifdef _WIN32
    for (size_t i = 0; i < shorter; i++)
        if (upper_ascii(a[i]) != upper_ascii(b[i])) return 0;
#else
    if (strncmp(a, b, shorter) != 0) return 0;
#endif
    /* the same folder, or the protected one lies inside the mods folder (a mods folder inside Orpheus's data folder is fine) */
    if (la == lb) return 1;
    return la < lb && (b[la] == '/' || a[la - 1] == '/');
}

/* ---- the index -------------------------------------------------------------------------------------------------------------------- */

/* One read-only layer: the Aemulus mods folder, or one Reloaded-II mod's game files. Later layers win (vfs.c). */
typedef struct {
    char root[P4MODS_PATH_MAX];
    char label[P4MODS_PATH_MAX];  /* "the mods folder" / "Reloaded-II mod <id>", for the log */
    char provider[200];           /* vfs origin: "mods" / "reloaded:<id>" */
    int package;                  /* a mod's own files (not a built output): Aemulus-only inputs are not game files */
    int folders_only;             /* the mod folder itself is an Aemulus package: its top-level files are metadata */
    ModEntry *entries;
    int count, capacity, files, collisions, skipped;
    int incomplete;               /* entries that could not be indexed (a name or path too long, too deep, an unreadable folder): the gate
                                   * refuses such a layer (no partial scan is ever planned) */
} ModLayer;

static ModLayer *layers[P4MODS_LAYERS_MAX];
static int layer_count;
static int mods_registered;
static const P4ModsGuard *mods_guard; /* the launch plan's (src/platform/mod/modgate.c); NULL: no gate, as before */

void p4mods_set_guard(const P4ModsGuard *guard) { mods_guard = guard; }

static int add_entry(ModLayer *layer, const char *relative, int directory, const P4OSEntryFacts *facts)
{
    char key[MODS_KEY_MAX];
    size_t n = strlen(relative);

    if (n >= sizeof key) { layer->incomplete++; return 0; } /* longer than any game path: never asked for (the gate refuses the layer) */
    for (size_t i = 0; i <= n; i++) key[i] = upper_ascii(relative[i]);
    if (layer->count == layer->capacity) {
        int capacity = layer->capacity ? layer->capacity * 2 : 1024;
        ModEntry *grown;
        if (layer->count >= MODS_ENTRIES_MAX) return -1;
        grown = realloc(layer->entries, (size_t)capacity * sizeof *grown);
        if (grown == NULL) return -1;
        layer->entries = grown;
        layer->capacity = capacity;
    }
    ModEntry *e = &layer->entries[layer->count];
    e->key = strdup(key);
    e->relative = strdup(relative);
    if (e->key == NULL || e->relative == NULL) {
        free(e->key);
        free(e->relative);
        return -1;
    }
    e->facts = *facts;
    e->directory = (unsigned char)(directory != 0);
    e->reported = 0;
    layer->count++;
    if (!directory) layer->files++;
    return 0;
}

typedef struct {
    char name[260];
    P4OSEntryFacts facts;
} WalkEntry;

typedef struct {
    int failed, toolong;
    WalkEntry *entries;
    int count, capacity;
} Walk;

static void collect_entry(const char *name, const P4OSEntryFacts *facts, void *user)
{
    Walk *w = user;
    if (strlen(name) >= sizeof w->entries->name) { w->toolong = 1; return; }
    if (w->count == w->capacity) {
        int capacity = w->capacity ? w->capacity * 2 : 64;
        WalkEntry *grown = realloc(w->entries, (size_t)capacity * sizeof *grown);
        if (grown == NULL) { w->failed = 1; return; }
        w->entries = grown;
        w->capacity = capacity;
    }
    memcpy(w->entries[w->count].name, name, strlen(name) + 1);
    w->entries[w->count++].facts = *facts;
}

/* Inputs of Aemulus's Build or of PCSX2 inside a package (docs/p3/MODS-FILES.md): never game files, so a package layer leaves them out
 * (reloaded.c names them to the player). */
static int aemulus_input_dir(const char *name)
{
    static const char *const dirs[] = {"cheats", "cheats_ws", "texture_override", "tblpatches", "spdpatches", "binarypatches"}; /* Aemulus's or PCSX2's */
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++)
        if (ascii_casecmp(name, dirs[i]) == 0) return 1;
    return 0;
}

/* The files Aemulus's Build never copies into its output (its list, by extension, anywhere in a package), so that one package gives the same
 * game files read natively as through Aemulus: its metadata (Package.xml, Preview.png, ModConfig.json, readme .txt), archives, programs, and the
 * inputs it compiles or applies itself (.flow/.msg scripts, .tbp/.tblpatch table patches, .bp binary patches, mods.aem, .pnach code patches). */
static int aemulus_input_file(const char *name)
{
    static const char *const ext[] = {".pnach", ".tbp", ".tblpatch", ".flow", ".msg", ".bp", ".aem", ".xml", ".png", ".jpg", ".7z", ".zip",
                                      ".rar", ".bat", ".txt", ".json", ".exe", ".dll", ".back"};
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; i < sizeof ext / sizeof ext[0]; i++)
        if (ends_with_ci(name, ext[i])) return 1;
    /* preview.<anything> */
    return dot != NULL && dot - name == 7 && ascii_casecmp_n(name, "preview", 7) == 0;
}

/* One folder: its regular files and folders (links, devices and the like are left out, as vfs.c refuses them in an indexed layer). */
static int walk_dir(ModLayer *layer, const char *host, const char *relative, int depth)
{
    Walk w;
    int rc = 0;

    memset(&w, 0, sizeof w);
    if (depth > MODS_DEPTH_MAX) { layer->incomplete++; return 0; }
    if (p4_os_list_dir_facts(host, collect_entry, &w) != 0 || w.failed) {
        free(w.entries);
        if (!w.failed && depth > 0) layer->incomplete++; /* an unreadable sub-folder */
        return w.failed ? -1 : (depth == 0 ? -1 : 0);
    }
    if (w.toolong) layer->incomplete++;
    for (int i = 0; i < w.count && rc == 0; i++) {
        char child_host[P4MODS_PATH_MAX + MODS_KEY_MAX], child_relative[MODS_KEY_MAX];
        const char *name = w.entries[i].name;
        const P4OSEntryFacts *facts = &w.entries[i].facts;

        if (snprintf(child_host, sizeof child_host, "%s/%s", host, name) >= (int)sizeof child_host ||
            snprintf(child_relative, sizeof child_relative, "%s%s%s", relative, relative[0] ? "/" : "", name) >= (int)sizeof child_relative) {
            layer->skipped++;
            layer->incomplete++;
            continue;
        }
        if (facts->is_dir) {
            if (layer->package && aemulus_input_dir(name)) {
                layer->skipped++;
                continue;
            }
            rc = add_entry(layer, child_relative, 1, facts);
            if (rc == 0) rc = walk_dir(layer, child_host, child_relative, depth + 1);
        } else if (facts->is_file) {
            /* Aemulus keeps the game executable (and a disc image) at the top of its output folder; neither is a game file. A package's
             * top-level files (Package.xml, Preview.png, ModConfig.json) are its metadata. */
            if ((depth == 0 && (ends_with_ci(name, ".elf") || ends_with_ci(name, ".iso") || layer->folders_only)) ||
                (layer->package && aemulus_input_file(name))) {
                layer->skipped++;
                continue;
            }
            rc = add_entry(layer, child_relative, 0, facts);
        } else {
            layer->skipped++;
        }
    }
    free(w.entries);
    return rc;
}

static int compare_entries(const void *a, const void *b)
{
    const ModEntry *x = a, *y = b;
    int c = strcmp(x->key, y->key);
    return c ? c : strcmp(x->relative, y->relative);
}

static int find_key(const ModLayer *layer, const char *key)
{
    int lo = 0, hi = layer->count;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        int c = strcmp(layer->entries[mid].key, key);
        if (c == 0) return mid;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return -1;
}

static const char *mods_resolve(const char *canonical, void *user)
{
    ModLayer *layer = user;
    int i;
    if (canonical == NULL) return NULL;
    if (canonical[0] == '\0') return "";
    i = find_key(layer, canonical);
    if (i < 0) return NULL;
    if (!layer->entries[i].directory && mods_guard != NULL && mods_guard->open != NULL) {
        /* the gate checks the file is still the one its plan froze (it stops the game when not) */
        char host[P4MODS_PATH_MAX + MODS_KEY_MAX + 2];
        snprintf(host, sizeof host, "%s/%s", layer->root, layer->entries[i].relative);
        if (mods_guard->open(layer->provider, layer->entries[i].key, host, mods_guard->user) != 0) return NULL;
    }
    if (!layer->entries[i].directory && !layer->entries[i].reported) {
        layer->entries[i].reported = 1;
        fprintf(stderr, "p3pc: mods: the game reads %s from %s\n", layer->entries[i].key, layer->label);
    }
    return layer->entries[i].relative;
}

/* The immediate children of a folder (canonical, "" for the top). 0 found, 1 absent, -1 the visitor failed. */
static int mods_list(const char *canonical_directory, P4VfsPathVisitor visitor, void *visitor_user, void *index_user)
{
    const ModLayer *layer = index_user;
    char prefix[MODS_KEY_MAX + 1];
    size_t n = strlen(canonical_directory);
    int lo = 0, hi = layer->count;
    if (n) {
        int i = find_key(layer, canonical_directory);
        if (i < 0 || !layer->entries[i].directory || n + 1 >= sizeof prefix) return 1;
        memcpy(prefix, canonical_directory, n);
    }
    prefix[n] = '/';
    prefix[n + 1] = '\0';
    /* every key below "D/" sorts in one run starting at the first key >= "D/" (the top: every key) */
    while (n && lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (strcmp(layer->entries[mid].key, prefix) < 0) lo = mid + 1;
        else hi = mid;
    }
    for (int i = n ? lo : 0; i < layer->count; i++) {
        const char *rest = layer->entries[i].key + (n ? n + 1 : 0);
        if (n && strncmp(layer->entries[i].key, prefix, n + 1) != 0) break;
        if (strchr(rest, '/') != NULL) continue;
        if (visitor(layer->entries[i].relative, layer->entries[i].directory, visitor_user) < 0) return -1;
    }
    return 0;
}

static void free_layer(ModLayer *layer)
{
    if (layer == NULL) return;
    for (int i = 0; i < layer->count; i++) {
        free(layer->entries[i].key);
        free(layer->entries[i].relative);
    }
    free(layer->entries);
    free(layer);
}

/* Indexes `dir` into a new layer (NULL when unusable: logged). */
static ModLayer *index_layer(const char *dir, const char *label, const char *provider, int package, int folders_only)
{
    ModLayer *layer;
    size_t n = strlen(dir);
    int w;

    if (n >= sizeof layer->root) {
        fprintf(stderr, "p3pc: mods: the path of %s is too long\n", label);
        return NULL;
    }
    layer = calloc(1, sizeof *layer);
    if (layer == NULL) return NULL;
    memcpy(layer->root, dir, n + 1);
    snprintf(layer->label, sizeof layer->label, "%s", label);
    snprintf(layer->provider, sizeof layer->provider, "%s", provider);
    layer->package = package;
    layer->folders_only = folders_only;
    while (n > 1 && (layer->root[n - 1] == '/' || layer->root[n - 1] == '\\') && !(n == 3 && layer->root[1] == ':')) layer->root[--n] = '\0';
    if (!p4_os_is_dir_nofollow(layer->root)) {
        fprintf(stderr, "p3pc: mods: %s (%s) is not a folder\n", layer->root, label);
        free_layer(layer);
        return NULL;
    }
    if (walk_dir(layer, layer->root, "", 0) != 0) {
        fprintf(stderr, "p3pc: mods: cannot read %s (%s)\n", layer->root, label);
        free_layer(layer);
        return NULL;
    }
    if (layer->count > 1) qsort(layer->entries, (size_t)layer->count, sizeof *layer->entries, compare_entries);
    /* Two names that differ only in case (possible on Linux): the first in byte order wins, the others are reported and left out. */
    w = 0;
    for (int i = 0; i < layer->count; i++) {
        ModEntry *e = layer->entries;
        if (w > 0 && strcmp(e[w - 1].key, e[i].key) == 0) {
            fprintf(stderr, "p3pc: mods: %s and %s differ only in case: using %s\n", e[w - 1].relative, e[i].relative, e[w - 1].relative);
            if (!e[i].directory) layer->files--;
            free(e[i].key);
            free(e[i].relative);
            layer->collisions++;
            continue;
        }
        e[w++] = e[i];
    }
    layer->count = w;
    return layer;
}

/* the gate's check of a layer against the plan (its position in the mount and its files) */
static int guard_layer(const ModLayer *layer, int position)
{
    const char **keys;
    long long *sizes;
    int n = 0, rc;
    if (mods_guard == NULL || mods_guard->layer == NULL) return 0;
    keys = malloc((size_t)(layer->files ? layer->files : 1) * sizeof *keys);
    sizes = malloc((size_t)(layer->files ? layer->files : 1) * sizeof *sizes);
    if (keys == NULL || sizes == NULL) {
        free(keys);
        free(sizes);
        return -1;
    }
    for (int i = 0; i < layer->count && n < layer->files; i++)
        if (!layer->entries[i].directory) {
            keys[n] = layer->entries[i].key;
            sizes[n++] = (long long)layer->entries[i].facts.size;
        }
    rc = mods_guard->layer(layer->provider, position, n, keys, sizes, mods_guard->user);
    free(keys);
    free(sizes);
    return rc;
}

static int add_layer(ModLayer *layer)
{
    static const P4VfsPathIndex index = {mods_resolve, mods_list};
    if (layer_count >= P4MODS_LAYERS_MAX || guard_layer(layer, layer_count) != 0 ||
        vfs_override_register(layer->root, layer->provider, &index, layer) != 0) return -1;
    layers[layer_count++] = layer;
    return 0;
}

int p4mods_file_count(void)
{
    int files = 0;
    for (int i = 0; i < layer_count; i++) files += layers[i]->files;
    return mods_registered ? files : 0;
}

int p4mods_layer_count(void) { return mods_registered ? layer_count : 0; }

int p4mods_replaces_data(const char *key)
{
    char labelled[MODS_KEY_MAX + 6];

    if (!mods_registered || snprintf(labelled, sizeof labelled, "DATA/%s", key) >= (int)sizeof labelled) return 0;
    for (int i = 0; i < layer_count; i++) {
        const int plain = find_key(layers[i], key), data = find_key(layers[i], labelled);

        if ((plain >= 0 && !layers[i]->entries[plain].directory) || (data >= 0 && !layers[i]->entries[data].directory)) return 1;
    }
    return 0;
}

/* The Reloaded-II mods (reloaded.h), all or none: a set that cannot be loaded whole is not loaded at all (the log says why). Without a gate
 * only (with the gate, p4mods_register mounts the staged layers). */
static void register_reloaded(void)
{
    const P4ReloadedPlan *plan = p4reloaded_plan();
    ModLayer *staged[P4RL_MODS_MAX];
    int count = 0, registered = 0, ok = 1, files = 0;
    const int before = layer_count;

    if (plan == NULL || plan->state != P4RL_READY) return;
    for (int i = 0; i < plan->count && ok; i++) {
        const P4ReloadedMod *m = &plan->mods[i];
        char label[P4MODS_PATH_MAX], provider[200];
        if (m->data[0] == '\0') continue;
        snprintf(label, sizeof label, "Reloaded-II mod %s", m->id);
        snprintf(provider, sizeof provider, "reloaded:%s", m->id);
        staged[count] = index_layer(m->data, label, provider, 1, m->package_root);
        if (staged[count] == NULL) ok = 0;
        else files += staged[count++]->files;
    }
    if (ok && layer_count + count > P4MODS_LAYERS_MAX) ok = 0;
    for (int i = 0; i < count && ok; i++) {
        if (add_layer(staged[i]) != 0) {
            fprintf(stderr, "p3pc: reloaded: cannot add %s to the file system\n", staged[i]->label);
            ok = 0;
            break;
        }
        registered++;
    }
    if (!ok) {
        fprintf(stderr, "p3pc: reloaded: Reloaded-II's mods are not used this time (see above); the game starts without them\n");
        for (int k = registered; k < count; k++) free_layer(staged[k]); /* staged, never registered */
        if (registered > 0) {
            /* roll back to the layers before the Reloaded set (exactly `before` of them, whatever was staged): clear and re-register */
            ModLayer *kept[P4MODS_LAYERS_MAX];
            static const P4VfsPathIndex index = {mods_resolve, mods_list};
            int keep = before;
            for (int k = 0; k < keep; k++) kept[k] = layers[k];
            vfs_override_clear();
            for (int k = keep; k < layer_count; k++) {
                free_layer(layers[k]); /* no longer referenced by the VFS */
                layers[k] = NULL;
            }
            layer_count = 0;
            for (int k = 0; k < keep; k++)
                if (vfs_override_register(kept[k]->root, kept[k]->provider, &index, kept[k]) == 0) layers[layer_count++] = kept[k];
        }
        return;
    }
    fprintf(stderr, "p3pc: reloaded: %d mods with game files, %d files indexed%s\n", count, files, count ? "" : " (nothing changes)");
}

/* ---- the gate's staging: the indices the plan was made from are the layers that mount ---- */

static ModLayer *staged_layers[P4MODS_LAYERS_MAX];
static int staged_count;

int p4mods_staged_count(void) { return staged_count; }

void p4mods_unstage_all(void)
{
    for (int i = 0; i < staged_count; i++) {
        free_layer(staged_layers[i]);
        staged_layers[i] = NULL;
    }
    staged_count = 0;
}

int p4mods_stage(const char *dir, const char *label, const char *provider, int package, int folders_only, P4ModsVisit visit, void *user)
{
    ModLayer *layer;
    if (staged_count >= P4MODS_LAYERS_MAX || mods_registered) {
        fprintf(stderr, "p3pc: mods: %s cannot be staged (%s)\n", label, mods_registered ? "the file system is already mounted" : "too many layers");
        return -1;
    }
    layer = index_layer(dir, label, provider, package, folders_only);
    if (layer == NULL) return -1;
    if (layer->incomplete) {
        fprintf(stderr, "p3pc: mods: %s: %d entries cannot be indexed (a name or path too long, too deep, or an unreadable folder)\n", label,
                layer->incomplete);
        free_layer(layer);
        return -1;
    }
    for (int i = 0; i < layer->count; i++)
        if (!layer->entries[i].directory) visit(layer->entries[i].key, layer->entries[i].relative, &layer->entries[i].facts, user);
    staged_layers[staged_count++] = layer;
    return 0;
}

static void digest_text(P4ContentDigest *d, const char *text) { p4_content_digest_update(d, text, strlen(text) + 1); } /* NUL-delimited */

int p4mods_set_digest(int mounted, char out[65])
{
    ModLayer *const *set = mounted ? layers : staged_layers;
    const int n = mounted ? (mods_registered ? layer_count : 0) : staged_count;
    P4ContentDigest d;
    char num[64];
    p4_content_digest_begin(&d);
    digest_text(&d, "orpheus-mount-set 1");
    snprintf(num, sizeof num, "%d", n);
    digest_text(&d, num);
    for (int l = 0; l < n; l++) {
        const ModLayer *layer = set[l];
        snprintf(num, sizeof num, "%d %d", l, layer->files);
        digest_text(&d, num);
        digest_text(&d, layer->provider);
        for (int i = 0; i < layer->count; i++) {
            if (layer->entries[i].directory) continue;
            digest_text(&d, layer->entries[i].key);
            snprintf(num, sizeof num, "%lld", (long long)layer->entries[i].facts.size);
            digest_text(&d, num);
        }
    }
    p4_content_digest_end(&d, out);
    return 0;
}

/* With the gate: the staged layers, all of them in plan order or none (a refusal of any one clears the VFS's mod layers again). */
static int register_staged(void)
{
    static const P4VfsPathIndex index = {mods_resolve, mods_list};
    int ok = 1;
    for (int i = 0; i < staged_count && ok; i++) {
        ModLayer *layer = staged_layers[i];
        if (layer_count >= P4MODS_LAYERS_MAX || guard_layer(layer, layer_count) != 0 ||
            vfs_override_register(layer->root, layer->provider, &index, layer) != 0) {
            fprintf(stderr, "p3pc: mods: %s cannot join the file system: no mod layer is mounted\n", layer->label);
            ok = 0;
            break;
        }
        layers[layer_count++] = layer;
    }
    if (!ok) {
        vfs_override_clear();
        layer_count = 0; /* the layers stay owned by the staged list (freed with it) */
        for (int i = 0; i < P4MODS_LAYERS_MAX; i++) layers[i] = NULL;
        return -1;
    }
    for (int i = 0; i < staged_count; i++) {
        staged_layers[i] = NULL; /* now the mount's */
        fprintf(stderr, "p3pc: mods: %s: %d files (the plan's index)\n", layers[i]->label, layers[i]->files);
    }
    staged_count = 0;
    return 0;
}

int p4mods_register(void)
{
    const char *dir = p4_host_getenv("P4PC_MODS_DIR");
    int rc = 0;

    if (mods_registered) return 0;
    if (mods_guard != NULL && mods_guard->armed != NULL && !mods_guard->armed(mods_guard->user)) return 0; /* the gate armed nothing */
    if (mods_guard != NULL) {
        /* the plan's indices, all or none; then the gate compares the mounted set with its plan (it stops the game on any difference) */
        rc = register_staged();
        mods_registered = rc == 0 && layer_count > 0;
        if (mods_guard->commit != NULL && mods_guard->commit(rc == 0 ? layer_count : -1, mods_guard->user) != 0) rc = -1;
        if (rc != 0) {
            if (layer_count > 0) vfs_override_clear();
            layer_count = 0;
            mods_registered = 0;
        }
        return rc;
    }
    if (dir != NULL && dir[0] != '\0') {
        ModLayer *layer = index_layer(dir, "the mods folder", "mods", 0, 0);
        if (layer == NULL || add_layer(layer) != 0) {
            fprintf(stderr, "p3pc: mods: the mods folder %s cannot be used; starting without it\n", dir);
            free_layer(layer);
            rc = -1;
        } else {
            fprintf(stderr, "p3pc: mods: folder %s: %d files indexed%s\n", layer->root, layer->files, layer->files ? "" : " (it is empty: nothing changes)");
        }
    }
    register_reloaded();
    mods_registered = layer_count > 0;
    return rc;
}

int p4mods_scan(const char *dir, int package, int folders_only, P4ModsVisit visit, void *user)
{
    ModLayer *layer = index_layer(dir, "a scanned folder", "scan", package, folders_only);
    if (layer == NULL) return -1;
    for (int i = 0; i < layer->count; i++)
        if (!layer->entries[i].directory) visit(layer->entries[i].key, layer->entries[i].relative, &layer->entries[i].facts, user);
    free_layer(layer);
    return 0;
}

/* A folder of a mod named like a disc archive without its extension (DATA/CAMP/PTYPNL/ beside the disc's DATA/CAMP/PTYPNL.BIN) holds edits to
 * the archive's members: Aemulus's Build merges those into the archive; read as loose files the game never asks for them. */
static void report_archive_members(const ModLayer *layer)
{
    static const char *const archives[] = {".BIN", ".PAK", ".PAC", ".ARC", ".TPC", ".ABIN", ".FPC", ".GSD", ".PACK"};
    const char *inside = NULL;
    for (int i = 0; i < layer->count; i++) {
        const ModEntry *e = &layer->entries[i];
        size_t n = strlen(e->key);
        if (!e->directory) continue;
        if (inside != NULL && strncmp(e->key, inside, strlen(inside)) == 0 && e->key[strlen(inside)] == '/') continue;
        for (size_t k = 0; k < sizeof archives / sizeof archives[0]; k++) {
            char archive[MODS_KEY_MAX + 8];
            long long offset, size;
            if (n + strlen(archives[k]) >= sizeof archive) continue;
            snprintf(archive, sizeof archive, "%s%s", e->key, archives[k]);
            if (vfs_disc_locate(archive, &offset, &size) == 0 && find_key(layer, archive) < 0) {
                fprintf(stderr, "p3pc: mods: %s: %s/ holds edits inside the disc archive %s; only Aemulus's Build merges those (left out)\n", layer->label,
                        e->key, archive);
                inside = e->key;
                break;
            }
        }
    }
}

typedef struct {
    const char *key;
    int layer;
} KeyRef;

static int compare_refs(const void *a, const void *b)
{
    const KeyRef *x = a, *y = b;
    int c = strcmp(x->key, y->key);
    return c ? c : x->layer - y->layer;
}

void p4mods_report(void)
{
    int replaced = 0, added = 0, lines = 0, collisions = 0, refs_count = 0, conflicts = 0;
    KeyRef *refs;
    static int done;

    if (!mods_registered || done) return; /* sceCdInit runs more than once; the list is written once */
    done = 1;
    for (int l = 0; l < layer_count; l++) {
        const ModLayer *layer = layers[l];
        const char *from = layer_count > 1 || layer->package ? layer->label : "";
        collisions += layer->collisions;
        for (int i = 0; i < layer->count; i++) {
            long long offset, size;
            const ModEntry *e = &layer->entries[i];
            if (e->directory) continue;
            if (vfs_disc_locate(e->key, &offset, &size) == 0) {
                replaced++;
                if (lines++ < MODS_REPORT_MAX)
                    fprintf(stderr, "p3pc: mods: replaces %s (%lld bytes on the disc, %lld in the mod)%s%s\n", e->key, size, (long long)e->facts.size, from[0] ? " from " : "", from);
            } else {
                added++;
                if (lines++ < MODS_REPORT_MAX)
                    fprintf(stderr, "p3pc: mods: adds %s (%lld bytes; not on the disc, read only if the game asks for it)%s%s\n", e->key, (long long)e->facts.size,
                            from[0] ? " from " : "", from);
            }
        }
        for (int i = 0; i < layer->count; i++)
            if (!layer->entries[i].directory && ends_with_ci(layer->entries[i].key, ".IRX")) {
                fprintf(stderr, "p3pc: mods: %s is a PS2 driver module (IRX); Orpheus has its own drivers and does not load it\n", layer->entries[i].key);
            }
        report_archive_members(layer);
    }
    if (lines > MODS_REPORT_MAX) fprintf(stderr, "p3pc: mods: ... %d more files not listed\n", lines - MODS_REPORT_MAX);
    /* the same file in more than one layer: the last layer wins (Reloaded-II: the mod lower in its list) */
    for (int l = 0; l < layer_count; l++) refs_count += layers[l]->files;
    refs = layer_count > 1 && refs_count > 0 ? malloc((size_t)refs_count * sizeof *refs) : NULL;
    if (refs != NULL) {
        int n = 0;
        for (int l = 0; l < layer_count; l++)
            for (int i = 0; i < layers[l]->count; i++)
                if (!layers[l]->entries[i].directory && n < refs_count) refs[n++] = (KeyRef){layers[l]->entries[i].key, l};
        qsort(refs, (size_t)n, sizeof *refs, compare_refs);
        for (int i = 0; i < n;) {
            int j = i + 1;
            while (j < n && strcmp(refs[j].key, refs[i].key) == 0) j++;
            if (j - i > 1) {
                char losers[1024] = "";
                size_t used = 0;
                for (int k = i; k < j - 1; k++) {
                    int w = snprintf(losers + used, sizeof losers - used, "%s%s", k > i ? ", " : "", layers[refs[k].layer]->label);
                    if (w > 0 && used + (size_t)w < sizeof losers) used += (size_t)w;
                }
                if (conflicts++ < MODS_REPORT_MAX)
                    fprintf(stderr, "p3pc: mods: %s is in more than one mod: %s wins over %s\n", refs[i].key, layers[refs[j - 1].layer]->label, losers);
            }
            i = j;
        }
        free(refs);
    }
    fprintf(stderr, "p3pc: mods: %d files replace disc files, %d are new%s%s\n", replaced, added, collisions ? " (some names were left out: see above)" : "",
            conflicts ? " (some files are in more than one mod: see above)" : "");
}

/* ---- Aemulus packages that need PCSX2 ---------------------------------------------------------------------------------------------- */

static char *read_text(const char *path, size_t limit)
{
    FILE *f = p4_host_fopen(path, "rb");
    char *text;
    size_t got;

    if (f == NULL) return NULL;
    text = malloc(limit + 1);
    if (text == NULL) {
        fclose(f);
        return NULL;
    }
    got = fread(text, 1, limit, f);
    fclose(f);
    text[got] = '\0';
    return text;
}

/* The text of the first <tag>...</tag> at or after `from` (XML entities decoded), or -1. */
static int xml_value(const char *from, const char *end, const char *tag, char *out, size_t cap, const char **after)
{
    char open[64], close[64];
    const char *a, *b;
    size_t n = 0;

    snprintf(open, sizeof open, "<%s>", tag);
    snprintf(close, sizeof close, "</%s>", tag);
    a = strstr(from, open);
    if (a == NULL || (end != NULL && a >= end)) return -1;
    a += strlen(open);
    b = strstr(a, close);
    if (b == NULL || (end != NULL && b > end)) return -1;
    while (a < b && n + 1 < cap) {
        static const struct { const char *entity; char c; } entities[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}};
        int done = 0;
        for (size_t k = 0; k < sizeof entities / sizeof entities[0] && !done; k++) {
            size_t len = strlen(entities[k].entity);
            if ((size_t)(b - a) >= len && strncmp(a, entities[k].entity, len) == 0) {
                out[n++] = entities[k].c;
                a += len;
                done = 1;
            }
        }
        if (!done) out[n++] = *a++;
    }
    out[n] = '\0';
    if (after) *after = b + strlen(close);
    return 0;
}

static int is_dir_at(const char *base, const char *name)
{
    char path[P4MODS_PATH_MAX * 2];
    return snprintf(path, sizeof path, "%s/%s", base, name) < (int)sizeof path && p4_os_is_dir_nofollow(path);
}

typedef struct { int found; } PnachScan;
static void find_pnach(const char *name, void *user)
{
    if (ends_with_ci(name, ".pnach")) ((PnachScan *)user)->found = 1;
}

/* The folder of the program that started this one (Windows), "" when unknown. */
static void parent_program_dir(char *out, size_t cap)
{
    out[0] = '\0';
#ifdef _WIN32
    DWORD self = GetCurrentProcessId(), parent = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry;
    if (snap == INVALID_HANDLE_VALUE) return;
    entry.dwSize = sizeof entry;
    for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry))
        if (entry.th32ProcessID == self) { parent = entry.th32ParentProcessID; break; }
    CloseHandle(snap);
    if (parent == 0) return;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, parent);
    if (process == NULL) return;
    wchar_t wide[MAX_PATH * 4];
    DWORD length = (DWORD)(sizeof wide / sizeof wide[0]);
    char utf8[P4MODS_PATH_MAX];
    if (QueryFullProcessImageNameW(process, 0, wide, &length) &&
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, (int)sizeof utf8, NULL, NULL) > 0)
        parent_dir(utf8, out, cap);
    CloseHandle(process);
#else
    (void)cap;
#endif
}

int p4mods_aemulus_notice(const char *mods_dir, char *message, size_t cap)
{
    char root[P4MODS_PATH_MAX], path[P4MODS_PATH_MAX * 2], loadout[256], names[1024];
    char *config = NULL, *packages = NULL;
    const char *p3f, *cursor;
    int named = 0;
    size_t used = 0;

    message[0] = '\0';
    names[0] = '\0';
    /* Aemulus is found from where it started us: its own folder is usually the current one, else the parent program's. */
    for (int attempt = 0; attempt < 2 && config == NULL; attempt++) {
        if (attempt == 0) snprintf(root, sizeof root, ".");
        else parent_program_dir(root, sizeof root);
        if (root[0] == '\0') continue;
        snprintf(path, sizeof path, "%s/Config/Config.xml", root);
        config = read_text(path, 1 << 20);
    }
    if (config != NULL && (p3f = strstr(config, "<p3fConfig>")) != NULL &&
        xml_value(p3f, strstr(p3f, "</p3fConfig>"), "loadout", loadout, sizeof loadout, NULL) == 0 && loadout[0] != '\0' &&
        strchr(loadout, '/') == NULL && strchr(loadout, '\\') == NULL) {
        snprintf(path, sizeof path, "%s/Config/Persona 3 FES/%s.xml", root, loadout);
        packages = read_text(path, 8 << 20);
    }
    for (cursor = packages; cursor != NULL && (cursor = strstr(cursor, "<Package>")) != NULL;) {
        const char *end = strstr(cursor, "</Package>");
        char name[256], folder[512], enabled[16];
        if (end == NULL) break;
        if (xml_value(cursor, end, "enabled", enabled, sizeof enabled, NULL) == 0 && strcmp(enabled, "true") == 0 &&
            xml_value(cursor, end, "path", folder, sizeof folder, NULL) == 0 && folder[0] != '\0' &&
            strstr(folder, "..") == NULL) {
            PnachScan scan = {0};
            if (xml_value(cursor, end, "name", name, sizeof name, NULL) != 0 || name[0] == '\0') snprintf(name, sizeof name, "%s", folder);
            snprintf(path, sizeof path, "%s/Packages/Persona 3 FES/%s", root, folder);
            (void)p4_os_list_dir(path, find_pnach, &scan);
            const char *why = is_dir_at(path, "cheats") || is_dir_at(path, "cheats_ws") || scan.found ? "PCSX2 code patch (.pnach)"
                            : is_dir_at(path, "texture_override") ? "PCSX2 texture replacement" : NULL;
            if (why != NULL) {
                int n = snprintf(names + used, sizeof names - used, "%s- %s: %s", named ? "\n" : "", name, why);
                if (n > 0 && used + (size_t)n < sizeof names) used += (size_t)n;
                named++;
            }
        }
        cursor = end + 10;
    }
    free(config);
    free(packages);
    (void)mods_dir;
    if (named)
        snprintf(message, cap,
                 "Some of your Aemulus packages change the game with something Orpheus cannot load:\n\n%s\n\n"
                 "Their game files still load. The parts that need PCSX2 (code patches, texture packs) are left out, "
                 "so those packages may not fully work. Everything else in your mods folder is used.",
                 names);
    return named;
}
