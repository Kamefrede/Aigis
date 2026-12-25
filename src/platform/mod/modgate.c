/* See modgate.h, docs/MODS.md ("One switch for all mods") and docs/p3/MODAPI.md ("The launch plan"). */
#define _POSIX_C_SOURCE 200809L

#include "modgate.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/build_id.h"
#include "p4pc/content_digest.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include "../files/mods_check.h"
#include "../files/mods_folder.h"
#include "../files/reloaded.h"
#include "../files/vfs.h"
#ifndef P3GATE_NO_SDL
#include <SDL3/SDL.h>
#include "../config/p4cfg.h"
#endif
#ifdef __vita__
#include "../vita/message_vita.h"
#endif
#ifdef P3_MODAPI
#include "p3mod_host.h"
#endif

extern int (*p4gl_texreplace_guard)(const char *path); /* src/render/p4gl_texreplace.h (the render unit owns it) */
extern void (*p4gl_texreplace_guard_poll)(void);      /* the same: called once a frame on the game thread */
extern const char *(*p4gl_texpack_admitted)(void);    /* the same: the pack folder the plan admitted */
extern void (*p4gl_texpack_report)(int on, const char *why);
extern uint32_t p4pc_flip_count(void);

/* Every selector the gate owns: what safe mode and a refusal clear. */
static const char *const kSelectors[] = {"P4PC_MODS_DIR", "P4PC_RELOADED", "P4PC_RELOADED_APP", "P4PC_TEXTURE_PACK", "P4PC_TEXTURE_REPLACE", "P4PC_MODS_PACKAGE",
                                         "P4PC_MODS_SHA256", "P4PC_MODS_TRACE", "P4PC_MODS_LOG", "P4PC_MODS_LOCK", "P4PC_MODS_PROFILE",
                                         "P4PC_MODS_PROOF", "P4PC_TEXTURE_CACHE_MB",
                                         "P4PC_MODS_MANAGED_SAVE", /* the managed namespace key (C1a, internal builds) */
                                         "P4PC_OVERRIDE_DIR"}; /* the developer override stays LAST (clear_selectors) */
/* safe mode also turns off the texture dump tooling (p4_content_init): a safe run observes nothing */
static const char *const kSafeTooling[] = {"P4PC_TEXTURE_DUMP"};

/* The environment through the wide CRT on Windows (UTF-8 paths), with a table large enough for every variable the gate reads (the shared
 * p4_host_getenv keeps 16 names per unit: past them it answers NULL, which would read a set selector as unset). */
#ifdef _WIN32
static const char *genv(const char *name)
{
    static struct { char name[64]; char *value; } table[64];
    wchar_t wname[64], *wvalue;
    static char narrow[3 * P4_HOST_WIDE_CAP];
    if (!name || p4_host_wide(name, wname, 64) || !(wvalue = _wgetenv(wname)) || !*wvalue || p4_host_narrow(wvalue, narrow, sizeof narrow)) return NULL;
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
        if (table[i].value && strcmp(table[i].name, name)) continue;
        if (!table[i].value) { if (strlen(name) >= sizeof table[i].name) return NULL; strcpy(table[i].name, name); }
        if (!table[i].value || strcmp(table[i].value, narrow)) {
            char *copy = (char *)malloc(strlen(narrow) + 1);
            if (!copy) return NULL;
            strcpy(copy, narrow);
            table[i].value = copy; /* the previous value stays allocated: a caller may still hold it */
        }
        return table[i].value;
    }
    fprintf(stderr, "p3pc: mods: the environment table is full (%s): stopping\n", name);
    exit(4);
}
#else
static const char *genv(const char *name) { return name ? getenv(name) : NULL; }
#endif

typedef struct {
    char *key;      /* canonical */
    char *relative; /* host spelling below the root */
    uint64_t size;
    int64_t mtime, ctime;
} GateFile;

typedef struct {
    int kind;
    char provider[220]; /* the VFS layer's origin: "mods" / "reloaded:<id>"; "textures" / "rules" */
    char root[P4MODS_PATH_MAX];
    GateFile *files;    /* sorted by key */
    int n, cap;
    int layer_position; /* among the file layers, in mount order; -1 for other kinds */
    int failed;
} GateSource;

typedef struct {
    char *path;
    uint64_t size;
    int64_t mtime, ctime;
    char sha[MP_HEX];
    int used;
} CacheEntry;

static struct {
    int begun, safe, resolved, armed, mode, rules_selected, drift_stopping;
    unsigned profile; /* the run profile bit (1 player, 2 dev, 4 proof: modcaps.h MC_P_*) */
    int launch;       /* P3GATE_LAUNCH_* (p3gate_set_launch; UNKNOWN: player only) */
    int state;        /* P3GATE_STATE_* */
    int file_layers;  /* the plan's file layers (staged), what the mount must hold */
    int committed;    /* p3gate_commit_mount ran and matched */
    int tex_reported, tex_on;
    char tex_why[160];
    char selection_error[600];
    char mount_sha[MP_HEX]; /* the staged layers' set digest (p4mods_set_digest), the plan's mount */
    char refusal[700];      /* the reason of a refusal (state REFUSED) */
    char nonce[33];         /* this launch's (the boot record's completion must carry it) */
    char disc_status[16];   /* "bound" (the executable's sha256 is the plan's disc) / "unbound" (none given or unreadable) */
    char safe_why[64];
    MpInput in;
    MpPlan plan;
    GateSource src[MP_SOURCES_MAX];
    int nsrc;
    char state_dir[P4MODS_PATH_MAX];
    char fixture_sha256[MP_HEX];
    CacheEntry *cache;
    int ncache, capcache, cache_dirty, cache_readonly;
    uint64_t hashed_bytes;
    int hashed_files, cached_files, identity_files;
} G;

/* The Vita: no command line and no mod manager beside the game, and a card too slow to hash a mod at the start. */
#ifdef P3GATE_TEST
int p3gate_test_vita;
#define ON_VITA p3gate_test_vita
#elif defined(__vita__)
#define ON_VITA 1
#else
#define ON_VITA 0
#endif

static P4ModsCheckCost g_check_cost;
static char g_damage[160];     /* what is wrong with the file that failed the scan ("" = it cannot be read) */
static int g_loose_voices;     /* files in folders named after a battle model archive the mod does not hold whole */

/* A texture pack file the guard refused (on a texture worker thread, usually): the stop is posted here and the game thread acts on it at its
 * next frame (p3gate_poll). 0 nothing, 1 being written, 2 posted, 3 handled. */
static atomic_int g_posted;
static char g_posted_what[64], g_posted_detail[700];

#ifndef P3GATE_NO_SDL
static int player_run(void) { return p4cfg_player_run(); }
#endif

static void say(const char *fmt, ...)
{
    char line[1400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "p3pc: mods: %s\n", line);
}

static void notice(const char *title, const char *text)
{
#ifndef P3GATE_NO_SDL
    if (!player_run()) return;
#ifdef __vita__
    (void)title;
    if (G.state == P3GATE_STATE_REFUSED) p3vita_message_continue(text);
    else p3vita_message(text);
#else
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, title, text, NULL);
#endif
#else
    (void)title;
    (void)text;
#endif
}

/* developer = 1 (safe mode, every refusal) also clears the developer override directory, the last entry. A selector that cannot be cleared
 * (the environment refused the write, or it still reads back) stops the process: the run would not be the one the gate decided. */
static int set_checked(const char *name, const char *value)
{
    const char *now;
    if (p4_os_setenv(name, value, 1) != 0) return -1;
    now = genv(name);
    if (value[0] == '\0') return now != NULL && now[0] != '\0' ? -1 : 0;
    return now != NULL && !strcmp(now, value) ? 0 : -1;
}

static void selector_stop(const char *name)
{
    fprintf(stderr, "p3pc: mods: STOP: %s cannot be set or cleared; the game does not start with an undecided selection\n", name);
    fflush(stderr);
#ifndef P3GATE_TEST
    exit(4);
#endif
}

static void clear_selectors(int developer)
{
    size_t n = sizeof kSelectors / sizeof kSelectors[0] - (developer ? 0 : 1);
    int failed = 0;
    for (size_t i = 0; i < n; i++)
        if (set_checked(kSelectors[i], "") != 0) {
            fprintf(stderr, "p3pc: mods: cannot clear %s\n", kSelectors[i]);
            failed++;
        }
    if (failed) {
        fprintf(stderr, "p3pc: mods: STOP: %d mod selectors cannot be cleared; the game does not start with an undecided selection\n", failed);
        fflush(stderr);
#ifndef P3GATE_TEST
        exit(4);
#endif
    }
}

/* ---- the guard of the file layers and of the texture pack ---- */

static GateSource *source_by_provider(const char *provider)
{
    for (int i = 0; i < G.nsrc; i++)
        if (!strcmp(G.src[i].provider, provider)) return &G.src[i];
    return NULL;
}

static const GateFile *find_file(const GateSource *s, const char *key)
{
    int lo = 0, hi = s->n;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2, r = strcmp(s->files[mid].key, key);
        if (r == 0) return &s->files[mid];
        if (r < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

#ifdef P3GATE_TEST
static int g_test_fail_layer = -1;
void p3gate_test_fail_layer(int position) { g_test_fail_layer = position; } /* the mount refuses this layer (an injected registration failure) */
static int g_test_stops;
int p3gate_test_stops(void) { return g_test_stops; }
int p3gate_test_counts(int which) { return which == 0 ? G.hashed_files : which == 1 ? G.cached_files : which == 2 ? G.identity_files : g_check_cost.files; }
#endif

/* Changed bytes are never played: the game stops with a message. */
static void drift_stop(const char *what, const char *detail)
{
    char text[1400];
#ifndef P3GATE_TEST
    if (G.drift_stopping++) exit(5);
#endif
    snprintf(text, sizeof text,
             "%s changed after the game started with it (%s). Orpheus froze the mods of this run when it started and does not play files that "
             "changed since: another Aemulus Build, or a mod update in Reloaded-II, while the game runs? The game stops now; start it again to "
             "use the new files.",
             what, detail);
    if (ON_VITA) snprintf(text, sizeof text, "%s changed while the game was running. The game has to close. Start it again.\n\n%s", what, detail);
    say("STOP (%s): %s", mp_code_name(MP_ERR_DRIFT), text);
    fflush(stderr);
#ifdef P3GATE_TEST
    g_test_stops++; /* the tests look at the decision; the game exits */
#else
    notice("Persona 3 FES: mods changed", text);
    exit(5);
#endif
}

static int same_identity(const GateFile *f, const char *host)
{
    P4HostStat st;
    if (p4_host_stat(host, &st) != 0 || !st.is_file) return 0;
    /* the plan holds the listing's times on the Vita, and no Vita has shown yet that a look-up by name gives the same ones */
    if (ON_VITA) return st.size == f->size;
    return st.size == f->size && st.mtime == f->mtime && st.ctime == f->ctime;
}

/* a texture pack file: the facts the scan took from the directory listing, taken the same way (no open: p4_os_entry_facts) */
static int same_entry_identity(const GateFile *f, const char *host)
{
    P4OSEntryFacts st;
    if (p4_os_entry_facts(host, &st) != 0 || !st.is_file) return 0;
    return st.size == f->size && st.mtime == f->mtime && st.ctime == f->ctime;
}

static int guard_armed(void *user)
{
    (void)user;
    return G.armed;
}

static int guard_layer(const char *provider, int position, int files, const char *const *keys, const long long *sizes, void *user)
{
    const GateSource *s = source_by_provider(provider);
    char detail[600];
    (void)user;
#ifdef P3GATE_TEST
    if (position == g_test_fail_layer) return -1;
#endif
    if (s == NULL || s->layer_position != position) {
        snprintf(detail, sizeof detail, "layer %s at mount position %d is not the plan's (%d)", provider, position, s ? s->layer_position : -1);
        drift_stop("The set of mod folders", detail);
        return -1;
    }
    if (files != s->n) {
        snprintf(detail, sizeof detail, "%s holds %d files now, %d when the plan was made", provider, files, s->n);
        drift_stop("A mods folder", detail);
        return -1;
    }
    for (int i = 0; i < files; i++) {
        const GateFile *f = find_file(s, keys[i]);
        if (f == NULL || (long long)f->size != sizes[i]) {
            snprintf(detail, sizeof detail, "%s in %s is %s", keys[i], provider, f ? "another size" : "not in the plan");
            drift_stop("A mod file", detail);
            return -1;
        }
    }
    return 0;
}

static int guard_open(const char *provider, const char *key, const char *host_path, void *user)
{
    const GateSource *s = source_by_provider(provider);
    const GateFile *f = s ? find_file(s, key) : NULL;
    (void)user;
    if (f == NULL || !same_identity(f, host_path)) {
        char detail[600];
        snprintf(detail, sizeof detail, "%s from %s: %s", key, provider, f ? "its size or modification time differs" : "not in the plan");
        drift_stop("A mod file", detail);
        return -1;
    }
    return 0;
}

static int guard_commit(int layers, void *user)
{
    (void)user;
    return p3gate_commit_mount(layers);
}

static const P4ModsGuard kGuard = {guard_armed, guard_layer, guard_open, guard_commit, NULL};

/* Any thread (the texture workers call it): records the first refusal; the game thread stops at its next frame (p3gate_poll). The file is refused at
 * once, so its bytes are never used; exit() is never called from here (a worker that exits tears the process down under the game thread). */
static void post_stop(const char *what, const char *detail)
{
    int expected = 0;
    if (atomic_compare_exchange_strong(&g_posted, &expected, 1)) {
        snprintf(g_posted_what, sizeof g_posted_what, "%s", what);
        snprintf(g_posted_detail, sizeof g_posted_detail, "%s", detail);
        atomic_store(&g_posted, 2);
        say("%s refused (%s): the game stops at its next frame", what, detail);
    }
}

void p3gate_poll(void)
{
    int expected = 2;
    if (atomic_load(&g_posted) == 2 && atomic_compare_exchange_strong(&g_posted, &expected, 3)) drift_stop(g_posted_what, g_posted_detail);
}

int p3gate_texture_file(const char *path)
{
    const GateSource *s = source_by_provider("textures");
    size_t n;
    char key[MP_KEY_MAX];
    if (!G.armed || s == NULL) return -1; /* no armed plan with a pack: no pack file is read (fail closed) */
    n = strlen(s->root);
    if (strncmp(path, s->root, n) != 0 || (path[n] != '/' && path[n] != '\\') || mp_canonical_key(path + n + 1, key, sizeof key) != 0) {
        post_stop("A texture file", path);
        return -1;
    }
    {
        const GateFile *f = find_file(s, key);
        if (f == NULL || !same_entry_identity(f, path)) {
            char detail[600];
            snprintf(detail, sizeof detail, "%s: %s", key, f ? "its size or modification time differs" : "not in the plan");
            post_stop("A texture pack file", detail);
            return -1;
        }
    }
    return 0;
}

/* ---- safe mode ---- */

int p3gate_begin(int argc, char **argv)
{
    const char *env = getenv("P4PC_SAFE_MODE");
    int out = 1;

    if (G.begun) return argc;
    G.begun = 1;
    if (env != NULL && !strcmp(env, "1")) {
        G.safe = 1;
        snprintf(G.safe_why, sizeof G.safe_why, "P4PC_SAFE_MODE=1");
    }
    for (int i = 1; i < argc; i++) {
        if (argv[i] != NULL && !strcmp(argv[i], "--safe-mode")) {
            G.safe = 1;
            snprintf(G.safe_why, sizeof G.safe_why, "--safe-mode");
            continue;
        }
        argv[out++] = argv[i];
    }
    if (argc > 0) {
        for (int i = out; i < argc; i++) argv[i] = NULL;
        argc = out;
    }
    /* the one switch: every layer asks the gate before it registers anything; the texture readers take the plan's pack folder only */
    p4mods_set_guard(&kGuard);
    p4gl_texpack_admitted = p3gate_texture_root;
    p4gl_texpack_report = p3gate_texture_started;
    if (G.safe) {
        G.state = P3GATE_STATE_SAFE;
        clear_selectors(1);
        for (size_t i = 0; i < sizeof kSafeTooling / sizeof kSafeTooling[0]; i++)
            if (set_checked(kSafeTooling[i], "") != 0) selector_stop(kSafeTooling[i]);
        (void)vfs_developer_forbid();
        say("SAFE MODE (%s): every mod source is off for this run (Aemulus folder, Reloaded-II, texture pack, rules package, developer "
            "override); the settings that select them are not read",
            G.safe_why);
    }
    return argc;
}

int p3gate_safe(void) { return G.safe; }
int p3gate_mode(void) { return G.armed ? G.mode : MP_MODE_OFF; }
int p3gate_armed(void) { return G.armed; }
const MpPlan *p3gate_plan(void) { return G.resolved ? &G.plan : NULL; }

/* ---- the launch and the profile ---- */

const char *p3gate_launch_name(int kind)
{
    static const char *const names[] = {"unknown", "plain", "explicit executable", "--mods", "a mod manager (PCSX2's arguments)", "Reloaded-II",
                                        "--orpheus-mods"};
    return kind >= 0 && kind < (int)(sizeof names / sizeof names[0]) ? names[kind] : "unknown";
}

void p3gate_set_launch(int kind) { G.launch = kind; }

int p3gate_state(void) { return G.state; }

const char *p3gate_state_name(int state)
{
    switch (state) {
    case P3GATE_STATE_SAFE: return "safe";
    case P3GATE_STATE_REFUSED: return "refused";
    case P3GATE_STATE_ARMED: return "armed";
    case P3GATE_STATE_EMPTY: return "empty";
    default: return "off";
    }
}

/* the spelling compare of two folders (separators either way, case-insensitive on Windows): one holds the other or they are the same */
static int spelled_overlap(const char *x, const char *y)
{
    char a[P4MODS_PATH_MAX], b[P4MODS_PATH_MAX];
    size_t la, lb, n;
    snprintf(a, sizeof a, "%s", x);
    snprintf(b, sizeof b, "%s", y);
    for (char *p = a; *p; p++) if (*p == '\\') *p = '/';
    for (char *p = b; *p; p++) if (*p == '\\') *p = '/';
    la = strlen(a);
    lb = strlen(b);
    while (la > 1 && a[la - 1] == '/') a[--la] = '\0';
    while (lb > 1 && b[lb - 1] == '/') b[--lb] = '\0';
    n = la < lb ? la : lb;
    for (size_t i = 0; i < n; i++) {
#ifdef _WIN32
        char ca = a[i] >= 'a' && a[i] <= 'z' ? (char)(a[i] - 32) : a[i], cb = b[i] >= 'a' && b[i] <= 'z' ? (char)(b[i] - 32) : b[i];
#else
        char ca = a[i], cb = b[i];
#endif
        if (ca != cb) return 0;
    }
    return la == lb || (la < lb ? b[la] == '/' : a[lb] == '/');
}

/* a save folder that is not, does not hold and does not lie in an ordinary one (by spelling and by the resolved paths: a folder that does
 * not exist yet resolves differently from one that does) */
static int isolated_from(const char *dir, const char *const ordinary[2])
{
    for (int i = 0; i < 2; i++)
        if (ordinary[i] != NULL && ordinary[i][0] &&
            (spelled_overlap(dir, ordinary[i]) || p4mods_overlaps(dir, ordinary[i]) || p4mods_overlaps(ordinary[i], dir)))
            return 0;
    return 1;
}

/* the proof capability: a small regular file with exactly two lines (the harness writes it beside the run; a release never has one) */
static int read_capability(const char *path, char *save, size_t save_cap, char *why, size_t why_cap)
{
    static const char head[] = "orpheus-proof-capability 1\nsave ";
    char text[1100];
    size_t n;
    P4HostStat st;
    FILE *f;
    const char *p, *nl;
    if (p4_host_stat(path, &st) != 0 || !st.is_file || st.size > 1024) {
        snprintf(why, why_cap, "the proof capability %s is not a small regular file", path);
        return -1;
    }
    if ((f = p4_host_fopen(path, "rb")) == NULL) {
        snprintf(why, why_cap, "the proof capability %s cannot be read", path);
        return -1;
    }
    n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    if (n != strlen(text) || strncmp(text, head, sizeof head - 1) != 0 || (nl = strchr(p = text + sizeof head - 1, '\n')) == NULL ||
        nl[1] != '\0' || nl == p || (size_t)(nl - p) >= save_cap) {
        snprintf(why, why_cap, "the proof capability %s is not an Orpheus proof capability", path);
        return -1;
    }
    memcpy(save, p, (size_t)(nl - p));
    save[nl - p] = '\0';
    return 0;
}

unsigned p3gate_classify(const P3GateLaunchFacts *f, int *dev_saves, char *why, size_t why_cap)
{
    const char *r = f->request;
    *dev_saves = 0;
    if (r == NULL || r[0] == '\0' || !strcmp(r, "player")) return 1; /* MC_P_PLAYER: the default, never escalated by ambient settings */
    if (strcmp(r, "dev") != 0 && strcmp(r, "proof") != 0) {
        snprintf(why, why_cap, "P4PC_MODS_PROFILE=%.32s is not a game profile (player, dev or proof; stub is the test client's, never a game's)", r);
        return 0;
    }
    if (!strcmp(r, "dev")) {
        if (f->launch != P3GATE_LAUNCH_PLAIN && f->launch != P3GATE_LAUNCH_ELF && f->launch != P3GATE_LAUNCH_CLI) {
            snprintf(why, why_cap, "P4PC_MODS_PROFILE=dev in a start by %s: a start by a mod manager (or an unknown start) is a player's; the dev profile "
                     "is a developer's own start (no mods arguments)", p3gate_launch_name(f->launch));
            return 0;
        }
        /* never the ordinary memory card: the caller moves the saves of this run to their own folder */
        if (f->save_dir == NULL || f->save_dir[0] == '\0' || !isolated_from(f->save_dir, f->ordinary)) *dev_saves = 1;
        return 2; /* MC_P_DEV */
    }
    if (f->launch != P3GATE_LAUNCH_PLAIN && f->launch != P3GATE_LAUNCH_CLI) {
        snprintf(why, why_cap, "P4PC_MODS_PROFILE=proof in a start by %s: proof runs are the harness's plain starts, never a player's",
                 p3gate_launch_name(f->launch));
        return 0;
    }
    if (f->proof == NULL || f->proof[0] == '\0') {
        snprintf(why, why_cap, "P4PC_MODS_PROFILE=proof without the proof capability (P4PC_MODS_PROOF): only the proof harness starts proof runs");
        return 0;
    }
    {
        char save[1024];
        if (read_capability(f->proof, save, sizeof save, why, why_cap) != 0) return 0;
        if (f->save_dir == NULL || strcmp(save, f->save_dir) != 0) {
            snprintf(why, why_cap, "the proof capability is for the save folder %.300s, not this run's (%.300s)", save, f->save_dir ? f->save_dir : "unset");
            return 0;
        }
        if (!isolated_from(f->save_dir, f->ordinary)) {
            snprintf(why, why_cap, "the proof run's save folder %.300s is (or holds, or lies in) the player's ordinary memory card folder", f->save_dir);
            return 0;
        }
    }
    return 4; /* MC_P_PROOF */
}

static int ends_ci(const char *s, const char *suffix);

/* ---- the selection ---- */

static const char *nz(const char *v) { return v != NULL && v[0] != '\0' ? v : NULL; }

static void put_sel(char *dst, size_t cap, const char *v) { snprintf(dst, cap, "%s", v ? v : ""); }

void p3gate_select(const P3GateSelectIn *in, P3GateSelection *out)
{
    const char *tex;
    memset(out, 0, sizeof *out);
    if (in->safe) return; /* safe mode: nothing is read, nothing is selected */
    if (in->launch == P3GATE_LAUNCH_RELOADED && nz(in->launch_reloaded)) {
        put_sel(out->reloaded, sizeof out->reloaded, in->launch_reloaded); /* --reloaded: its mods, no folder */
    } else if (in->launch == P3GATE_LAUNCH_MODS || in->launch == P3GATE_LAUNCH_PCSX2) {
        /* a launch by Aemulus (or --mods): its folder; Reloaded-II's mods only when the command line asks for them too */
        put_sel(out->mods, sizeof out->mods, in->launch_mods);
        put_sel(out->reloaded, sizeof out->reloaded, in->launch_reloaded);
    } else if (in->started_by_reloaded) {
        /* started by Reloaded-II's launcher: its mods, from where the settings say or from where Reloaded-II keeps its settings */
        put_sel(out->reloaded, sizeof out->reloaded, nz(in->cfg_reloaded) ? in->cfg_reloaded : "auto");
    } else {
        put_sel(out->mods, sizeof out->mods, in->cfg_mods);
        put_sel(out->reloaded, sizeof out->reloaded, in->cfg_reloaded);
    }
    tex = nz(in->cli_textures);
    if (tex == NULL) tex = nz(in->env_texture_pack);
    if (tex == NULL) tex = nz(in->env_texture_replace);
    if (tex == NULL) tex = nz(in->ini_textures);
    put_sel(out->textures, sizeof out->textures, tex);
}

void p3gate_selection_error(const char *why)
{
    if (G.selection_error[0] == '\0') snprintf(G.selection_error, sizeof G.selection_error, "%s", why);
}

int p3gate_apply_selection(const P3GateSelection *sel)
{
    if (set_checked("P4PC_MODS_DIR", sel->mods) || set_checked("P4PC_RELOADED", sel->reloaded) || set_checked("P4PC_TEXTURE_PACK", sel->textures) ||
        set_checked("P4PC_TEXTURE_REPLACE", "")) {
        p3gate_selection_error("the selection could not be written to the environment");
        return -1;
    }
    return 0;
}

typedef struct {
    const char *dir;
    int entries, top, inner;     /* everything, the game's folders at the top, sub-folders that hold them */
    char below[P4MODS_PATH_MAX]; /* the last such sub-folder; while looking for `mods`, that folder */
    int find_mods, nested;
} FolderLook;

static int same_name(const char *a, const char *b) { return strlen(a) == strlen(b) && ends_ci(a, b); }

static void look_entry(const char *name, void *user)
{
    static const char *const game[] = {"DATA", "BTL", "BGM", "ENV"};
    FolderLook *l = user;
    char path[P4MODS_PATH_MAX];
    if (!strcmp(name, ".") || !strcmp(name, "..") || snprintf(path, sizeof path, "%s/%s", l->dir, name) >= (int)sizeof path) return;
    if (l->find_mods) {
        if (same_name(name, "MODS")) snprintf(l->below, sizeof l->below, "%s", path);
        return;
    }
    l->entries++;
    if (!p4_os_is_dir_nofollow(path)) return;
    for (size_t i = 0; i < sizeof game / sizeof game[0]; i++)
        if (same_name(name, game[i])) { l->top++; return; }
    if (!l->nested) {
        FolderLook in = {.dir = path, .nested = 1};
        if (p4_os_list_dir(path, look_entry, &in) == 0 && in.top) {
            l->inner++;
            snprintf(l->below, sizeof l->below, "%s", path);
        }
    }
}

/* The Vita's mod folder: `chosen` ([mods] folder), else `mods` in the settings folder. A copy one folder too deep is found. "" = no mod. */
void p3gate_vita_folder(const char *chosen, const char *settings_dir, char out[P4MODS_PATH_MAX])
{
    FolderLook look = {.dir = settings_dir, .find_mods = 1}, in = {0};
    char why[600];
    out[0] = '\0';
    if (nz(chosen)) snprintf(look.below, sizeof look.below, "%s", chosen);
    else if (!nz(settings_dir) || p4_os_list_dir(settings_dir, look_entry, &look) != 0 || !look.below[0]) return;
    in.dir = look.below;
    if (p4_os_list_dir(look.below, look_entry, &in) != 0) {
        if (nz(chosen)) snprintf(out, P4MODS_PATH_MAX, "%s", chosen); /* the scan names it */
        return;
    }
    if (in.entries == 0) return;
    if (in.top || in.inner == 1) {
        snprintf(out, P4MODS_PATH_MAX, "%s", in.top ? look.below : in.below);
        return;
    }
    snprintf(why, sizeof why, "%.300s holds %s. The folders BTL and DATA of one mod must be in it", look.below, in.inner ? "more than one mod" : "no mod");
    p3gate_selection_error(why);
}

int p3gate_select_launch(int kind, const P4ModsLaunch *launch, const char *cli_textures, int readonly, P3GateSelection *out)
{
    P3GateSelectIn in;
    memset(&in, 0, sizeof in);
    if (!G.begun) (void)p3gate_begin(0, NULL);
    in.safe = G.safe;
    in.launch = kind;
    if (launch != NULL) {
        in.launch_mods = launch->mods;
        in.launch_reloaded = launch->reloaded;
    }
    in.cli_textures = cli_textures;
    in.env_texture_pack = genv("P4PC_TEXTURE_PACK");
    in.env_texture_replace = genv("P4PC_TEXTURE_REPLACE");
#ifndef P3GATE_NO_SDL
    /* the settings file first (the ini-only selections count), then select once */
    if (readonly) p4cfg_load_readonly();
    else p4cfg_load();
    in.ini_textures = p4cfg_get("textures.pack");
    in.started_by_reloaded = !readonly && launch == NULL && p4reloaded_started_by_reloaded();
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
    if (kind != P3GATE_LAUNCH_ELF) {
        in.cfg_mods = p4cfg_get("mods.folder");      /* P4PC_MODS_DIR first */
        in.cfg_reloaded = p4cfg_get("mods.reloaded"); /* P4PC_RELOADED first */
    } else {
        in.cfg_mods = genv("P4PC_MODS_DIR");         /* a developer's explicit executable: the environment only (as before) */
        in.cfg_reloaded = genv("P4PC_RELOADED");
    }
#elif defined(__vita__)
    {
        static char folder[P4MODS_PATH_MAX];
        char settings[P4MODS_PATH_MAX];
        char *slash;
        snprintf(settings, sizeof settings, "%s", p4cfg_path() ? p4cfg_path() : "");
        if ((slash = strrchr(settings, '/')) != NULL) *slash = '\0';
        else settings[0] = '\0';
        if (!G.safe) p3gate_vita_folder(p4cfg_get("mods.folder"), settings, folder);
        in.cfg_mods = folder;
        in.cfg_reloaded = genv("P4PC_RELOADED");
    }
#else
    in.cfg_mods = genv("P4PC_MODS_DIR");         /* Android: the launch's environment only */
    in.cfg_reloaded = genv("P4PC_RELOADED");
#endif
#else
    (void)readonly;
    in.cfg_mods = genv("P4PC_MODS_DIR");
    in.cfg_reloaded = genv("P4PC_RELOADED");
#endif
    if (in.launch == P3GATE_LAUNCH_PLAIN && in.started_by_reloaded) kind = P3GATE_LAUNCH_RELOADED;
    p3gate_set_launch(kind);
    p3gate_select(&in, out);
    if (G.safe) return 0;
    return p3gate_apply_selection(out);
}

/* ---- hashing, with a cache keyed by the file's identity (outside the plan: it holds host paths and times) ---- */

static int cmp_cache(const void *a, const void *b) { return strcmp(((const CacheEntry *)a)->path, ((const CacheEntry *)b)->path); }

static void cache_path(char *out, size_t cap) { snprintf(out, cap, "%s/mods-hashes.tsv", G.state_dir); }

#define CACHE_HEAD "orpheus-mods-checked 1\n"

static void cache_load(void)
{
    char path[P4MODS_PATH_MAX + 32], line[P4MODS_PATH_MAX + 200];
    FILE *f;
    if (!G.state_dir[0]) return;
    cache_path(path, sizeof path);
    f = p4_host_fopen(path, "rb");
    if (f == NULL) return;
    if (!fgets(line, sizeof line, f) || strcmp(line, CACHE_HEAD) != 0) { /* written before files were checked */
        fclose(f);
        return;
    }
    while (fgets(line, sizeof line, f)) {
        char sha[MP_HEX], *p = line, *fields[5];
        int nf = 0;
        size_t l = strlen(line);
        if (l && line[l - 1] == '\n') line[--l] = '\0';
        for (nf = 0; nf < 5 && p; nf++) {
            fields[nf] = p;
            p = nf < 4 ? strchr(p, '\t') : NULL;
            if (p) *p++ = '\0';
        }
        if (nf != 5 || strlen(fields[0]) != 64) continue;
        if (G.ncache == G.capcache) {
            int cap = G.capcache ? G.capcache * 2 : 256;
            CacheEntry *grown = realloc(G.cache, (size_t)cap * sizeof *grown);
            if (grown == NULL) break;
            G.cache = grown;
            G.capcache = cap;
        }
        memcpy(sha, fields[0], MP_HEX);
        G.cache[G.ncache].path = malloc(strlen(fields[4]) + 1);
        if (G.cache[G.ncache].path == NULL) break;
        memcpy(G.cache[G.ncache].path, fields[4], strlen(fields[4]) + 1);
        G.cache[G.ncache].size = strtoull(fields[1], NULL, 10);
        G.cache[G.ncache].mtime = strtoll(fields[2], NULL, 10);
        G.cache[G.ncache].ctime = strtoll(fields[3], NULL, 10);
        memcpy(G.cache[G.ncache].sha, sha, MP_HEX);
        G.cache[G.ncache].used = 0;
        G.ncache++;
    }
    fclose(f);
    if (G.ncache > 1) qsort(G.cache, (size_t)G.ncache, sizeof *G.cache, cmp_cache);
}

static CacheEntry *cache_find(const char *path)
{
    int lo = 0, hi = G.ncache;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2, r = strcmp(G.cache[mid].path, path);
        if (r == 0) return &G.cache[mid];
        if (r < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

static CacheEntry *g_new_cache;
static int g_new_n, g_new_cap;

static void cache_save(void)
{
    char path[P4MODS_PATH_MAX + 32], tmp[P4MODS_PATH_MAX + 40];
    FILE *f;
    int unused = 0;
    for (int i = 0; i < G.ncache; i++) unused += !G.cache[i].used;
    /* rewritten when something changed, and when it holds entries this plan did not use (the texture pack files an older build hashed) */
    if (!G.state_dir[0] || G.cache_readonly || (!G.cache_dirty && g_new_n == 0 && unused == 0)) return;
    cache_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = p4_host_fopen(tmp, "wb");
    if (f == NULL) return;
    fputs(CACHE_HEAD, f);
    /* only the entries this plan used: the cache never grows past the selected sets */
    for (int i = 0; i < G.ncache; i++)
        if (G.cache[i].used)
            fprintf(f, "%s\t%llu\t%lld\t%lld\t%s\n", G.cache[i].sha, (unsigned long long)G.cache[i].size, (long long)G.cache[i].mtime,
                    (long long)G.cache[i].ctime, G.cache[i].path);
    for (int i = 0; i < g_new_n; i++)
        fprintf(f, "%s\t%llu\t%lld\t%lld\t%s\n", g_new_cache[i].sha, (unsigned long long)g_new_cache[i].size, (long long)g_new_cache[i].mtime,
                (long long)g_new_cache[i].ctime, g_new_cache[i].path);
    if (fclose(f) == 0) (void)p4_os_replace_file(tmp, path);
}

static int hash_file(const char *path, uint64_t size, char out[MP_HEX])
{
    P4ContentDigest d;
    FILE *f = p4_host_fopen(path, "rb");
    static unsigned char buf[1 << 16];
    uint64_t total = 0;
    size_t got;
    if (f == NULL) return -1;
    p4_content_digest_begin(&d);
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
        p4_content_digest_update(&d, buf, got);
        total += got;
    }
    fclose(f);
    p4_content_digest_end(&d, out);
    G.hashed_bytes += total;
    G.hashed_files++;
    return total == size ? 0 : -1;
}

/* A texture pack file is presentation only (outside the content hash, docs/MODS.md): it is admitted by its identity, never read at the start.
 * The plan's file line carries this identity digest where the other kinds carry the content sha256; the guard compares the same identity before
 * every read (p3gate_texture_file). */
static int file_identity(const P4OSEntryFacts *facts, GateFile *gf, char sha[MP_HEX])
{
    const P4OSEntryFacts st = *facts;
    char text[96];
    int n;
    if (!st.is_file) return -1;
    gf->size = st.size;
    gf->mtime = st.mtime;
    gf->ctime = st.ctime;
    n = snprintf(text, sizeof text, "orpheus-file-identity 1\n%llu %lld %lld\n", (unsigned long long)st.size, (long long)st.mtime, (long long)st.ctime);
    mp_sha256(text, (size_t)n, sha);
    G.identity_files++;
    return 0;
}

/* the file's sha256 (on the Vita a digest of its identity) and identity: from the cache when the identity is unchanged, else read. A mod's file
 * (mod_key and its facts from the listing, else NULL) is checked before it enters the cache, so a later start opens no unchanged file. The Vita
 * takes the identity from the listing: a look-up of each file by name is slow on a memory card. */
static int file_facts(const char *host, const char *mod_key, const P4OSEntryFacts *listed, GateFile *gf, char sha[MP_HEX])
{
    P4HostStat st;
    CacheEntry *c;
    if (ON_VITA && listed != NULL) st = (P4HostStat){.size = listed->size, .mtime = listed->mtime, .ctime = listed->ctime, .is_file = listed->is_file};
    else if (p4_host_stat(host, &st) != 0) return -1;
    if (!st.is_file) return -1;
    gf->size = st.size;
    gf->mtime = st.mtime;
    gf->ctime = st.ctime;
    c = cache_find(host);
    if (c != NULL && c->size == st.size && c->mtime == st.mtime && c->ctime == st.ctime) {
        memcpy(sha, c->sha, MP_HEX);
        c->used = 1;
        G.cached_files++;
        return 0;
    }
    if (mod_key != NULL && p4mods_check_file(host, mod_key, g_damage, sizeof g_damage, &g_check_cost) != 0) return -1;
    if (ON_VITA) {
        const P4OSEntryFacts facts = {.size = st.size, .mtime = st.mtime, .ctime = st.ctime, .is_file = 1};
        if (file_identity(&facts, gf, sha) != 0) return -1;
    } else {
        P4HostStat again;
        if (hash_file(host, st.size, sha) != 0) return -1;
        /* the identity again: a file being written while it was read is not a stable source */
        if (p4_host_stat(host, &again) != 0 || again.size != st.size || again.mtime != st.mtime || again.ctime != st.ctime) return -1;
    }
    if (c != NULL) {
        memcpy(c->sha, sha, MP_HEX);
        c->size = st.size;
        c->mtime = st.mtime;
        c->ctime = st.ctime;
        c->used = 1;
        G.cache_dirty = 1;
    } else if (G.state_dir[0]) {
        if (g_new_n == g_new_cap) {
            int cap = g_new_cap ? g_new_cap * 2 : 256;
            CacheEntry *grown = realloc(g_new_cache, (size_t)cap * sizeof *grown);
            if (grown == NULL) return 0;
            g_new_cache = grown;
            g_new_cap = cap;
        }
        g_new_cache[g_new_n].path = malloc(strlen(host) + 1);
        if (g_new_cache[g_new_n].path != NULL) {
            memcpy(g_new_cache[g_new_n].path, host, strlen(host) + 1);
            g_new_cache[g_new_n].size = st.size;
            g_new_cache[g_new_n].mtime = st.mtime;
            g_new_cache[g_new_n].ctime = st.ctime;
            memcpy(g_new_cache[g_new_n].sha, sha, MP_HEX);
            g_new_n++;
        }
    }
    return 0;
}

/* ---- scanning the selected sources ---- */

typedef struct {
    GateSource *gs;
    MpSource *ms;
    char failed_file[P4MODS_PATH_MAX];
} ScanCtx;

static void add_scanned(const char *key, const char *relative, const P4OSEntryFacts *facts, void *user)
{
    ScanCtx *c = user;
    GateSource *s = c->gs;
    char host[P4MODS_PATH_MAX * 2], sha[MP_HEX], canon[MP_KEY_MAX];
    GateFile gf;
    if (s->failed) return;
    snprintf(host, sizeof host, "%s/%s", s->root, relative);
    memset(&gf, 0, sizeof gf);
    if ((s->kind == MP_KIND_TEXTURES ? file_identity(facts, &gf, sha) : file_facts(host, key, facts, &gf, sha)) != 0) {
        s->failed = 1;
        snprintf(c->failed_file, sizeof c->failed_file, "%s", relative);
        return;
    }
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 256;
        GateFile *grown = realloc(s->files, (size_t)cap * sizeof *grown);
        if (grown == NULL) { s->failed = 1; return; }
        s->files = grown;
        s->cap = cap;
    }
    /* the gate's own key is the layer's (mods_folder.c: upper case of the relative spelling); the plan's is the canonical product key */
    gf.key = malloc(strlen(key) + 1);
    gf.relative = malloc(strlen(relative) + 1);
    if (gf.key == NULL || gf.relative == NULL) { free(gf.key); free(gf.relative); s->failed = 1; return; }
    memcpy(gf.key, key, strlen(key) + 1);
    memcpy(gf.relative, relative, strlen(relative) + 1);
    s->files[s->n++] = gf;
    if (mp_canonical_key(key, canon, sizeof canon) != 0) snprintf(canon, sizeof canon, "%s", key); /* the planner refuses it with the name */
    {
        /* a malformed key is the planner's refusal (MP_ERR_INPUT, with the name); any other failure to record the file (memory) fails the source:
         * the guard never knows a file the plan's digest does not hold */
        const int malformed = c->ms->malformed;
        if (mp_add_file(c->ms, canon, gf.size, sha) != 0 && c->ms->malformed == malformed) {
            s->failed = 1;
            snprintf(c->failed_file, sizeof c->failed_file, "%s", relative);
        }
    }
}

static int cmp_gate_file(const void *a, const void *b) { return strcmp(((const GateFile *)a)->key, ((const GateFile *)b)->key); }

/* a texture pack: every regular file below the folder (texreplace.c reads the names it knows) */
typedef struct {
    ScanCtx *ctx;
    char dir[P4MODS_PATH_MAX];
    char rel[P4MODS_PATH_MAX];
    int depth;
    char (*names)[260];
    P4OSEntryFacts *facts;
    int n, cap, failed;
} TexWalk;

static void tex_collect(const char *name, const P4OSEntryFacts *facts, void *user)
{
    TexWalk *w = user;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return;
    if (strlen(name) >= 260) { w->failed = 1; return; } /* never a partial scan */
    if (w->n == w->cap) {
        int cap = w->cap ? w->cap * 2 : 64;
        char (*grown)[260] = realloc(w->names, (size_t)cap * sizeof *grown);
        P4OSEntryFacts *grownFacts;
        if (grown == NULL) { w->failed = 1; return; }
        w->names = grown;
        grownFacts = realloc(w->facts, (size_t)cap * sizeof *grownFacts);
        if (grownFacts == NULL) { w->failed = 1; return; }
        w->facts = grownFacts;
        w->cap = cap;
    }
    w->facts[w->n] = *facts;
    memcpy(w->names[w->n++], name, strlen(name) + 1);
}

static int tex_walk(ScanCtx *ctx, const char *dir, const char *rel, int depth)
{
    TexWalk w;
    int rc = 0;
    memset(&w, 0, sizeof w);
    /* the pack is scanned whole or refused: no folder too deep, unreadable or with a name too long is silently left out */
    if (depth > 16) {
        snprintf(ctx->failed_file, sizeof ctx->failed_file, "%s (more than 16 folders deep)", rel);
        return -1;
    }
    /* the facts come with the listing (Windows: no per-file open; P3HD's 5,400 files took 60 s to stat one by one on a USB disk) */
    if (p4_os_list_dir_facts(dir, tex_collect, &w) != 0 || w.failed) {
        free(w.names);
        free(w.facts);
        snprintf(ctx->failed_file, sizeof ctx->failed_file, "%s", rel[0] ? rel : ".");
        return -1;
    }
    for (int i = 0; i < w.n && rc == 0; i++) {
        char child[P4MODS_PATH_MAX * 2], crel[P4MODS_PATH_MAX], key[MP_KEY_MAX * 2];
        if (snprintf(child, sizeof child, "%s/%s", dir, w.names[i]) >= (int)sizeof child ||
            snprintf(crel, sizeof crel, "%s%s%s", rel, rel[0] ? "/" : "", w.names[i]) >= (int)sizeof crel || strlen(crel) >= sizeof key) {
            snprintf(ctx->failed_file, sizeof ctx->failed_file, "%.200s... (a path too long)", rel);
            rc = -1;
            break;
        }
        if (w.facts[i].is_dir) rc = tex_walk(ctx, child, crel, depth + 1);
        else if (w.facts[i].is_file) {
            size_t k;
            for (k = 0; crel[k]; k++) key[k] = (char)(crel[k] >= 'a' && crel[k] <= 'z' ? crel[k] - 'a' + 'A' : crel[k]);
            key[k] = '\0';
            add_scanned(key, crel, &w.facts[i], ctx);
        }
    }
    free(w.names);
    free(w.facts);
    return rc;
}

/* Aemulus's Build merges BTL/MODEL/PACK/BC001F/bc001f.acx into BC001F.PAC; the game never asks for the loose file. */
static void count_loose_voices(const GateSource *s)
{
    static const char folder[] = "BTL/MODEL/PACK/";
    const size_t n = sizeof folder - 1;
    for (int i = 0; i < s->n; i++) {
        const char *key = s->files[i].key, *slash;
        char archive[MP_KEY_MAX];
        if (strncmp(key, folder, n) != 0 || (slash = strchr(key + n, '/')) == NULL) continue;
        snprintf(archive, sizeof archive, "%.*s.PAC", (int)(slash - key), key);
        g_loose_voices += find_file(s, archive) == NULL;
    }
}

const char *p3gate_loose_voices_notice(void)
{
    if (!G.armed || g_loose_voices == 0) return NULL;
    return "The party keeps its English voices in battle. The rest of the mod works.\n\nThis folder holds the mod as it was downloaded. "
           "Build the mod with Aemulus on a PC, and use the folder that Aemulus writes.";
}

static int scan_source(int kind, const char *provider, const char *root, int package, int folders_only, MpSource *ms, char *why, size_t why_cap)
{
    GateSource *gs;
    ScanCtx ctx;
    int rc;
    if (G.nsrc >= MP_SOURCES_MAX) { snprintf(why, why_cap, "too many sources"); return -1; }
    gs = &G.src[G.nsrc++];
    memset(gs, 0, sizeof *gs);
    gs->kind = kind;
    gs->layer_position = -1;
    snprintf(gs->provider, sizeof gs->provider, "%s", provider);
    if (strlen(root) >= sizeof gs->root) { snprintf(why, why_cap, "the path of %s is too long", provider); return -1; }
    snprintf(gs->root, sizeof gs->root, "%s", root);
    {
        size_t n = strlen(gs->root);
        while (n > 1 && (gs->root[n - 1] == '/' || gs->root[n - 1] == '\\') && !(n == 3 && gs->root[1] == ':')) gs->root[--n] = '\0';
    }
    if (kind == MP_KIND_RULES) return 0;
    memset(&ctx, 0, sizeof ctx);
    ctx.gs = gs;
    ctx.ms = ms;
    if (!p4_os_is_dir_nofollow(gs->root)) { snprintf(why, why_cap, "%s is not a folder", gs->root); return -1; }
    if (kind == MP_KIND_TEXTURES) rc = tex_walk(&ctx, gs->root, "", 0);
    else {
        /* the index the plan is made from is the layer that mounts (p4mods_stage): no second scan at the mount, no subset */
        char label[300];
        if (!strncmp(provider, "reloaded:", 9)) snprintf(label, sizeof label, "Reloaded-II mod %s", provider + 9);
        else snprintf(label, sizeof label, "the mods folder");
        rc = p4mods_stage(gs->root, label, provider, package, folders_only, add_scanned, &ctx);
        if (rc == 0) gs->layer_position = p4mods_staged_count() - 1;
    }
    if (rc != 0) {
        if (ctx.failed_file[0]) snprintf(why, why_cap, "%s cannot be read whole (%s)", gs->root, ctx.failed_file);
        else snprintf(why, why_cap, "%s cannot be read whole (a folder that cannot be listed, a name or path too long, or too deep)", gs->root);
        return -1;
    }
    if (gs->failed && g_damage[0]) {
        snprintf(why, why_cap, "%s is damaged or was not copied whole (%s). Copy the mod again", ctx.failed_file, g_damage);
        return -1;
    }
    if (gs->failed) { snprintf(why, why_cap, "%s/%s cannot be read whole (or changed while it was read)", gs->root, ctx.failed_file); return -1; }
    if (gs->n > 1) qsort(gs->files, (size_t)gs->n, sizeof *gs->files, cmp_gate_file);
    if (kind != MP_KIND_TEXTURES) count_loose_voices(gs);
    return 0;
}

/* ---- the rules package ---- */

static int add_rules(MpInput *in, char *why, size_t why_cap)
{
    const char *spec = p4_host_getenv("P4PC_MODS_PACKAGE"), *want = getenv("P4PC_MODS_SHA256");
    char text[4097], sha[MP_HEX], id[64], version[24], provider[64], owns[256], observes[256];
    size_t size = 0;
    MpSource *s;

    if (!strncmp(spec, "inline:", 7)) {
        size = strlen(spec + 7);
        if (size > 4096) { snprintf(why, why_cap, "the rules package is over 4096 bytes"); return -1; }
        memcpy(text, spec + 7, size);
    } else {
        FILE *f = p4_host_fopen(spec, "rb");
        if (f == NULL) { snprintf(why, why_cap, "the rules package %s cannot be opened", spec); return -1; }
        size = fread(text, 1, 4097, f);
        fclose(f);
        if (size > 4096) { snprintf(why, why_cap, "the rules package is over 4096 bytes"); return -1; }
    }
    text[size] = '\0';
    mp_sha256(text, size, sha);
    if (want == NULL || strlen(want) != 64) { snprintf(why, why_cap, "the rules package has no P4PC_MODS_SHA256 (its sha256, 64 hex)"); return -1; }
    for (int i = 0; i < 64; i++) {
        char c = want[i] >= 'A' && want[i] <= 'F' ? (char)(want[i] - 'A' + 'a') : want[i];
        if (c != sha[i]) { snprintf(why, why_cap, "the rules package's sha256 is %.16s..., not the %.16s... it was selected with", sha, want); return -1; }
    }
#ifdef P3_MODAPI
    {
        P3ModPackage pkg;
        char reason[160];
        const P3MProviderV0 *p;
        /* check = arm: the host's own admission (every check p3mod_boot makes that needs no game state), not a second parser */
        if (p3mod_admit(text, size, &pkg, &p, reason, sizeof reason) != 0) {
            snprintf(why, why_cap, "the rules package is refused: %s", reason);
            return -1;
        }
        snprintf(id, sizeof id, "%s", pkg.id);
        snprintf(version, sizeof version, "%u", (unsigned)pkg.version);
        snprintf(provider, sizeof provider, "%s", pkg.provider);
        /* the claims as the host parsed them (canonical names in catalogue order), never the raw text a second time */
        p3mod_mask_names(pkg.owns, 0, owns, sizeof owns);
        p3mod_mask_names(pkg.observes, 1, observes, sizeof observes);
        /* the host arms exactly these bytes (p3mod_boot does not open the package again) */
        p3mod_set_package(text, size);
        s = mp_add_source(in, MP_KIND_RULES, id, version);
        if (s == NULL) return -1;
        snprintf(s->provider, sizeof s->provider, "%s", provider);
        snprintf(s->owns, sizeof s->owns, "%s", owns);
        snprintf(s->observes, sizeof s->observes, "%s", observes);
        snprintf(s->package_sha256, sizeof s->package_sha256, "%s", sha);
        snprintf(s->label, sizeof s->label, "rules package %s", id);
        s->rank = 2000;
        /* the provider's settings start at their defaults: part of the content/rules closure */
        for (uint32_t i = 0; i < p->setting_count && i < P3MOD_SETTINGS_MAX; i++) {
            char key[64], value[16];
            snprintf(key, sizeof key, "rules.%s", p->settings[i].key);
            snprintf(value, sizeof value, "%d", (int)p->settings[i].default_value);
            if (mp_add_setting(in, key, value, 0) != 0) {
                snprintf(why, why_cap, "the rules package's setting %s cannot be planned", key);
                return -1;
            }
        }
        return 0;
    }
#else
    (void)id; (void)version; (void)provider; (void)owns; (void)observes; (void)s; (void)in;
    snprintf(why, why_cap, "a rules package is selected, but this build has no mod API (P3_MODAPI=OFF)");
    return -1;
#endif
}

/* ---- the boot record ---- */

static int boot_read(const char *state_dir, char plan[MP_HEX], int *starts, char nonce[33])
{
    char path[P4MODS_PATH_MAX + 32], line[200];
    FILE *f;
    plan[0] = '\0';
    nonce[0] = '\0';
    *starts = 0;
    snprintf(path, sizeof path, "%s/mods-boot.txt", state_dir);
    f = p4_host_fopen(path, "rb");
    if (f == NULL) return -1;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "plan ", 5)) snprintf(plan, MP_HEX, "%.64s", line + 5);
        else if (!strncmp(line, "starts ", 7)) *starts = atoi(line + 7);
        else if (!strncmp(line, "nonce ", 6)) snprintf(nonce, 33, "%.32s", line + 6);
    }
    fclose(f);
    return 0;
}

static int boot_write(const char *state_dir, const char *plan, int starts)
{
    char path[P4MODS_PATH_MAX + 32], tmp[P4MODS_PATH_MAX + 40];
    FILE *f;
    int bad;
    snprintf(path, sizeof path, "%s/mods-boot.txt", state_dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = p4_host_fopen(tmp, "wb");
    if (f == NULL) return -1;
    bad = fprintf(f, "plan %s\nstarts %d\nnonce %s\n", plan, starts, G.nonce) < 0;
    if (fclose(f) != 0 || bad || p4_os_replace_file(tmp, path) != 0) return -1;
    return 0;
}

static void make_nonce(void)
{
    char text[128], sha[MP_HEX];
    static unsigned serial;
    int n = snprintf(text, sizeof text, "%llu %p %u", (unsigned long long)p4_os_now_ns(), (void *)&G, ++serial);
    mp_sha256(text, (size_t)n, sha);
    snprintf(G.nonce, sizeof G.nonce, "%.32s", sha);
}

/* The boot record is best effort (a crash-start guard, not a lock): a start that cannot write it is told so and plays without the guard. */
int p3gate_boot_check(const char *state_dir, const char *plan_sha256)
{
    char plan[MP_HEX], nonce[33];
    int starts;
    if (state_dir == NULL || !state_dir[0]) return 0;
    if (!G.nonce[0]) make_nonce();
    boot_read(state_dir, plan, &starts, nonce);
    if (!strcmp(plan, plan_sha256) && starts >= P3GATE_BOOT_TRIES) {
        if (boot_write(state_dir, plan_sha256, 0) != 0) say("the boot record cannot be written: this start has no crash-start guard");
        return 1; /* told once: the next start tries this plan again (no loop of safe starts) */
    }
    if (boot_write(state_dir, plan_sha256, strcmp(plan, plan_sha256) ? 1 : starts + 1) != 0)
        say("the boot record cannot be written: this start has no crash-start guard");
    return 0;
}

/* Marks the start complete only when the record is still this launch's (its plan and its nonce): a superseded or concurrent start never
 * resets another start's count. */
void p3gate_boot_done(const char *state_dir, const char *plan_sha256)
{
    char plan[MP_HEX], nonce[33];
    int starts;
    if (state_dir == NULL || !state_dir[0]) return;
    if (boot_read(state_dir, plan, &starts, nonce) != 0 || strcmp(plan, plan_sha256) != 0 || strcmp(nonce, G.nonce) != 0) {
        say("the boot record is another start's now: not marked complete");
        return;
    }
    if (boot_write(state_dir, plan_sha256, 0) != 0) say("the boot record cannot be written");
}

#ifdef P3GATE_TEST
void p3gate_test_nonce(const char *nonce) { snprintf(G.nonce, sizeof G.nonce, "%s", nonce); }
#endif

#ifndef P3GATE_NO_SDL
static int SDLCALL boot_watch(void *user)
{
    (void)user;
    /* the start counts as complete after P3GATE_BOOT_FLIPS presented frames (the opening is playing: the mods mounted and the game runs);
     * only the boot record is written, nothing of the game is touched */
    for (int i = 0; i < 20 * 60 * 10; i++) {
        if (p4pc_flip_count() >= P3GATE_BOOT_FLIPS) {
            p3gate_boot_done(G.state_dir, G.plan.plan_sha256);
            say("the start with this plan completed (%d frames)", P3GATE_BOOT_FLIPS);
            return 0;
        }
        SDL_Delay(100);
    }
    return 0;
}
#endif

/* ---- resolving ---- */

static const char *env_nonempty(const char *name)
{
    const char *v = genv(name);
    return v != NULL && v[0] != '\0' ? v : NULL;
}

static void state_dir_init(void)
{
    const char *over = env_nonempty("P4PC_MODS_STATE_DIR");
    G.state_dir[0] = '\0';
    if (over != NULL) {
        snprintf(G.state_dir, sizeof G.state_dir, "%s", over);
        return;
    }
#ifndef P3GATE_NO_SDL
    {
        const char *ini = p4cfg_path();
        if (ini != NULL && ini[0]) {
            char *slash;
            snprintf(G.state_dir, sizeof G.state_dir, "%s", ini);
            slash = strrchr(G.state_dir, '/');
            if (strrchr(G.state_dir, '\\') > slash) slash = strrchr(G.state_dir, '\\');
            if (slash != NULL) *slash = '\0';
            else G.state_dir[0] = '\0';
        }
    }
#endif
}

/* The planner's provider rows from the registry this executable is linked with (one capability catalogue per build: the names are the
 * host's, p3mod_decision_name / p3mod_event_name). Decisions the registry has but the static catalogue lacks are added (owning no
 * product); the decision -> product rows (ai.tables -> battle.ai) stay mp_input_init's. Returns the number of provider rows. */
int p3gate_catalogue(MpInput *in)
{
#ifdef P3_MODAPI
    in->n_providers = 0;
    for (uint32_t i = 0; i < p3mod_registry_count() && in->n_providers < MP_CATALOGUE_MAX; i++) {
        const P3MProviderV0 *p = p3mod_registry_at(i);
        MpProviderDef *d = &in->providers[in->n_providers++];
        memset(d, 0, sizeof *d);
        snprintf(d->id, sizeof d->id, "%s", p->id);
        p3mod_mask_names(p->decisions, 0, d->decisions, sizeof d->decisions);
        p3mod_mask_names(p->events, 1, d->events, sizeof d->events);
        d->fixture = (p->flags & P3M_PROVIDER_FIXTURE) != 0;
        for (uint32_t k = 0; k < P3M_DEC_COUNT; k++) {
            const char *name = p3mod_decision_name(k);
            int have = 0;
            if (!(p->decisions & P3M_DEC_BIT(k))) continue;
            for (int j = 0; j < in->n_decisions; j++) have |= !strcmp(in->decisions[j].name, name);
            if (!have && in->n_decisions < MP_CATALOGUE_MAX) {
                memset(&in->decisions[in->n_decisions], 0, sizeof in->decisions[0]);
                snprintf(in->decisions[in->n_decisions++].name, sizeof in->decisions[0].name, "%s", name);
            }
        }
    }
#endif
    return in->n_providers;
}

/* the player's ordinary memory card folders: beside the settings (p4iso.c default_save_dir) and in the per-user folder */
static char g_ordinary[2][P4MODS_PATH_MAX + 16];
static char g_settings_dir[P4MODS_PATH_MAX];

static void ordinary_saves(void)
{
    g_ordinary[0][0] = g_ordinary[1][0] = g_settings_dir[0] = '\0';
#ifndef P3GATE_NO_SDL
    {
        const char *ini = p4cfg_path();
        char *pref = p4cfg_pref_dir();
        if (ini != NULL && ini[0]) {
            char *slash;
            snprintf(g_settings_dir, sizeof g_settings_dir, "%s", ini);
            slash = strrchr(g_settings_dir, '/');
            if (strrchr(g_settings_dir, '\\') > slash) slash = strrchr(g_settings_dir, '\\');
            if (slash != NULL) *slash = '\0';
            else g_settings_dir[0] = '\0';
        }
        if (pref != NULL) {
            snprintf(g_ordinary[1], sizeof g_ordinary[1], "%ssave", pref);
            if (!g_settings_dir[0]) {
                size_t n;
                snprintf(g_settings_dir, sizeof g_settings_dir, "%s", pref);
                n = strlen(g_settings_dir);
                if (n > 1 && (g_settings_dir[n - 1] == '/' || g_settings_dir[n - 1] == '\\')) g_settings_dir[n - 1] = '\0';
            }
            SDL_free(pref);
        }
    }
#else
    /* the tests: the state folder stands for the settings folder */
    if (env_nonempty("P4PC_MODS_STATE_DIR")) snprintf(g_settings_dir, sizeof g_settings_dir, "%s", env_nonempty("P4PC_MODS_STATE_DIR"));
#endif
    if (g_settings_dir[0]) snprintf(g_ordinary[0], sizeof g_ordinary[0], "%s/save", g_settings_dir);
}

/* The run's profile from the launch and the request (p3gate_classify); a dev run's saves are moved off the ordinary card. The proof
 * capability is consumed here (cleared from the environment whatever the outcome: never inherited). */
static int decide_profile(char *why, size_t why_cap)
{
    P3GateLaunchFacts f;
    char proof[P4MODS_PATH_MAX];
    int dev_saves = 0;
    unsigned pbit;
    const char *cap = env_nonempty("P4PC_MODS_PROOF");
    snprintf(proof, sizeof proof, "%s", cap ? cap : "");
    if (cap != NULL && set_checked("P4PC_MODS_PROOF", "") != 0) selector_stop("P4PC_MODS_PROOF");
    ordinary_saves();
    memset(&f, 0, sizeof f);
    f.launch = G.launch;
    f.request = env_nonempty("P4PC_MODS_PROFILE");
    f.proof = proof[0] ? proof : NULL;
    f.save_dir = env_nonempty("P4PC_SAVE_DIR");
    f.ordinary[0] = g_ordinary[0][0] ? g_ordinary[0] : NULL;
    f.ordinary[1] = g_ordinary[1][0] ? g_ordinary[1] : NULL;
    pbit = p3gate_classify(&f, &dev_saves, why, why_cap);
    if (pbit == 0) return -1;
    if (dev_saves && G.mode != MP_MODE_MANAGE) { /* the CLI writes nothing: it says what the start would do */
        char dev[P4MODS_PATH_MAX + 16];
        if (!g_settings_dir[0]) {
            snprintf(why, why_cap, "the dev profile needs its own save folder: set P4PC_SAVE_DIR to a folder that is not the player's memory card");
            return -1;
        }
        snprintf(dev, sizeof dev, "%s/save-dev", g_settings_dir);
        (void)p4_os_mkdir(dev);
        if (set_checked("P4PC_SAVE_DIR", dev) != 0) {
            snprintf(why, why_cap, "the dev profile's save folder %s cannot be selected", dev);
            return -1;
        }
        say("DEV PROFILE: this run's saves are in %s (never the player's memory card)", dev);
    }
    G.profile = pbit;
    return 0;
}

/* Builds the input from the selectors in the environment (the launch has set them by now: p3gate_select_launch). 0, or -1 with a reason
 * (a source unusable: the whole set is refused). */
static int build_input(const char *elf_path, char *why, size_t why_cap)
{
    const char *mods = env_nonempty("P4PC_MODS_DIR"), *reloaded = env_nonempty("P4PC_RELOADED"), *tex = env_nonempty("P4PC_TEXTURE_PACK");
    const char *pkg = env_nonempty("P4PC_MODS_PACKAGE"), *lock = env_nonempty("P4PC_MODS_LOCK");

    mp_input_init(&G.in);
    p3gate_catalogue(&G.in);
    /* the run's profile (docs/p3/MODAPI-CONTRACTS.md 2.1): player unless the LAUNCH allows the request (p3gate_classify: never inferred from
     * ambient settings); it decides which catalogue members are available, at check (here, through p3mod_admit) and at arm alike */
    if (decide_profile(why, why_cap) != 0) return -1;
    G.in.allow_fixtures = G.profile == 4; /* a test fixture provider: the proof profile only */
#ifdef P3_MODAPI
    p3mod_set_profile(G.profile);
#endif
    /* diagnostics are the developer's and the harness's: a player run neither logs decisions nor opens a mod log */
    if (G.profile == 1 && (env_nonempty("P4PC_MODS_TRACE") || env_nonempty("P4PC_MODS_LOG"))) {
        say("P4PC_MODS_TRACE / P4PC_MODS_LOG are ignored in a player run (the dev and proof profiles only)");
        if (set_checked("P4PC_MODS_TRACE", "") || set_checked("P4PC_MODS_LOG", "")) selector_stop("P4PC_MODS_TRACE");
    }
    if (env_nonempty("P4PC_MODS_LOG") && env_nonempty("P4PC_SAVE_DIR") &&
        (spelled_overlap(env_nonempty("P4PC_MODS_LOG"), env_nonempty("P4PC_SAVE_DIR")) ||
         p4mods_overlaps(env_nonempty("P4PC_MODS_LOG"), env_nonempty("P4PC_SAVE_DIR")) ||
         p4mods_overlaps(env_nonempty("P4PC_SAVE_DIR"), env_nonempty("P4PC_MODS_LOG")))) {
        snprintf(why, why_cap, "the mod log P4PC_MODS_LOG is inside (or holds) the save folder: a log never goes beside the memory card");
        return -1;
    }
    /* the disc: the executable this run starts (its sha256 is the plan's disc). Missing or unreadable = UNBOUND: no lock and no proof run */
    snprintf(G.disc_status, sizeof G.disc_status, "unbound");
    if (elf_path != NULL && elf_path[0]) {
        GateFile gf;
        char sha[MP_HEX];
        memset(&gf, 0, sizeof gf);
        if (file_facts(elf_path, NULL, NULL, &gf, sha) == 0) {
            snprintf(G.in.disc_sha256, sizeof G.in.disc_sha256, "%s", sha);
            snprintf(G.disc_status, sizeof G.disc_status, "bound");
        }
    }
    if (strcmp(G.disc_status, "bound") != 0 && (lock != NULL || G.profile == 4)) {
        snprintf(why, why_cap, "the game executable %s cannot be read: a %s needs the disc it runs (no hash is usable unbound)",
                 elf_path && elf_path[0] ? elf_path : "(none given)", lock ? "locked plan" : "proof run");
        return -1;
    }
    if (lock != NULL) {
        size_t n = strlen(lock);
        int ok = n == 64;
        for (size_t i = 0; ok && i < n; i++) ok = (lock[i] >= '0' && lock[i] <= '9') || (lock[i] >= 'a' && lock[i] <= 'f');
        if (!ok) {
            snprintf(why, why_cap, "P4PC_MODS_LOCK is not a plan sha256 (exactly 64 lower-case hex digits)");
            return -1;
        }
        snprintf(G.in.lock, sizeof G.in.lock, "%s", lock);
    }
    if (mods != NULL) {
        MpSource *s = mp_add_source(&G.in, MP_KIND_LEGACY, "legacy.aemulus", "-");
        if (s == NULL) { snprintf(why, why_cap, "out of memory"); return -1; }
#ifndef P3GATE_NO_SDL
        /* Aemulus empties its output folder on every build: never Orpheus's settings/saves folder or its program folder (the start and the
         * CLI refuse the same way, with the rest of the selection) */
        {
            char *base = (char *)SDL_GetBasePath();
            int bad = (g_settings_dir[0] && p4mods_overlaps(mods, g_settings_dir)) || (base != NULL && p4mods_overlaps(mods, base));
            SDL_free(base);
            if (bad) {
                snprintf(why, why_cap, "the mods folder %.400s is Orpheus's own folder (or holds it); Aemulus deletes everything in its output folder "
                         "when it builds: set Aemulus's Output Folder (and the ELF path) to a separate, empty folder", mods);
                return -1;
            }
        }
#endif
        snprintf(s->label, sizeof s->label, "the Aemulus output folder");
        s->rank = 0;
        if (scan_source(MP_KIND_LEGACY, "mods", mods, 0, 0, s, why, why_cap) != 0) return -1;
    }
    if (reloaded != NULL) {
        const P4ReloadedPlan *rp = p4reloaded_plan();
        if (rp == NULL || rp->state == P4RL_REFUSED) {
            snprintf(why, why_cap, "Reloaded-II's mods cannot be played as selected: %s", rp ? rp->message : "no setup");
            return -1;
        }
        for (int i = 0; rp->state == P4RL_READY && i < rp->count; i++) {
            const P4ReloadedMod *m = &rp->mods[i];
            char provider[220];
            MpSource *s;
            if (m->data[0] == '\0') continue; /* no game files: nothing to mount (its notice says why) */
            s = mp_add_source(&G.in, MP_KIND_FILES, m->id, m->version);
            if (s == NULL) { snprintf(why, why_cap, "out of memory"); return -1; }
            snprintf(s->label, sizeof s->label, "Reloaded-II mod %s", m->id);
            s->rank = 1 + i; /* Reloaded-II's load order (requirements first) */
            snprintf(provider, sizeof provider, "reloaded:%s", m->id);
            if (scan_source(MP_KIND_FILES, provider, m->data, 1, m->package_root, s, why, why_cap) != 0) return -1;
        }
    }
    if (tex == NULL) tex = env_nonempty("P4PC_TEXTURE_REPLACE"); /* the prototype's name */
    if (tex != NULL) {
        const char *mb = env_nonempty("P4PC_TEXTURE_CACHE_MB");
        MpSource *s = mp_add_source(&G.in, MP_KIND_TEXTURES, "textures.pack", "-");
        if (s == NULL) { snprintf(why, why_cap, "out of memory"); return -1; }
        snprintf(s->label, sizeof s->label, "the texture pack folder");
        s->rank = 1000;
        if (scan_source(MP_KIND_TEXTURES, "textures", tex, 0, 0, s, why, why_cap) != 0) return -1;
        if (mb != NULL && mp_add_setting(&G.in, "textures.cache_mb", mb, 1) != 0) {
            snprintf(why, why_cap, "the texture cache setting P4PC_TEXTURE_CACHE_MB=%.32s cannot be planned", mb);
            return -1;
        }
    }
    if (pkg != NULL) {
        G.rules_selected = 1;
        if (add_rules(&G.in, why, why_cap) != 0) return -1;
        if (scan_source(MP_KIND_RULES, "rules", "", 0, 0, NULL, why, why_cap) != 0) return -1;
    }
    /* what the mount must hold: the staged layers, in plan order (their set digest is compared at the mount) */
    G.file_layers = p4mods_staged_count();
    p4mods_set_digest(0, G.mount_sha);
    return 0;
}

/* the execution fixture: the plan plus the exact build and the run settings that decide what a run does. Every field is NUL-delimited and
 * streamed into the digest whole (no truncated text); a file named by path counts by its bytes (the same input script in another run
 * directory is the same fixture), and so does the settings file in use. */
static void fixture_field(P4ContentDigest *d, const char *name, const char *value)
{
    p4_content_digest_update(d, name, strlen(name) + 1);
    p4_content_digest_update(d, value, strlen(value) + 1);
}

static void fixture_file(P4ContentDigest *d, const char *name, const char *path)
{
    char sha[MP_HEX];
    GateFile gf;
    memset(&gf, 0, sizeof gf);
    if (path != NULL && path[0] && file_facts(path, NULL, NULL, &gf, sha) == 0) fixture_field(d, name, sha);
    else fixture_field(d, name, path != NULL && path[0] ? "unreadable" : "");
}

static void fixture_hash(void)
{
    static const char *const vars[] = {"P4PC_TURBO", "P4PC_VIRTUAL_CLOCK", "P4PC_RESOLUTION", "P4PC_ASPECT", "P4PC_FRAMERATE", "P4PC_MODS_TRACE",
                                       "P4PC_MODS_PROFILE", "SDL_VIDEODRIVER"};
    P4ContentDigest d;
    char num[32];
    p4_content_digest_begin(&d);
    fixture_field(&d, "orpheus-execution-fixture", "2");
    fixture_field(&d, "plan", G.plan.plan_sha256);
    fixture_field(&d, "build", p4_build_id());
#if defined(_WIN32)
    fixture_field(&d, "target", "windows");
#elif defined(__ANDROID__)
    fixture_field(&d, "target", "android");
#elif defined(__linux__)
    fixture_field(&d, "target", "linux");
#else
    fixture_field(&d, "target", "other");
#endif
    snprintf(num, sizeof num, "%u", (unsigned)(sizeof(void *) * 8));
    fixture_field(&d, "bits", num);
    snprintf(num, sizeof num, "%u", G.profile);
    fixture_field(&d, "profile", num);
    fixture_field(&d, "launch", p3gate_launch_name(G.launch));
    fixture_field(&d, "disc", G.disc_status);
    for (size_t i = 0; i < sizeof vars / sizeof vars[0]; i++) {
        const char *v = genv(vars[i]);
        fixture_field(&d, vars[i], v ? v : "");
    }
    fixture_file(&d, "P4PC_INPUT_SCRIPT", genv("P4PC_INPUT_SCRIPT"));
#ifndef P3GATE_NO_SDL
    fixture_file(&d, "settings", p4cfg_path());
#else
    fixture_file(&d, "settings", genv("P4PC_CONFIG"));
#endif
    p4_content_digest_end(&d, G.fixture_sha256);
}

static void write_plan_files(void)
{
    char path[P4MODS_PATH_MAX + 40];
    FILE *f;
    if (!G.state_dir[0]) return;
    snprintf(path, sizeof path, "%s/launch-plan.txt", G.state_dir);
    if ((f = p4_host_fopen(path, "wb")) != NULL) {
        if (G.plan.canonical) fputs(G.plan.canonical, f);
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/launch-plan-explain.txt", G.state_dir);
    if ((f = p4_host_fopen(path, "wb")) != NULL) {
        mp_explain(&G.in, &G.plan, f);
        fprintf(f, "  execution fixture sha256 %s (the plan + this build + the run settings)\n", G.fixture_sha256);
        fclose(f);
    }
}

static void host_revoke(void)
{
#ifdef P3_MODAPI
    /* the host keeps nothing of a refused plan: no frozen package, the player profile */
    p3mod_set_package(NULL, 0);
    p3mod_set_profile(1);
#endif
}

static void write_receipt(void);

static void disarm(int code, const char *why)
{
    char text[1600];
    G.armed = 0;
    G.mode = MP_MODE_OFF;
    G.state = P3GATE_STATE_REFUSED;
    snprintf(G.refusal, sizeof G.refusal, "%s: %s", mp_code_name(code), why);
    /* a refusal is the plain game: every selector, the developer override directory included, the staged layers and the host's frozen copy */
    clear_selectors(1);
    if (vfs_developer_forbid() != 0) selector_stop("P4PC_OVERRIDE_DIR");
    p4mods_unstage_all();
    host_revoke();
    if (code == MP_ERR_BOOT)
        snprintf(text, sizeof text,
                 "Orpheus did not finish starting the last %d times with your mods. This time it starts without any mod. Start it again to "
                 "try your mods again, or change them (docs/MODS.md, \"If something goes wrong\").",
                 P3GATE_BOOT_TRIES);
    else
        snprintf(text, sizeof text, "Your mods were not started: %s.\n\nThe game starts with every mod off (none of the selected mods is used, "
                 "not even the ones that are fine). `p3pc --orpheus-mods plan --explain` shows the whole plan.",
                 why);
    if (ON_VITA) snprintf(text, sizeof text, "The mod is not used, because of this problem:\n\n%s\n\nThe game starts without the mod.", why);
    say("REFUSED %s: %s", mp_code_name(code), why);
    say("nothing is armed: every mod source is off for this run");
    write_receipt();
    notice("Persona 3 FES: mods not started", text);
}

/* The checks after a plan that both a start and the CLI make (the CLI prints what the start would do). 0 = go; else the refusal code. */
static int plan_refusal(char *why, size_t why_cap)
{
    if (G.plan.mode == MP_MODE_CHECKED && env_nonempty("P4PC_OVERRIDE_DIR")) {
        /* a checked plan holds admitted packages only: a developer override directory would serve files no plan describes */
        snprintf(why, why_cap, "a developer override directory (P4PC_OVERRIDE_DIR) is set: a checked plan never runs beside unplanned files");
        return MP_ERR_SOURCE;
    }
    return 0;
}

int p3gate_resolve(const char *elf_path)
{
    char why[1024];
    int rc;

    if (!G.begun) (void)p3gate_begin(0, NULL);
    if (G.resolved) return p3gate_mode();
    G.resolved = 1;
    if (G.safe) return MP_MODE_OFF;
    if (!G.nonce[0]) make_nonce();
    if (G.selection_error[0]) {
        state_dir_init();
        disarm(MP_ERR_SOURCE, G.selection_error); /* the launch could not honour part of the selection: none of it */
        return MP_MODE_OFF;
    }
    /* Off: no selector, nothing read or written. The env values are what the launch selected (p3gate_select_launch). */
    if (!env_nonempty("P4PC_MODS_DIR") && !env_nonempty("P4PC_RELOADED") && !env_nonempty("P4PC_TEXTURE_PACK") && !env_nonempty("P4PC_TEXTURE_REPLACE") &&
        !env_nonempty("P4PC_MODS_PACKAGE")) {
        G.in.n_sources = 0;
        G.state = P3GATE_STATE_OFF;
        /* stale secondary selectors (a digest, a lock, a profile, a proof capability, a trace or log switch, the Reloaded-II program folder)
         * with no source: cleared, so no later reader can act on them. The developer override directory stays (it is not a mod source): such
         * a run is the developer's, not the reference Off */
        clear_selectors(0);
        if (env_nonempty("P4PC_OVERRIDE_DIR")) say("no mod selected; a developer override directory is set (P4PC_OVERRIDE_DIR): not the reference Off");
        return MP_MODE_OFF;
    }
    state_dir_init();
    cache_load();
    why[0] = '\0';
    {
        uint64_t t0 = p4_os_now_ns();
        rc = build_input(elf_path, why, sizeof why);
        if (rc == 0) {
            mp_resolve(&G.in, &G.plan);
            fixture_hash();
        }
        say("plan: %d sources, %d files hashed (%.1f MB), %d from the hash cache%s, %d files by size and time, in %.0f ms", G.in.n_sources,
            G.hashed_files, (double)G.hashed_bytes / 1048576.0, G.cached_files, G.state_dir[0] ? "" : " (none: no settings folder)", G.identity_files,
            (double)(p4_os_now_ns() - t0) / 1e6);
        say("checked the sound archives: %d files opened, %lld bytes read", g_check_cost.files, g_check_cost.bytes);
    }
    cache_save();
    if (rc != 0) {
        disarm(MP_ERR_SOURCE, why);
        return MP_MODE_OFF;
    }
    write_plan_files();
    if (G.plan.code != MP_OK) {
        disarm(G.plan.code, G.plan.refusal);
        return MP_MODE_OFF;
    }
    if (G.in.n_sources == 0) {
        /* a selection with no contributor (Reloaded-II with no mod that has game files): Off, explicitly; nothing armed, watched or recorded */
        G.state = P3GATE_STATE_EMPTY;
        clear_selectors(0);
        p4mods_unstage_all();
        host_revoke();
        say("the selection has nothing to play (no source with files): Off");
        return MP_MODE_OFF;
    }
    if ((rc = plan_refusal(why, sizeof why)) != 0) {
        disarm(rc, why);
        return MP_MODE_OFF;
    }
    /* on a Vita closing the game early is how a player leaves it, and a folder that is deleted turns the mod off: no count of unfinished starts */
    if (!ON_VITA && p3gate_boot_check(G.state_dir, G.plan.plan_sha256)) {
        disarm(MP_ERR_BOOT, "two unfinished starts with this plan");
        return MP_MODE_OFF;
    }
    G.armed = 1;
    G.state = P3GATE_STATE_ARMED;
    G.mode = G.plan.mode;
    p4gl_texreplace_guard = p3gate_texture_file;
    p4gl_texreplace_guard_poll = p3gate_poll;
    say("plan ARMED: mode %s, profile %s, launch %s, %d sources (%s)", mp_mode_name(G.mode), G.profile == 4 ? "proof" : G.profile == 2 ? "dev" : "player",
        p3gate_launch_name(G.launch), G.plan.n, G.mode == MP_MODE_LEGACY ? "with a trusted external build" : "admitted packages only");
    for (int k = 0; k < G.plan.n; k++) {
        const MpSource *s = &G.in.sources[G.plan.order[k]];
        say("plan %d: %s %s %s (%d files)", k + 1, mp_kind_name(s->kind), s->id, s->version, s->n_files);
    }
    say("plan sha256 %s", G.plan.plan_sha256);
    say("content sha256 %s (save compatibility)", G.plan.content_sha256);
    say("execution fixture sha256 %s%s", G.fixture_sha256, G.mode == MP_MODE_LEGACY ? " (not a reference fixture: a legacy build)" : "");
    say("disc %s; mount set sha256 %s (%d file layers)", G.disc_status, G.mount_sha, G.file_layers);
    if (G.plan.shared_keys) say("%d files are in more than one layer (%d identical): launch-plan-explain.txt says which wins", G.plan.shared_keys, G.plan.identical_keys);
    return G.mode;
}

void p3gate_after_rules(void)
{
#ifdef P3_MODAPI
    if (G.armed && G.rules_selected && g_p3mod_state != P3MOD_STATE_ACTIVE)
        disarm(MP_ERR_RULES, "the mod API refused the rules package when it started (see the p3mod line above)");
#endif
}

/* ---- the mount fence and the admission receipt ---- */

static void write_receipt(void)
{
    char path[P4MODS_PATH_MAX + 40], tmp[P4MODS_PATH_MAX + 48];
    FILE *f;
    if (!G.state_dir[0] || G.mode == MP_MODE_MANAGE) return;
    snprintf(path, sizeof path, "%s/admission.txt", G.state_dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if ((f = p4_host_fopen(tmp, "wb")) == NULL) return;
    fprintf(f, "orpheus-admission 1\nstate %s\nlaunch %s\nprofile %s\nnonce %s\n", p3gate_state_name(G.state), p3gate_launch_name(G.launch),
            G.profile == 4 ? "proof" : G.profile == 2 ? "dev" : "player", G.nonce);
    if (G.state == P3GATE_STATE_REFUSED) fprintf(f, "refusal %s\n", G.refusal);
    else {
        fprintf(f, "plan %s\ncontent %s\nfixture %s\ndisc %s\n", G.plan.plan_sha256, G.plan.content_sha256, G.fixture_sha256, G.disc_status);
        fprintf(f, "mount %s %d layers set %s\n", G.committed ? "committed" : "pending", G.file_layers, G.mount_sha);
#ifdef P3_MODAPI
        fprintf(f, "rules %s\n", !G.rules_selected ? "none" : g_p3mod_state == P3MOD_STATE_ACTIVE ? "active" : "not active");
#endif
        if (source_by_provider("textures") == NULL) fprintf(f, "textures none\n");
        else if (!G.tex_reported) fprintf(f, "textures pending\n");
        else if (G.tex_on) fprintf(f, "textures on (target %s)\n", G.tex_why);
        else fprintf(f, "textures off (the original textures are shown: %s)\n", G.tex_why);
    }
    if (fclose(f) == 0) (void)p4_os_replace_file(tmp, path);
}

/* The mods of this run cannot be mounted as planned: never a subset. Before the first game file is read. */
static void mount_stop(const char *detail)
{
    char text[1400];
#ifndef P3GATE_TEST
    if (G.drift_stopping++) exit(5);
#endif
    snprintf(text, sizeof text,
             "The mods of this run could not be mounted as Orpheus planned them (%s). Orpheus never plays a part of a mod set. The game stops now; "
             "start it again (or with --safe-mode for no mods at all).",
             detail);
    if (ON_VITA) snprintf(text, sizeof text, "The mod could not be loaded. Start the game again. To play without the mod, delete its folder.");
    say("STOP (%s): %s", mp_code_name(MP_ERR_DRIFT), text);
    fflush(stderr);
#ifdef P3GATE_TEST
    g_test_stops++;
#else
    notice("Persona 3 FES: mods not mounted", text);
    exit(5);
#endif
}

int p3gate_commit_mount(int mounted_layers)
{
    char sha[MP_HEX], detail[600];
    if (!G.armed) return 0;
    if (G.committed) return mounted_layers == G.file_layers ? 0 : -1; /* sceCdInit runs more than once */
    if (mounted_layers < 0 || mounted_layers != G.file_layers || p4mods_set_digest(1, sha) != 0 || strcmp(sha, G.mount_sha) != 0) {
        snprintf(detail, sizeof detail, "%d of the plan's %d file layers mounted; mounted set %.16s..., the plan's %.16s...", mounted_layers < 0 ? 0 : mounted_layers,
                 G.file_layers, mounted_layers < 0 ? "-" : sha, G.mount_sha);
        mount_stop(detail);
        return -1;
    }
    G.committed = 1;
    say("ADMITTED: the plan's %d file layers are mounted (set sha256 %s = the plan's)", G.file_layers, sha);
    write_receipt();
#ifndef P3GATE_NO_SDL
    /* the boot record's completion watch starts only now: the plan is armed, the rules confirmed and the mount the plan's */
    if (!ON_VITA && G.state_dir[0]) {
        SDL_Thread *t = SDL_CreateThread(boot_watch, "modgate-boot", NULL);
        if (t != NULL) SDL_DetachThread(t);
        else say("the boot record's watch cannot start: this start is not marked complete");
    }
#endif
    return 0;
}

const char *p3gate_texture_root(void)
{
    const GateSource *s = source_by_provider("textures");
    return G.armed && s != NULL ? s->root : NULL;
}

void p3gate_texture_started(int on, const char *why)
{
    G.tex_reported = 1;
    G.tex_on = on;
    snprintf(G.tex_why, sizeof G.tex_why, "%s", why ? why : "");
    if (!on) say("the texture pack of the plan is not shown this run (%s): the original textures are drawn; the receipt says so", G.tex_why);
    write_receipt();
}

/* ---- the CLI: what each file of a file layer does (the beginner test: `check` said OK for a folder of which the game reads nothing) ----
 *
 * A file of an Aemulus folder or a Reloaded-II mod is used when its path is a file of the disc (it replaces that file). Every other file is
 * served only if the game asks for that name, which it never does by itself: a folder named like a disc archive (DATA/CAMP/PTYPNL/ beside the
 * disc's DATA/CAMP/PTYPNL.BIN) holds edits that only Aemulus's Build merges; a table patch or a script source needs that Build too; a path
 * with one folder too many (P3F/DATA/...) is a disc file one level down. The disc is the one a start would mount (--iso, P4PC_ISO, `iso`
 * under [game]); without it the count is unknown and the CLI says so. Read only: the disc's index, nothing else. */

enum { FU_REPLACES, FU_ARCHIVE, FU_DEEP, FU_TBP, FU_SCRIPT, FU_PNACH, FU_IRX, FU_NOT_DISC, FU_KINDS };

typedef struct {
    int disc;                  /* 1 the disc's index is known */
    char disc_name[260];       /* the image's file name, for the text */
    char disc_error[300];      /* why it is not known */
    int files, used[FU_KINDS]; /* over every file layer */
} FileUse;

#ifdef P3GATE_TEST
const char *const *p3gate_test_disc_keys; /* modgate_test: a synthetic disc index (NULL-terminated keys); no image is mounted */
#endif

static int disc_has(const char *key)
{
#ifdef P3GATE_TEST
    if (p3gate_test_disc_keys != NULL) {
        for (const char *const *k = p3gate_test_disc_keys; *k; k++)
            if (!strcmp(*k, key)) return 1;
        return 0;
    }
#endif
    {
        long long offset, size;
        return vfs_disc_locate(key, &offset, &size) == 0;
    }
}

static int ends_ci(const char *s, const char *suffix)
{
    size_t n = strlen(s), m = strlen(suffix);
    if (m > n) return 0;
    for (size_t i = 0; i < m; i++) {
        char a = s[n - m + i], b = suffix[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return 1;
}

/* The disc archive a key's folder stands for: the outermost folder D of the key with D.<archive extension> on the disc, or D itself a disc file
 * (a folder named DATA/CAMP/PTYPNL.PAK/). 0 found (archive = the disc file, folder_len = the length of D in key), -1 none. */
static int archive_of(const char *key, char *archive, size_t cap, size_t *folder_len)
{
    static const char *const exts[] = {".BIN", ".PAK", ".PAC", ".ARC", ".TPC", ".ABIN", ".FPC", ".GSD", ".PACK", ".BVP", ".CPK"};
    char dir[MP_KEY_MAX + 8];
    for (const char *p = strchr(key, '/'); p != NULL; p = strchr(p + 1, '/')) {
        size_t n = (size_t)(p - key);
        if (n + 8 >= sizeof dir) return -1;
        memcpy(dir, key, n);
        dir[n] = '\0';
        if (disc_has(dir)) {
            snprintf(archive, cap, "%s", dir);
            *folder_len = n;
            return 0;
        }
        for (size_t k = 0; k < sizeof exts / sizeof exts[0]; k++) {
            snprintf(dir + n, sizeof dir - n, "%s", exts[k]);
            if (disc_has(dir)) {
                snprintf(archive, cap, "%s", dir);
                *folder_len = n;
                return 0;
            }
        }
    }
    return -1;
}

/* What one file does. detail: the archive, or the disc path one folder down; folder_len: the folder the reason is about. -1: not known (no disc). */
static int file_use(const char *key, int disc, char *detail, size_t cap, size_t *folder_len)
{
    detail[0] = '\0';
    *folder_len = 0;
    if (ends_ci(key, ".PNACH")) return FU_PNACH;
    if (ends_ci(key, ".IRX")) return FU_IRX;
    if (disc && disc_has(key)) return FU_REPLACES;
    if (ends_ci(key, ".TBP")) return FU_TBP;
    if (ends_ci(key, ".FLOW") || ends_ci(key, ".MSG")) return FU_SCRIPT;
    if (!disc) return -1;
    if (archive_of(key, detail, cap, folder_len) == 0) return FU_ARCHIVE;
    for (const char *p = strchr(key, '/'); p != NULL && p[1]; p = strchr(p + 1, '/')) {
        size_t ignored;
        if (disc_has(p + 1) || archive_of(p + 1, detail, cap, &ignored) == 0) {
            snprintf(detail, cap, "%s", p + 1);
            *folder_len = (size_t)(p - key);
            return FU_DEEP;
        }
    }
    return FU_NOT_DISC;
}

static int file_layer(const GateSource *s) { return s->kind == MP_KIND_LEGACY || s->kind == MP_KIND_FILES; }

static void file_use_disc(const char *cli_iso, FileUse *u)
{
    const char *iso = cli_iso;
    memset(u, 0, sizeof *u);
#ifdef P3GATE_TEST
    if (p3gate_test_disc_keys != NULL) {
        u->disc = 1;
        snprintf(u->disc_name, sizeof u->disc_name, "test disc");
        return;
    }
#endif
    if (iso == NULL || !iso[0]) iso = genv("P4PC_ISO");
#ifndef P3GATE_NO_SDL
    if (iso == NULL || !iso[0]) iso = p4cfg_get("game.iso");
#endif
    if (iso == NULL || !iso[0]) {
        snprintf(u->disc_error, sizeof u->disc_error, "no disc image is set (P4PC_ISO, `iso` under [game] in orpheus.ini, or --iso FILE)");
        return;
    }
    {
        const char *slash = strrchr(iso, '/'), *back = strrchr(iso, '\\');
        if (back != NULL && (slash == NULL || back > slash)) slash = back;
        snprintf(u->disc_name, sizeof u->disc_name, "%s", slash ? slash + 1 : iso);
    }
    if (vfs_mount(iso, NULL) != 0) {
        snprintf(u->disc_error, sizeof u->disc_error, "the disc image %s cannot be read as the Persona 3 FES disc", u->disc_name);
        return;
    }
    u->disc = 1;
}

static void file_use_count(FileUse *u)
{
    char detail[MP_KEY_MAX + 8];
    size_t folder_len;
    for (int i = 0; i < G.nsrc; i++) {
        if (!file_layer(&G.src[i])) continue;
        for (int f = 0; f < G.src[i].n; f++) {
            int k = file_use(G.src[i].files[f].key, u->disc, detail, sizeof detail, &folder_len);
            u->files++;
            if (k >= 0) u->used[k]++;
        }
    }
}

static int file_use_unused(const FileUse *u)
{
    int n = 0;
    for (int k = 0; k < FU_KINDS; k++)
        if (k != FU_REPLACES) n += u->used[k];
    return n;
}

/* the short reasons, for `check` */
static void file_use_reasons(const FileUse *u, char *out, size_t cap)
{
    static const char *const why[FU_KINDS] = {
        NULL,
        "inside folders named like a disc archive (only Aemulus's Build merges those)",
        "one folder too deep (the disc file is one level down)",
        "table patches (.tbp: only Aemulus's Build applies those)",
        "script sources (.flow/.msg: only Aemulus's Build compiles those)",
        "PCSX2 code patches (.pnach)",
        "PS2 driver modules (.IRX: Orpheus has its own)",
        "not files of the disc (the game never asks for those names)",
    };
    size_t used = 0;
    out[0] = '\0';
    for (int k = 1; k < FU_KINDS; k++) {
        int w;
        if (!u->used[k]) continue;
        w = snprintf(out + used, cap - used, "%s%d %s", used ? "; " : "", u->used[k], why[k]);
        if (w < 0 || used + (size_t)w >= cap) break;
        used += (size_t)w;
    }
}

/* `check`: the lines after the verdict. Returns 1 when the selection's files change nothing (WARN). */
static int file_use_check(const FileUse *u, FILE *out)
{
    char reasons[900];
    if (u->files == 0) return 0;
    file_use_reasons(u, reasons, sizeof reasons);
    if (!u->disc) {
        if (reasons[0]) fprintf(out, "files: %d; not used whatever the disc: %s\n", u->files, reasons);
        fprintf(out, "files: %d; which of them replace a game file is not known: %s\n", u->files, u->disc_error);
        return 0;
    }
    if (u->used[FU_REPLACES] == 0) {
        fprintf(out, "WARN 0 of %d files replace a game file: the game reads none of them and plays as without mods. %s.\n"
                     "     `p3pc --orpheus-mods plan --explain` names every file and what to do.\n", u->files, reasons);
        return 1;
    }
    if (file_use_unused(u))
        fprintf(out, "files: %d of %d replace a game file; %d are not used: %s. `plan --explain` names them.\n", u->used[FU_REPLACES], u->files,
                file_use_unused(u), reasons);
    else
        fprintf(out, "files: %d of %d replace a game file\n", u->used[FU_REPLACES], u->files);
    return 0;
}

#define FU_LIST_MAX 40 /* lines per source; the rest are counted */

/* `plan --explain`: per file layer, each file that is not used, with its reason and the fix (archive members grouped by folder) */
static void file_use_explain(const FileUse *u, FILE *out)
{
    char detail[MP_KEY_MAX + 8], group[MP_KEY_MAX + 8];
    size_t folder_len;
    int layers = 0;
    for (int i = 0; i < G.nsrc; i++) layers += file_layer(&G.src[i]) && G.src[i].n > 0;
    if (!layers) return;
    fprintf(out, "\nFiles and the disc%s%s%s:\n", u->disc ? " (" : "", u->disc ? u->disc_name : "", u->disc ? ")" : "");
    if (!u->disc) fprintf(out, "  which files replace a game file is not known: %s\n", u->disc_error);
    for (int i = 0; i < G.nsrc; i++) {
        const GateSource *s = &G.src[i];
        int counts[FU_KINDS] = {0}, unknown = 0, listed = 0, hidden = 0;
        if (!file_layer(s) || s->n == 0) continue;
        for (int f = 0; f < s->n; f++) {
            int k = file_use(s->files[f].key, u->disc, detail, sizeof detail, &folder_len);
            if (k < 0) unknown++;
            else counts[k]++;
        }
        char label[260];
        if (!strncmp(s->provider, "reloaded:", 9)) snprintf(label, sizeof label, "Reloaded-II mod %s", s->provider + 9);
        else snprintf(label, sizeof label, "the mods folder");
        if (u->disc)
            fprintf(out, "  %s: %d of %d files replace a game file%s\n", label, counts[FU_REPLACES], s->n,
                    counts[FU_REPLACES] == s->n ? "" : "; not used:");
        else
            fprintf(out, "  %s: %d files%s\n", label, s->n, unknown == s->n ? "" : "; not used:");
        group[0] = '\0';
        for (int f = 0; f < s->n; f++) {
            const GateFile *gf = &s->files[f];
            /* the host spelling when it is the key's (always for a mods folder), else the key */
            const char *shown = strlen(gf->relative) == strlen(gf->key) ? gf->relative : gf->key;
            int k = file_use(gf->key, u->disc, detail, sizeof detail, &folder_len);
            char line[MP_KEY_MAX * 3];
            if (k < 0 || k == FU_REPLACES) continue;
            if (k == FU_ARCHIVE || k == FU_DEEP) {
                /* one line per folder: the files below it share the reason */
                char folder[MP_KEY_MAX + 8];
                int members = 0;
                snprintf(folder, sizeof folder, "%.*s", (int)folder_len, shown);
                if (group[0] && !strcmp(group, folder)) continue;
                snprintf(group, sizeof group, "%s", folder);
                for (int g = f; g < s->n; g++) {
                    char d2[MP_KEY_MAX + 8];
                    size_t l2;
                    if (strncmp(s->files[g].key, gf->key, folder_len) != 0 || s->files[g].key[folder_len] != '/') break;
                    if (file_use(s->files[g].key, u->disc, d2, sizeof d2, &l2) == k) members++;
                }
                if (k == FU_ARCHIVE)
                    snprintf(line, sizeof line, "%s/ (%d file%s): edits inside the disc archive %s; only Aemulus's Build merges those, read as loose "
                             "files the game never asks for them. Use the mod's built output (Aemulus's output folder) or the built %s", folder, members,
                             members == 1 ? "" : "s", detail, detail);
                else
                    snprintf(line, sizeof line, "%s/ (%d file%s): one folder too deep: the disc has %s; move what is inside %s/ up one level", folder,
                             members, members == 1 ? "" : "s", detail, folder);
            } else {
                static const char *const why[FU_KINDS] = {
                    NULL, NULL, NULL,
                    "a table patch: only Aemulus's Build applies .tbp files (use the Aemulus version, or ask the author for the built table)",
                    "a script source: only Aemulus's Build compiles .flow/.msg (use the Aemulus version, or ask the author for the built file)",
                    "a PCSX2 code patch: Orpheus cannot apply .pnach cheats (that part of the mod is missing)",
                    "a PS2 driver module: Orpheus has its own drivers and does not load it",
                    "not a file of the disc: the game never asks for this name (a game file keeps its disc path, e.g. BTL/BATTLE/SKILL.TBL)",
                };
                group[0] = '\0';
                snprintf(line, sizeof line, "%s: %s", shown, why[k]);
            }
            if (listed < FU_LIST_MAX) {
                fprintf(out, "    %s\n", line);
                listed++;
            } else {
                hidden++;
            }
        }
        if (hidden) fprintf(out, "    ... and %d more lines like these\n", hidden);
    }
    fprintf(out, "  Files added to a folder after this plan are not used: a start serves exactly the files its plan lists (start again, or run this "
                 "again, after you add or change files).\n");
}

/* ---- the CLI: Manage (inspect, never arm) ---- */

static int cli_usage(void)
{
    fprintf(stdout,
            "usage: p3pc --orpheus-mods check|plan [--explain] [--canonical] [--iso FILE] [selection]\n"
            "  check            OK with the plan's hashes, OFF (nothing selected / safe mode / nothing to play), or REFUSED with the reason (exit 0 / 1);\n"
            "                   then how many files of the mods replace a game file (the disc: --iso, P4PC_ISO or `iso` under [game]), and\n"
            "                   WARN (exit 3) when none does: the game would read none of them\n"
            "  plan --explain   what combines, in which order, which mod wins each shared file and why, refusals naming both mods, and each file\n"
            "                   the game will not read, with the reason and what to do\n"
            "selection (default: what a start without arguments would select: P4PC_* variables, [mods] and [textures] in orpheus.ini):\n"
            "  --mods FOLDER  --reloaded[=WHERE]  --textures FOLDER  --package FILE|inline:TEXT --sha256 HEX  --lock SHA256  --elf FILE  --safe-mode\n"
            "  (--mods and --reloaded select as that start would: --mods alone = the folder and no Reloaded-II set)\n"
            "  --input FILE     SIMULATION of a synthetic plan input (tools/p3/tests/modplan/README.md): plans it, reads nothing else; never a launch check\n"
            "Nothing is armed, started or written (the settings file and the hash cache are read, never written).\n");
    return 2;
}

int p3gate_cli(int argc, char **argv)
{
    int explain = 0, canonical = 0, safe = 0, check, rc;
    const char *input = NULL, *elf = NULL, *cli_mods = NULL, *cli_reloaded = NULL, *cli_textures = NULL, *pkg = NULL, *sha = NULL, *lock = NULL, *iso = NULL;
    static FileUse use;
    char why[1024];
    static P4ModsLaunch launch;
    P3GateSelection sel;
    int kind = P3GATE_LAUNCH_PLAIN;

    if (argc < 2 || strcmp(argv[1], "--orpheus-mods") != 0) return -1;
    if (argc < 3 || (strcmp(argv[2], "check") && strcmp(argv[2], "plan"))) return cli_usage();
    check = !strcmp(argv[2], "check");
    for (int i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--explain")) explain = 1;
        else if (!strcmp(a, "--canonical")) canonical = 1;
        else if (!strcmp(a, "--safe-mode")) safe = 1;
        else if (!strcmp(a, "--input") && i + 1 < argc) input = argv[++i];
        else if (!strcmp(a, "--elf") && i + 1 < argc) elf = argv[++i];
        else if (!strcmp(a, "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(a, "--mods") && i + 1 < argc) cli_mods = argv[++i];
        else if (!strcmp(a, "--reloaded")) cli_reloaded = "auto";
        else if (!strncmp(a, "--reloaded=", 11)) cli_reloaded = a + 11;
        else if (!strcmp(a, "--textures") && i + 1 < argc) cli_textures = argv[++i];
        else if (!strcmp(a, "--package") && i + 1 < argc) pkg = argv[++i];
        else if (!strcmp(a, "--sha256") && i + 1 < argc) sha = argv[++i];
        else if (!strcmp(a, "--lock") && i + 1 < argc) lock = argv[++i];
        else return cli_usage();
    }
    G.cache_readonly = 1;
    G.mode = MP_MODE_MANAGE;
    if (input != NULL) {
        /* authoring simulation: a synthetic input with synthetic providers; no settings, no selection, no launch facts: never a Play approval */
        FILE *f = p4_host_fopen(input, "rb");
        char *text;
        long n;
        if (f == NULL) { fprintf(stdout, "cannot read %s\n", input); return 2; }
        fseek(f, 0, SEEK_END);
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
        text = malloc((size_t)n + 1);
        if (text == NULL || fread(text, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(text); return 2; }
        fclose(f);
        text[n] = '\0';
        mp_input_init(&G.in);
        rc = mp_parse_input(text, &G.in, NULL, 0, why, sizeof why);
        free(text);
        if (rc != 0) { fprintf(stdout, "%s: %s\n", input, why); return 2; }
        mp_resolve(&G.in, &G.plan);
        if (check) {
            if (G.plan.code == MP_OK)
                fprintf(stdout, "SIMULATION OK mode %s, %d sources, plan %s content %s (synthetic input: not a launch check)\n", mp_mode_name(G.plan.mode), G.plan.n,
                        G.plan.plan_sha256, G.plan.content_sha256);
            else
                fprintf(stdout, "SIMULATION REFUSED %s: %s\n", mp_code_name(G.plan.code), G.plan.refusal);
        } else {
            if (explain || !canonical) mp_explain(&G.in, &G.plan, stdout);
            if (canonical && G.plan.canonical) fputs(G.plan.canonical, stdout);
        }
        return G.plan.code == MP_OK ? 0 : 1;
    }
    /* the same steps as a start: safe mode, the selection (p3gate_select_launch), the plan, the post-plan checks, the boot record's verdict */
    {
        const char *env = genv("P4PC_SAFE_MODE");
        if (safe || (env != NULL && !strcmp(env, "1"))) {
            fprintf(stdout, "OFF safe: every mod source is off for such a start (%s)\n", safe ? "--safe-mode" : "P4PC_SAFE_MODE=1");
            return 0;
        }
    }
    G.begun = 1;
    if ((pkg && set_checked("P4PC_MODS_PACKAGE", pkg)) || (sha && set_checked("P4PC_MODS_SHA256", sha)) || (lock && set_checked("P4PC_MODS_LOCK", lock))) {
        fprintf(stdout, "REFUSED %s: the selection cannot be set\n", mp_code_name(MP_ERR_SOURCE));
        return 1;
    }
    memset(&launch, 0, sizeof launch);
    if (cli_mods != NULL) {
        kind = P3GATE_LAUNCH_MODS;
        launch.kind = P4MODS_LAUNCH_MODS;
        snprintf(launch.mods, sizeof launch.mods, "%s", cli_mods);
        snprintf(launch.reloaded, sizeof launch.reloaded, "%s", cli_reloaded ? cli_reloaded : "");
    } else if (cli_reloaded != NULL) {
        kind = P3GATE_LAUNCH_RELOADED;
        launch.kind = P4MODS_LAUNCH_RELOADED;
        snprintf(launch.reloaded, sizeof launch.reloaded, "%s", cli_reloaded);
    }
    p3gate_set_launch(kind);
    (void)p3gate_select_launch(kind, kind == P3GATE_LAUNCH_PLAIN ? NULL : &launch, cli_textures, 1, &sel);
    if (G.selection_error[0]) {
        fprintf(stdout, "REFUSED %s: %s\n", mp_code_name(MP_ERR_SOURCE), G.selection_error);
        return 1;
    }
    if (!env_nonempty("P4PC_MODS_DIR") && !env_nonempty("P4PC_RELOADED") && !env_nonempty("P4PC_TEXTURE_PACK") && !env_nonempty("P4PC_MODS_PACKAGE")) {
        fprintf(stdout, "OFF nothing selected: such a start plays the game without mods\n");
        return 0;
    }
    state_dir_init();
    cache_load();
    if (build_input(elf, why, sizeof why) != 0) {
        fprintf(stdout, "REFUSED %s: %s\n", mp_code_name(MP_ERR_SOURCE), why);
        return 1;
    }
    mp_resolve(&G.in, &G.plan);
    rc = G.plan.code;
    if (rc == MP_OK && G.in.n_sources == 0) {
        fprintf(stdout, "OFF empty: the selection has nothing to play (no source with files)\n");
        return 0;
    }
    if (rc == MP_OK && (rc = plan_refusal(why, sizeof why)) != 0) {
        fprintf(stdout, "REFUSED %s: %s\n", mp_code_name(rc), why);
        return 1;
    }
    if (rc == MP_OK && G.state_dir[0]) {
        char plan[MP_HEX], nonce[33];
        int starts;
        if (boot_read(G.state_dir, plan, &starts, nonce) == 0 && !strcmp(plan, G.plan.plan_sha256) && starts + 1 > P3GATE_BOOT_TRIES) {
            fprintf(stdout, "REFUSED %s: the next start of this plan is refused once (two unfinished starts)\n", mp_code_name(MP_ERR_BOOT));
            return 1;
        }
    }
    file_use_disc(iso, &use);
    file_use_count(&use);
    if (check) {
        if (rc == MP_OK) {
            /* the verdict line keeps its shape (scripts read `^OK .* plan HEX content HEX`); WARN replaces OK when no file is used */
            const int none = use.disc && use.files > 0 && use.used[FU_REPLACES] == 0;
            fprintf(stdout, "%s mode %s, %d sources, profile %s, disc %s, plan %s content %s\n", none ? "WARN" : "OK", mp_mode_name(G.plan.mode), G.plan.n,
                    G.profile == 4 ? "proof" : G.profile == 2 ? "dev" : "player", G.disc_status, G.plan.plan_sha256, G.plan.content_sha256);
            if (file_use_check(&use, stdout)) return 3;
        } else {
            fprintf(stdout, "REFUSED %s: %s\n", mp_code_name(G.plan.code), G.plan.refusal);
        }
    } else {
        if (explain || !canonical) mp_explain(&G.in, &G.plan, stdout);
        if (canonical && G.plan.canonical) fputs(G.plan.canonical, stdout);
        if (explain || !canonical) file_use_explain(&use, stdout);
    }
    return rc == MP_OK ? 0 : 1;
}
