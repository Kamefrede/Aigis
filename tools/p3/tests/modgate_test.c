/* The mods gate (src/platform/mod/modgate.c) with the real mods folder layer, VFS and mod API host, synthetic files only (no disc, no game).
 * One scenario per process (the layer and the VFS keep their state for the process): tools/p3/tests/modgate.sh runs them all.
 *
 *   modgate_test WORKDIR SCENARIO [EXPECT]
 *
 * off                 nothing selected: Off, nothing read or written, no layer
 * safe, safe-env      every selector set (Aemulus folder, Reloaded-II, texture pack, rules package, developer override) and --safe-mode /
 *                     P4PC_SAFE_MODE=1: the selectors are cleared before anything reads them, nothing armed, no layer, the mod API hard off
 * armed               Aemulus folder + texture pack + noop rules package: one plan (legacy), armed whole, files served, the plan written
 * drift-open          a mod file rewritten after the plan: its first read stops the game
 * drift-mount         a file added to the folder between the plan and the mount: the mount stops the game
 * drift-tex           a texture file rewritten after the plan: its load is refused and the stop is posted; the game thread stops at its next
 *                     frame (p3gate_poll), not inside the guard
 * drift-tex-worker    the same refusal on another thread (the texture workers): no stop on that thread, the stop on the game thread's poll
 * cache-run N         the hash cache in a settings folder: start 1 hashes the Aemulus files and the executable, start 2 reads them all from the
 *                     cache; the texture pack files are admitted by identity both times (never hashed)
 * bad-folder          a selected folder that does not exist: the whole set refused, NOTHING armed (not the texture pack, not the rules)
 * bad-rules           a rules package with a wrong digest next to a good Aemulus folder: refused, and no legacy layer is left active
 * rules-host-refused  the gate admitted the package but the mod API refused it at boot: the file layers are disarmed too
 * boot                the boot record: two unfinished starts of one plan, the third start is refused once
 * boot-run EXPECT     a whole start with the boot record (the script runs it four times: legacy, legacy, off, legacy)
 * stale               hostile stale selectors with no source (a digest, a lock, the trace and log switches, the Reloaded-II program folder,
 *                     the texture cache size): Off, every one cleared, the mod API hard off (no selector leak)
 * catalogue           the planner catalogue rebuilt from the linked registry equals mp_input_init's static rows (feat/mods3 join)
 * parity N            check = arm: package N of kParity planned by the gate and then booted by the host: armed by the gate exactly when
 *                     the host makes it active (the script runs N = 0 .. count-1)
 * override-checked    a checked plan beside a developer override directory: refused, nothing armed
 * frozen              the package file rewritten between the plan and the boot: the host arms the bytes the gate planned
 *
 * stage0fix (the launch, the mount fence, the selection):
 * classify            the pure profile decision over every launch kind x request x capability x save folder
 * escalate KIND       a proof request with the proof-only stall fixture, WITHOUT the harness: a plain start (no capability), --mods, Aemulus,
 *                     Reloaded-II, an explicit executable, SDL_AUDIODRIVER set, P4PC_CONFIG set, a capability for another save folder, a
 *                     capability whose save folder is the ordinary card: the whole set refused, the host never active, nothing left armed
 * proof-ok            the harness's start (plain + capability for its scratch card): the stall fixture arms; the capability is consumed
 * dev-saves           a dev start whose saves would be the ordinary card: armed in dev, P4PC_SAVE_DIR moved to <settings>/save-dev
 * dev-mods            a dev request in a --mods start: refused (a mod manager's start is a player's)
 * mount-moved         the planned Aemulus folder renamed before the mount: the plan's index mounts, its first read stops (never a silent drop)
 * mount-fail          a planned layer refused at the mount: nothing mounted, the game stops (never a subset)
 * mount-lost          the staged layers lost before the mount: the mounted set differs from the plan's: stop
 * override-refused    a refused plan beside a developer override directory: the override is cleared AND forbidden (actual VFS read)
 * tex-deep            a texture pack folder deeper than the scan takes: the whole set refused (no partial scan)
 * lock-bad            a lock that is a 64-hex prefix plus garbage: refused
 * selection           the one selection's precedence (start = CLI): launch kinds, settings, texture pack sources, safe
 * selection-error     a selection the launch could not honour: the whole set refused, the rest not played
 * receipt             armed + mounted: admission.txt (state, profile, launch, plan, mount set committed, textures pending), the texture root
 * boot-nonce          a completion from another start (another nonce) does not reset this start's count
 * vita-folder         the Vita's folder: found in any case and one folder too deep; a file that is no archive refuses the mod
 * vita-damaged        the same with an archive that is cut
 * vita-loose          voice pieces that Aemulus's Build merges, beside no archive: armed, and the notice; with the archive there is none
 * vita-start N        whole starts on the Vita: N=1 checks each file, N=2 opens none, N=3 (one file changed) opens that one
 * cli N               `--orpheus-mods check` of parity package N (the same selection and checks as a start): its plan hash or refusal
 *
 * o2-play (novice1 fix 1: check said OK for a folder of which the game reads nothing):
 * cli-files N         `check` and `plan --explain` of a --mods folder against a synthetic disc index: N=0 a mixed folder (a replacing file,
 *                     archive-member folders, a folder one level too deep, a stray file, a .tbp): OK + the count + every unused file named
 *                     with its reason; N=1 only a stray file: WARN, exit 3; N=2 the mixed folder with no disc: OK, the count unknown and why */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#include "mods_folder.h"
#include "vfs.h"
#include "modgate.h"
#include "p3mod_host.h"
#include "p4pc/os.h"
#include "p4pc/settings.h"

/* the parts of the game the gate and the host link against */
int (*p4gl_texreplace_guard)(const char *path);
void (*p4gl_texreplace_guard_poll)(void);
const char *(*p4gl_texpack_admitted)(void);
void (*p4gl_texpack_report)(int on, const char *why);
extern int p3gate_test_vita;
void p3gate_test_nonce(const char *nonce);
void p3gate_test_fail_layer(int position);
int p4_settings_register(const P4SettingsEntry *entry) { (void)entry; return 0; }
uint32_t p4pc_flip_count(void) { return 0; }
const char *p4_build_id(void) { return "test"; }
int p3gate_test_stops(void);
int p3gate_test_counts(int which); /* 0 hashed, 1 from the hash cache, 2 by identity, 3 opened by the check */

/* drift-tex-worker: the guard called on another thread, as the texture workers do */
static const char *g_worker_path;
static int g_worker_rc = -2, g_worker_stops = -1;
#ifdef _WIN32
static DWORD WINAPI worker(LPVOID arg)
#else
static void *worker(void *arg)
#endif
{
    (void)arg;
    g_worker_rc = p4gl_texreplace_guard(g_worker_path);
    g_worker_stops = p3gate_test_stops(); /* still on the worker: nothing stopped here */
    return 0;
}
static int run_worker(void)
{
#ifdef _WIN32
    HANDLE t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    if (t == NULL) return -1;
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    return 0;
#else
    pthread_t t;
    if (pthread_create(&t, NULL, worker, NULL) != 0) return -1;
    return pthread_join(t, NULL);
#endif
}
static int out_redirected; /* cli-files: stdout is the CLI's text file */
static int keep_files; /* cache-run 2: the files of start 1, untouched (their identities are what the cache holds) */

static int checks, failures;
#define CHECK(c)                                                                                 \
    do {                                                                                         \
        checks++;                                                                                \
        if (!(c)) {                                                                              \
            failures++;                                                                          \
            fprintf(stderr, "modgate_test: FAIL line %d: %s\n", __LINE__, #c);                   \
        }                                                                                        \
    } while (0)

static char base[1024];
static const char kPackage[] = "orpheus-mod=0;id=proof.b;version=1;provider=orpheus.noop;owns=damage.before_clamp;observes=battle.begin,battle.end,trace";
static const char kPackageSha[] = "e2941945f069430a0ba2aba4db9d33ada8c8b39676188d46b51b08f4384c355b";

static void put(const char *relative, const char *text)
{
    char path[2048], dir[2048];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", base, relative);
    if (keep_files && (f = fopen(path, "rb")) != NULL) { fclose(f); return; }
    for (char *p = path + strlen(base) + 1; *p; p++)
        if (*p == '/') {
            snprintf(dir, sizeof dir, "%.*s", (int)(p - path), path);
            p4_os_mkdir(dir);
        }
    f = fopen(path, "wb");
    if (f == NULL) { fprintf(stderr, "modgate_test: cannot write %s\n", path); exit(2); }
    fputs(text, f);
    fclose(f);
}

/* an archive of empty members, as the game's PACs are laid out (mods_check.c) */
static void put_pac(const char *relative, int members)
{
    char path[2048];
    unsigned char header[256] = "member";
    FILE *f;
    put(relative, "");
    snprintf(path, sizeof path, "%s/%s", base, relative);
    if ((f = fopen(path, "wb")) == NULL) { fprintf(stderr, "modgate_test: cannot write %s\n", path); exit(2); }
    while (members-- > 0) fwrite(header, 1, sizeof header, f);
    fclose(f);
}

static int exists(const char *relative)
{
    char path[2048];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", base, relative);
    f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static char *slurp(const char *relative)
{
    char path[2048], *t;
    FILE *f;
    long n;
    snprintf(path, sizeof path, "%s/%s", base, relative);
    if ((f = fopen(path, "rb")) == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    t = malloc((size_t)n + 1);
    if (t && fread(t, 1, (size_t)n, f) != (size_t)n) { free(t); t = NULL; }
    if (t) t[n] = '\0';
    fclose(f);
    return t;
}

static int read_all(const char *ps2_path, char *out, size_t cap)
{
    int fd = vfs_open(ps2_path, 0), n;
    if (fd < 0) return -1;
    n = vfs_read(fd, out, (int)cap - 1);
    vfs_close(fd);
    if (n < 0) return -1;
    out[n] = '\0';
    return n;
}

static void env(const char *name, const char *rel_or_value, int is_path)
{
    char v[2048];
    if (is_path) snprintf(v, sizeof v, "%s/%s", base, rel_or_value);
    else snprintf(v, sizeof v, "%s", rel_or_value);
    p4_os_setenv(name, v, 1);
}

static int env_empty(const char *name)
{
    const char *v = getenv(name);
    return v == NULL || v[0] == '\0';
}

/* the files of every scenario */
static void tree(void)
{
    char inl[600];
    put("aem/SLUS_216.21.ELF", "the executable Aemulus keeps");
    put("aem/DATA/FIELD/F001.BIN", "mod field");
    put("aem/BTL/BATTLE/MSG.TBL", "mod battle text");
    put("tex/8f2c0000aaaa0001-1b0e000000000000-00005993.png", "png bytes");
    put("tex/sub/0000000000000002-0000000000000000-00000014.dds", "dds bytes");
    put("dev/DATA/FIELD/F001.BIN", "developer field");
    put("game/SLUS_216.21", "the game executable");
    put("state/.keep", "");
    env("P4PC_MODS_STATE_DIR", "state", 1);
    env("P4PC_MODS_PROFILE", "proof", 0); /* these are proof runs (the noop package observes the trace: dev / proof only) */
    /* the harness's proof capability (rrun.sh writes it beside each proof run): its scratch card, never the ordinary one (state/save) */
    {
        char cap[1200];
        snprintf(cap, sizeof cap, "orpheus-proof-capability 1\nsave %s/runsave\n", base);
        put("proof.cap", cap);
        env("P4PC_MODS_PROOF", "proof.cap", 1);
        env("P4PC_SAVE_DIR", "runsave", 1);
    }
    p3gate_set_launch(P3GATE_LAUNCH_PLAIN);
    snprintf(inl, sizeof inl, "inline:%s", kPackage);
    (void)inl;
}

static void select_all(void)
{
    char inl[600];
    env("P4PC_MODS_DIR", "aem", 1);
    env("P4PC_TEXTURE_REPLACE", "tex", 1);
    snprintf(inl, sizeof inl, "inline:%s", kPackage);
    env("P4PC_MODS_PACKAGE", inl, 0);
    env("P4PC_MODS_SHA256", kPackageSha, 0);
}

/* check = arm: packages the gate plans and the host boots; `active` = what both must answer */
static const struct { const char *text; int active; const char *profile; } kParity[] = {   /* profile NULL: proof */
    {"orpheus-mod=0;id=proof.b;version=1;provider=orpheus.noop;owns=damage.before_clamp;observes=battle.begin,battle.end,trace,rand", 1},
    {"orpheus-mod=0;id=proof.c;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=trace", 1},
    {"orpheus-mod=0;id=p.obs;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=battle.begin", 0}, /* demo takes no battle.begin */
    {"orpheus-mod=0;id=p.fix;version=1;provider=orpheus.noop;owns=fixture.order_hold", 0},  /* noop cannot own the fixture decision */
    {"orpheus-mod=0;id=proof.stall;version=1;provider=orpheus.fixture-stall;owns=fixture.order_hold;observes=trace", 1}, /* a test run */
    {"orpheus-mod=0;id=p.unk;version=1;provider=orpheus.noop;observes=battle.middle", 0},
    {"orpheus-mod=0;id=p.ai;version=1;provider=orpheus.noop;owns=ai.tables", 0},              /* a catalogue decision no host has */
    {"orpheus-mod=0;id=p.nl;version=1;provider=orpheus.absent", 0},
    {"orpheus-mod=0;id=p.r;version=1;provider=orpheus.noop;observes=rand", 1},
    {"orpheus-mod=0;id=p.dup;version=1;provider=orpheus.noop;owns=damage.before_clamp,damage.before_clamp", 1},
    /* profiles (docs/p3/MODAPI-CONTRACTS.md 2.1): an unavailable provider / event never arms, at check or at boot */
    {"orpheus-mod=0;id=proof.c;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=trace", 0, "player"},
    {"orpheus-mod=0;id=proof.stall;version=1;provider=orpheus.fixture-stall;owns=fixture.order_hold;observes=trace", 0, "player"},
    {"orpheus-mod=0;id=proof.b;version=1;provider=orpheus.noop;owns=damage.before_clamp;observes=battle.begin,battle.end,trace,rand", 0, "player"},
    {"orpheus-mod=0;id=p.n;version=1;provider=orpheus.noop;owns=damage.before_clamp;observes=battle.begin,battle.end", 1, "player"},
    {"orpheus-mod=0;id=proof.c;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=trace", 1, "dev"},
    {"orpheus-mod=0;id=proof.stall;version=1;provider=orpheus.fixture-stall;owns=fixture.order_hold;observes=trace", 0, "dev"},
    {"orpheus-mod=0;id=p.n;version=1;provider=orpheus.noop;owns=damage.before_clamp", 0, "stub"},   /* not a game profile */
    {"orpheus-mod=0;id=p.n;version=1;provider=orpheus.noop;owns=damage.before_clamp", 0, "bogus"},
};
#define PARITY_COUNT ((int)(sizeof kParity / sizeof kParity[0]))

static void select_package(const char *text)
{
    char inl[700], sha[65];
    snprintf(inl, sizeof inl, "inline:%s", text);
    mp_sha256(text, strlen(text), sha);
    env("P4PC_MODS_PACKAGE", inl, 0);
    env("P4PC_MODS_SHA256", sha, 0);
}

/* every selector the gate owns (modgate.c kSelectors) plus the texture cache setting: none may survive a refusal or Off */
static int no_selector_left(int developer_too)
{
    static const char *const k[] = {"P4PC_MODS_DIR", "P4PC_RELOADED", "P4PC_RELOADED_APP", "P4PC_TEXTURE_PACK", "P4PC_TEXTURE_REPLACE", "P4PC_MODS_PACKAGE",
                                     "P4PC_MODS_SHA256", "P4PC_MODS_TRACE", "P4PC_MODS_LOG", "P4PC_MODS_LOCK", "P4PC_MODS_PROFILE", "P4PC_MODS_PROOF",
                                     "P4PC_TEXTURE_CACHE_MB", "P4PC_MODS_MANAGED_SAVE"};
    int ok = 1;
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (!env_empty(k[i])) { fprintf(stderr, "modgate_test: selector %s left: %s\n", k[i], getenv(k[i])); ok = 0; }
    if (developer_too && !env_empty("P4PC_OVERRIDE_DIR")) ok = 0;
    return ok;
}

static int nothing_armed(void)
{
    int ok = !p3gate_armed() && p3gate_mode() == MP_MODE_OFF;
    ok &= p4mods_register() == 0 && p4mods_layer_count() == 0 && p4mods_file_count() == 0;
    ok &= env_empty("P4PC_MODS_DIR") && env_empty("P4PC_TEXTURE_REPLACE") && env_empty("P4PC_MODS_PACKAGE") && env_empty("P4PC_RELOADED");
    p3mod_boot();
    ok &= g_p3mod_state == P3MOD_STATE_OFF && g_p3mod_on == 0;
    return ok;
}

int main(int argc, char **argv)
{
    char elf[1200], buf[256];
    const char *scenario;
    char *args[4] = {"p3pc", NULL, NULL, NULL};
    int n = 1;

    if (argc < 3) { fprintf(stderr, "usage: modgate_test WORKDIR SCENARIO [EXPECT]\n"); return 2; }
    scenario = argv[2];
    snprintf(base, sizeof base, "%s/%s", argv[1], !strcmp(scenario, "boot-run") ? "boot-run" : scenario);
    keep_files = (!strcmp(scenario, "cache-run") || !strcmp(scenario, "vita-start")) && argc > 3 && strcmp(argv[3], "1") != 0;
    /* boot-run: the four starts see the SAME files (rewriting them changes the texture pack's identity in the plan, and with it the plan
     * the boot record counts: on a slow host (Wine) the starts crossed a time-stamp second and planned anew) */
    if (!strcmp(scenario, "boot-run")) keep_files = 1;
    p4_os_mkdir(argv[1]);
    p4_os_mkdir(base);
    tree();
    snprintf(elf, sizeof elf, "%s/game/SLUS_216.21", base);

    if (!strcmp(scenario, "off")) {
        n = p3gate_begin(1, args);
        CHECK(n == 1 && !p3gate_safe());
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF);
        CHECK(nothing_armed());
        CHECK(!exists("state/launch-plan.txt") && !exists("state/mods-boot.txt") && !exists("state/mods-hashes.tsv"));
    } else if (!strcmp(scenario, "safe") || !strcmp(scenario, "safe-env")) {
        select_all();
        env("P4PC_RELOADED", "auto", 0);
        env("P4PC_OVERRIDE_DIR", "dev", 1);
        if (!strcmp(scenario, "safe")) {
            args[n++] = "--safe-mode";
            args[n++] = "DISC.iso";
        } else {
            p4_os_setenv("P4PC_SAFE_MODE", "1", 1);
            args[n++] = "DISC.iso";
        }
        n = p3gate_begin(n, args);
        CHECK(p3gate_safe());
        CHECK(n == 2 && !strcmp(args[1], "DISC.iso") && args[2] == NULL); /* --safe-mode taken out of argv */
        CHECK(env_empty("P4PC_OVERRIDE_DIR") && env_empty("P4PC_MODS_SHA256"));
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF);
        CHECK(nothing_armed());
        CHECK(vfs_mount(NULL, getenv("P4PC_OVERRIDE_DIR")) == 0);
        CHECK(read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) < 0); /* neither the mods folder nor the developer's */
        CHECK(!exists("state/launch-plan.txt") && !exists("state/mods-boot.txt"));
    } else if (!strcmp(scenario, "armed") || !strcmp(scenario, "drift-open") || !strcmp(scenario, "drift-tex") || !strcmp(scenario, "drift-tex-worker") ||
               !strcmp(scenario, "drift-mount") || !strcmp(scenario, "rules-host-refused")) {
        char *plan;
        select_all();
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_LEGACY && p3gate_armed());
        /* a fresh settings folder: the executable and the 3 Aemulus files read; the 2 texture files by identity only */
        CHECK(p3gate_test_counts(0) >= 3 && p3gate_test_counts(1) == 0 && p3gate_test_counts(2) == 2);
        CHECK(p3gate_plan() != NULL && p3gate_plan()->n == 3 && p3gate_plan()->code == MP_OK);
        plan = slurp("state/launch-plan.txt");
        CHECK(plan != NULL && strncmp(plan, "orpheus-launch-plan", 19) == 0 && strstr(plan, base) == NULL); /* no absolute path */
        free(plan);
        CHECK(exists("state/launch-plan-explain.txt") && exists("state/mods-boot.txt") && exists("state/mods-hashes.tsv"));
        if (!strcmp(scenario, "drift-mount")) {
            /* a file added between the plan and the mount: the mount is the plan's own index (never a second scan): the file is not served */
            put("aem/DATA/NEW.BIN", "another Build");
            CHECK(p4mods_register() == 0 && p4mods_layer_count() == 1 && p4mods_file_count() == 2);
            CHECK(vfs_mount(NULL, NULL) == 0 && read_all("DATA/NEW.BIN", buf, sizeof buf) < 0);
            CHECK(read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) > 0 && !strcmp(buf, "mod field"));
            CHECK(p3gate_test_stops() == 0);
        } else if (!strcmp(scenario, "rules-host-refused")) {
            env("P4PC_MODS_SHA256", "0000000000000000000000000000000000000000000000000000000000000000", 0);
            p3mod_boot(); /* the host refuses what the gate admitted (here: the digest changed under it) */
            CHECK(g_p3mod_state == P3MOD_STATE_REFUSED);
            p3gate_after_rules();
            CHECK(!p3gate_armed() && p4mods_register() == 0 && p4mods_layer_count() == 0 && env_empty("P4PC_TEXTURE_REPLACE"));
        } else {
            CHECK(p4mods_register() == 0 && p4mods_layer_count() == 1 && p4mods_file_count() == 2);
            CHECK(vfs_mount(NULL, NULL) == 0);
            p3mod_boot();
            CHECK(g_p3mod_state == P3MOD_STATE_ACTIVE);
            p3gate_after_rules();
            CHECK(p3gate_armed());
            if (!strcmp(scenario, "drift-open")) {
                put("aem/DATA/FIELD/F001.BIN", "mod field, rebuilt by another Aemulus Build");
                CHECK(read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) < 0);
                CHECK(p3gate_test_stops() == 1);
            } else if (!strcmp(scenario, "drift-tex")) {
                char path[1200];
                put("tex/sub/0000000000000002-0000000000000000-00000014.dds", "dds bytes, a newer pack");
                snprintf(path, sizeof path, "%s/tex/sub/0000000000000002-0000000000000000-00000014.dds", base);
                CHECK(p4gl_texreplace_guard != NULL && p4gl_texreplace_guard(path) != 0);
                CHECK(p3gate_test_stops() == 0); /* refused and posted: the guard itself never stops the game */
                CHECK(p4gl_texreplace_guard(path) != 0 && p3gate_test_stops() == 0); /* still refused, one post */
                CHECK(p4gl_texreplace_guard_poll != NULL);
                p4gl_texreplace_guard_poll(); /* the game thread's next frame */
                CHECK(p3gate_test_stops() == 1);
                p4gl_texreplace_guard_poll();
                CHECK(p3gate_test_stops() == 1); /* handled once */
            } else if (!strcmp(scenario, "drift-tex-worker")) {
                static char path[1200];
                put("tex/8f2c0000aaaa0001-1b0e000000000000-00005993.png", "png bytes of another pack version");
                snprintf(path, sizeof path, "%s/tex/8f2c0000aaaa0001-1b0e000000000000-00005993.png", base);
                g_worker_path = path;
                CHECK(p4gl_texreplace_guard != NULL && run_worker() == 0);
                CHECK(g_worker_rc != 0 && g_worker_stops == 0); /* the worker got a refusal, and no stop ran on it */
                CHECK(p3gate_test_stops() == 0);
                p3gate_poll(); /* the game thread */
                CHECK(p3gate_test_stops() == 1);
            } else {
                char path[1200];
                CHECK(read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) > 0 && !strcmp(buf, "mod field"));
                CHECK(read_all("BTL/BATTLE/MSG.TBL", buf, sizeof buf) > 0 && !strcmp(buf, "mod battle text"));
                snprintf(path, sizeof path, "%s/tex/8f2c0000aaaa0001-1b0e000000000000-00005993.png", base);
                CHECK(p4gl_texreplace_guard != NULL && p4gl_texreplace_guard(path) == 0);
                CHECK(p3gate_test_stops() == 0);
            }
        }
    } else if (!strcmp(scenario, "bad-folder")) {
        select_all();
        env("P4PC_MODS_DIR", "no-such-folder", 1);
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF);
        CHECK(nothing_armed()); /* the texture pack and the rules package were fine: still nothing */
        CHECK(!exists("state/mods-boot.txt"));
    } else if (!strcmp(scenario, "bad-rules")) {
        select_all();
        env("P4PC_MODS_SHA256", "1111111111111111111111111111111111111111111111111111111111111111", 0);
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF);
        CHECK(nothing_armed()); /* no legacy layer left behind the rejected rules package */
        CHECK(vfs_mount(NULL, NULL) == 0 && read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) < 0);
    } else if (!strcmp(scenario, "boot")) {
        char state[1200];
        static const char a[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        static const char b[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
        snprintf(state, sizeof state, "%s/state", base);
        CHECK(p3gate_boot_check(state, a) == 0); /* start 1 */
        CHECK(p3gate_boot_check(state, a) == 0); /* start 2: the first did not complete */
        CHECK(p3gate_boot_check(state, a) == 1); /* start 3: two unfinished starts: refused once */
        CHECK(p3gate_boot_check(state, a) == 0); /* start 4 tries again */
        p3gate_boot_done(state, a);
        CHECK(p3gate_boot_check(state, a) == 0 && p3gate_boot_check(state, a) == 0); /* a completed start resets the count */
        CHECK(p3gate_boot_check(state, b) == 0 && p3gate_boot_check(state, b) == 0); /* another plan counts on its own */
        CHECK(p3gate_boot_check(state, b) == 1);
    } else if (!strcmp(scenario, "cache-run")) {
        const int start = argc > 3 ? atoi(argv[3]) : 1;
        select_all();
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_LEGACY && p3gate_armed());
        if (start == 1) CHECK(p3gate_test_counts(0) >= 3 && p3gate_test_counts(1) == 0);
        else CHECK(p3gate_test_counts(0) == 0 && p3gate_test_counts(1) >= 3); /* nothing read again */
        CHECK(p3gate_test_counts(2) == 2);
        {
            char *cache = slurp("state/mods-hashes.tsv");
            int lines = 0;
            for (const char *p = cache; p && *p; p++) lines += *p == '\n';
            CHECK(cache != NULL && lines == 1 + p3gate_test_counts(0) + p3gate_test_counts(1) && strstr(cache, "/tex/") == NULL); /* the pack is not in it */
            free(cache);
        }
        printf("cache-run %d: %d files hashed, %d from the cache, %d by identity\n", start, p3gate_test_counts(0), p3gate_test_counts(1), p3gate_test_counts(2));
    } else if (!strcmp(scenario, "boot-run")) {
        const char *want = argc > 3 ? argv[3] : "legacy";
        int mode;
        select_all();
        n = p3gate_begin(1, args);
        mode = p3gate_resolve(elf);
        CHECK(!strcmp(mp_mode_name(mode), want));
        if (mode == MP_MODE_OFF) CHECK(nothing_armed());
    } else if (!strcmp(scenario, "stale")) {
        env("P4PC_MODS_SHA256", kPackageSha, 0);
        env("P4PC_MODS_LOCK", kPackageSha, 0);
        env("P4PC_MODS_TRACE", "1", 0);
        env("P4PC_MODS_LOG", "state/mod.log", 1);
        env("P4PC_RELOADED_APP", "aem", 1);
        env("P4PC_TEXTURE_CACHE_MB", "64", 0);
        env("P4PC_MODS_PROFILE", "proof", 0);
        env("P4PC_MODS_MANAGED_SAVE", "proof", 0); /* C1a: Off clears it with the profile, so the card stays ordinary */
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF);
        CHECK(nothing_armed());
        CHECK(no_selector_left(0));
        CHECK(!exists("state/mod.log") && !exists("state/launch-plan.txt") && !exists("state/mods-hashes.tsv"));
    } else if (!strcmp(scenario, "catalogue")) {
        MpInput a, b;
        mp_input_init(&a);
        mp_input_init(&b);
        CHECK(p3gate_catalogue(&b) == a.n_providers);
        for (int i = 0; i < a.n_providers && i < b.n_providers; i++) {
            CHECK(!strcmp(a.providers[i].id, b.providers[i].id));
            CHECK(!strcmp(a.providers[i].decisions, b.providers[i].decisions));
            CHECK(!strcmp(a.providers[i].events, b.providers[i].events));
            CHECK(a.providers[i].fixture == b.providers[i].fixture);
            if (strcmp(a.providers[i].events, b.providers[i].events))
                fprintf(stderr, "  %s: static '%s', registry '%s'\n", a.providers[i].id, a.providers[i].events, b.providers[i].events);
        }
        CHECK(a.n_decisions == b.n_decisions);
    } else if (!strcmp(scenario, "parity")) {
        int k = argc > 3 ? atoi(argv[3]) : -1, mode, armed, active;
        if (k < 0 || k >= PARITY_COUNT) { printf("parity count %d\n", PARITY_COUNT); return k == -1 ? 0 : 2; }
        select_package(kParity[k].text);
        env("P4PC_MODS_PROFILE", kParity[k].profile ? kParity[k].profile : "proof", 0);
        n = p3gate_begin(1, args);
        mode = p3gate_resolve(elf);
        armed = p3gate_armed();
        p3mod_boot();
        p3gate_after_rules();
        active = g_p3mod_state == P3MOD_STATE_ACTIVE;
        printf("parity %d: profile %s, gate %s, host %s: %s\n", k, kParity[k].profile ? kParity[k].profile : "proof", mp_mode_name(mode),
               active ? "active" : g_p3mod_state == P3MOD_STATE_OFF ? "off" : "refused", kParity[k].text);
        printf("parity-plan %d: %s\n", k, armed && p3gate_plan() ? p3gate_plan()->plan_sha256 : "REFUSED");
        CHECK(armed == kParity[k].active);           /* what the plan said */
        CHECK(active == kParity[k].active);          /* what the boot did */
        CHECK(p3gate_armed() == active);             /* never armed beside a refused host, never refused by the host after a plan */
        CHECK(active || g_p3mod_state == P3MOD_STATE_OFF); /* a refusal is the plan's: the host never sees a package the plan refused */
        if (!active) CHECK(no_selector_left(0));
    } else if (!strcmp(scenario, "override-checked")) {
        select_package(kPackage);
        env("P4PC_OVERRIDE_DIR", "dev", 1);
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF);
        CHECK(nothing_armed());
        CHECK(no_selector_left(1));
    } else if (!strcmp(scenario, "frozen")) {
        char path[1200];
        put("pkg.txt", kPackage);
        snprintf(path, sizeof path, "%s/pkg.txt", base);
        p4_os_setenv("P4PC_MODS_PACKAGE", path, 1);
        env("P4PC_MODS_SHA256", kPackageSha, 0);
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_CHECKED && p3gate_armed());
        put("pkg.txt", "orpheus-mod=0;id=swapped;version=1;provider=orpheus.noop"); /* replaced between check and use */
        p3mod_boot();
        p3gate_after_rules();
        CHECK(g_p3mod_state == P3MOD_STATE_ACTIVE && !strcmp(g_p3mod.id, "proof.b") && p3gate_armed());
    } else if (!strcmp(scenario, "classify")) {
        P3GateLaunchFacts f;
        char why[600], save[1200], other[1200], ord[1200], capp[1200];
        int dev = 0;
        snprintf(save, sizeof save, "%s/runsave", base);
        snprintf(other, sizeof other, "%s/othersave", base);
        snprintf(ord, sizeof ord, "%s/state/save", base);
        snprintf(capp, sizeof capp, "%s/proof.cap", base);
        memset(&f, 0, sizeof f);
        f.ordinary[0] = ord;
        f.save_dir = save;
        /* player: the default whatever else is there */
        f.launch = P3GATE_LAUNCH_PLAIN;
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 1);
        f.request = "player";
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 1);
        f.request = "stub";
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 0);
        /* proof: only a plain start with the capability for its own isolated card */
        f.request = "proof";
        for (int k = P3GATE_LAUNCH_UNKNOWN; k <= P3GATE_LAUNCH_RELOADED; k++) {
            f.launch = k;
            f.proof = NULL;
            CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 0); /* no capability: never */
            f.proof = capp;
            CHECK(p3gate_classify(&f, &dev, why, sizeof why) == (k == P3GATE_LAUNCH_PLAIN ? 4u : 0u));
        }
        f.launch = P3GATE_LAUNCH_PLAIN;
        f.save_dir = other;
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 0); /* the capability is another card's */
        f.save_dir = NULL;
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 0);
        put("bad.cap", "orpheus-proof-capability 1\nsave x\nextra\n");
        snprintf(capp, sizeof capp, "%s/bad.cap", base);
        f.save_dir = save;
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 0); /* not exactly the capability */
        {
            char cap2[1300];
            snprintf(cap2, sizeof cap2, "orpheus-proof-capability 1\nsave %s\n", ord);
            put("ord.cap", cap2);
            snprintf(capp, sizeof capp, "%s/ord.cap", base);
            f.save_dir = ord;
            CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 0); /* the ordinary card: never a proof run's */
            snprintf(cap2, sizeof cap2, "orpheus-proof-capability 1\nsave %s/state\n", base);
            put("holds.cap", cap2);
            snprintf(capp, sizeof capp, "%s/holds.cap", base);
            snprintf(other, sizeof other, "%s/state", base);
            f.save_dir = other;
            CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 0); /* a folder holding the ordinary card */
        }
        /* dev: explicit, never a mod manager's start, saves off the ordinary card */
        f.request = "dev";
        f.proof = NULL;
        for (int k = P3GATE_LAUNCH_UNKNOWN; k <= P3GATE_LAUNCH_CLI; k++) {
            int ok = k == P3GATE_LAUNCH_PLAIN || k == P3GATE_LAUNCH_ELF || k == P3GATE_LAUNCH_CLI;
            f.launch = k;
            f.save_dir = save;
            CHECK(p3gate_classify(&f, &dev, why, sizeof why) == (ok ? 2u : 0u) && dev == 0);
        }
        f.launch = P3GATE_LAUNCH_PLAIN;
        f.save_dir = ord;
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 2 && dev == 1);
        f.save_dir = NULL;
        CHECK(p3gate_classify(&f, &dev, why, sizeof why) == 2 && dev == 1);
    } else if (!strcmp(scenario, "escalate")) {
        static const char kStall[] = "orpheus-mod=0;id=proof.stall;version=1;provider=orpheus.fixture-stall;owns=fixture.order_hold;observes=trace";
        const char *kind = argc > 3 ? argv[3] : "noarg";
        select_package(kStall);
        env("P4PC_MODS_DIR", "aem", 1);
        env("P4PC_OVERRIDE_DIR", "dev", 1);
        if (!strcmp(kind, "noarg")) p4_os_setenv("P4PC_MODS_PROOF", "", 1);
        else if (!strcmp(kind, "mods")) p3gate_set_launch(P3GATE_LAUNCH_MODS);
        else if (!strcmp(kind, "aemulus")) p3gate_set_launch(P3GATE_LAUNCH_PCSX2);
        else if (!strcmp(kind, "reloaded")) p3gate_set_launch(P3GATE_LAUNCH_RELOADED);
        else if (!strcmp(kind, "elf")) p3gate_set_launch(P3GATE_LAUNCH_ELF);
        else if (!strcmp(kind, "unknown")) p3gate_set_launch(P3GATE_LAUNCH_UNKNOWN);
        else if (!strcmp(kind, "audiodriver")) { p4_os_setenv("SDL_AUDIODRIVER", "dummy", 1); p4_os_setenv("P4PC_MODS_PROOF", "", 1); }
        else if (!strcmp(kind, "config")) { env("P4PC_CONFIG", "state/custom.ini", 1); p4_os_setenv("P4PC_MODS_PROOF", "", 1); }
        else if (!strcmp(kind, "othersave")) env("P4PC_SAVE_DIR", "othersave", 1);
        else if (!strcmp(kind, "ordinary")) {
            char cap[1300];
            snprintf(cap, sizeof cap, "orpheus-proof-capability 1\nsave %s/state/save\n", base);
            put("proof.cap", cap);
            env("P4PC_SAVE_DIR", "state/save", 1);
        } else { fprintf(stderr, "unknown escalation %s\n", kind); return 2; }
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF && p3gate_state() == P3GATE_STATE_REFUSED);
        CHECK(nothing_armed());
        CHECK(no_selector_left(1)); /* the developer override too */
        CHECK(vfs_mount(NULL, getenv("P4PC_OVERRIDE_DIR")) == 0 && read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) < 0);
        printf("escalate %s: refused as it must be\n", kind);
    } else if (!strcmp(scenario, "proof-ok")) {
        select_package("orpheus-mod=0;id=proof.stall;version=1;provider=orpheus.fixture-stall;owns=fixture.order_hold;observes=trace");
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_CHECKED && p3gate_armed());
        CHECK(env_empty("P4PC_MODS_PROOF")); /* consumed: a child or a restart never inherits it */
        p3mod_boot();
        p3gate_after_rules();
        CHECK(g_p3mod_state == P3MOD_STATE_ACTIVE && p3gate_armed());
    } else if (!strcmp(scenario, "dev-saves") || !strcmp(scenario, "dev-mods")) {
        char want[1200];
        select_package("orpheus-mod=0;id=proof.c;version=1;provider=orpheus.demo-damage;owns=damage.before_clamp;observes=trace");
        env("P4PC_MODS_PROFILE", "dev", 0);
        env("P4PC_SAVE_DIR", "state/save", 1); /* the ordinary card (beside the settings) */
        if (!strcmp(scenario, "dev-mods")) p3gate_set_launch(P3GATE_LAUNCH_MODS);
        n = p3gate_begin(1, args);
        if (!strcmp(scenario, "dev-mods")) {
            CHECK(p3gate_resolve(elf) == MP_MODE_OFF && p3gate_state() == P3GATE_STATE_REFUSED);
            CHECK(nothing_armed());
        } else {
            CHECK(p3gate_resolve(elf) == MP_MODE_CHECKED && p3gate_armed());
            snprintf(want, sizeof want, "%s/state/save-dev", base);
            CHECK(getenv("P4PC_SAVE_DIR") != NULL && !strcmp(getenv("P4PC_SAVE_DIR"), want));
            p3mod_boot();
            CHECK(g_p3mod_state == P3MOD_STATE_ACTIVE);
        }
    } else if (!strcmp(scenario, "mount-moved") || !strcmp(scenario, "mount-fail") || !strcmp(scenario, "mount-lost")) {
        char from[1200], to[1200];
        select_all();
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_LEGACY && p3gate_armed());
        if (!strcmp(scenario, "mount-moved")) {
            snprintf(from, sizeof from, "%s/aem", base);
            snprintf(to, sizeof to, "%s/aem-moved", base);
            CHECK(p4_os_rename(from, to) == 0);
            CHECK(p4mods_register() == 0 && p4mods_layer_count() == 1); /* the planned layer: never dropped silently */
            CHECK(vfs_mount(NULL, NULL) == 0);
            CHECK(read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) < 0 && p3gate_test_stops() == 1); /* its first read stops */
        } else {
            if (!strcmp(scenario, "mount-fail")) p3gate_test_fail_layer(0);
            else p4mods_unstage_all();
            CHECK(p4mods_register() != 0 && p4mods_layer_count() == 0);
            CHECK(p3gate_test_stops() >= 1);
            CHECK(vfs_mount(NULL, NULL) == 0 && read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) < 0); /* nothing of the set is served */
        }
    } else if (!strcmp(scenario, "override-refused")) {
        select_all();
        env("P4PC_MODS_SHA256", "1111111111111111111111111111111111111111111111111111111111111111", 0);
        env("P4PC_OVERRIDE_DIR", "dev", 1);
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF && p3gate_state() == P3GATE_STATE_REFUSED);
        CHECK(nothing_armed() && no_selector_left(1));
        {
            char dev[1200];
            snprintf(dev, sizeof dev, "%s/dev", base);
            CHECK(vfs_mount(NULL, dev) == 0); /* even a caller that still names it: forbidden for the process */
            CHECK(read_all("DATA/FIELD/F001.BIN", buf, sizeof buf) < 0);
        }
    } else if (!strcmp(scenario, "tex-deep")) {
        char rel[600] = "tex";
        for (int d = 0; d < 18; d++) strcat(rel, "/d");
        strcat(rel, "/0000000000000003-0000000000000000-00000014.dds");
        put(rel, "deep");
        select_all();
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF && p3gate_state() == P3GATE_STATE_REFUSED);
        CHECK(nothing_armed());
    } else if (!strcmp(scenario, "lock-bad")) {
        select_all();
        env("P4PC_MODS_LOCK", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa-garbage", 0);
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF && p3gate_state() == P3GATE_STATE_REFUSED);
        CHECK(nothing_armed());
    } else if (!strcmp(scenario, "selection")) {
        P3GateSelectIn in;
        P3GateSelection o;
        memset(&in, 0, sizeof in);
        in.cfg_mods = "ini-mods";
        in.cfg_reloaded = "ini-rl";
        in.ini_textures = "ini-tex";
        in.launch = P3GATE_LAUNCH_PLAIN;
        p3gate_select(&in, &o);
        CHECK(!strcmp(o.mods, "ini-mods") && !strcmp(o.reloaded, "ini-rl") && !strcmp(o.textures, "ini-tex")); /* ini-only selections count */
        in.env_texture_replace = "env-replace";
        p3gate_select(&in, &o);
        CHECK(!strcmp(o.textures, "env-replace"));
        in.env_texture_pack = "env-pack";
        p3gate_select(&in, &o);
        CHECK(!strcmp(o.textures, "env-pack"));
        in.cli_textures = "cli-tex";
        p3gate_select(&in, &o);
        CHECK(!strcmp(o.textures, "cli-tex"));
        in.launch = P3GATE_LAUNCH_MODS;
        in.launch_mods = "cmd-mods";
        in.launch_reloaded = "";
        p3gate_select(&in, &o);
        CHECK(!strcmp(o.mods, "cmd-mods") && o.reloaded[0] == '\0'); /* --mods alone: no configured Reloaded-II set */
        in.launch_reloaded = "auto";
        p3gate_select(&in, &o);
        CHECK(!strcmp(o.mods, "cmd-mods") && !strcmp(o.reloaded, "auto"));
        in.launch = P3GATE_LAUNCH_RELOADED;
        in.launch_mods = "";
        in.launch_reloaded = "where";
        p3gate_select(&in, &o);
        CHECK(o.mods[0] == '\0' && !strcmp(o.reloaded, "where"));
        in.launch = P3GATE_LAUNCH_PLAIN;
        in.launch_reloaded = "";
        in.started_by_reloaded = 1;
        in.cfg_reloaded = NULL;
        p3gate_select(&in, &o);
        CHECK(o.mods[0] == '\0' && !strcmp(o.reloaded, "auto"));
        in.safe = 1;
        p3gate_select(&in, &o);
        CHECK(o.mods[0] == '\0' && o.reloaded[0] == '\0' && o.textures[0] == '\0');
    } else if (!strcmp(scenario, "selection-error")) {
        select_all();
        n = p3gate_begin(1, args);
        p3gate_selection_error("the mods folder is Orpheus's own folder");
        CHECK(p3gate_resolve(elf) == MP_MODE_OFF && p3gate_state() == P3GATE_STATE_REFUSED);
        CHECK(nothing_armed()); /* not the texture pack, not the rules package either */
    } else if (!strcmp(scenario, "receipt")) {
        char *r;
        select_all();
        n = p3gate_begin(1, args);
        CHECK(p3gate_resolve(elf) == MP_MODE_LEGACY && p3gate_armed());
        CHECK(p4gl_texpack_admitted != NULL && p4gl_texpack_admitted() != NULL && strstr(p4gl_texpack_admitted(), "/tex") != NULL);
        p3mod_boot();
        p3gate_after_rules();
        CHECK(p4mods_register() == 0 && p3gate_test_stops() == 0);
        r = slurp("state/admission.txt");
        CHECK(r != NULL && strstr(r, "state armed\n") && strstr(r, "profile proof\n") && strstr(r, "launch plain\n") && strstr(r, "mount committed 1 layers") &&
              strstr(r, "rules active\n") && strstr(r, "textures pending\n") && strstr(r, "disc bound\n"));
        free(r);
        p4gl_texpack_report(0, "the workers cannot start");
        r = slurp("state/admission.txt");
        CHECK(r != NULL && strstr(r, "textures off") != NULL);
        free(r);
    } else if (!strcmp(scenario, "vita-folder") || !strcmp(scenario, "vita-damaged")) {
        char settings[1200], found[P4MODS_PATH_MAX];
        const int cut = !strcmp(scenario, "vita-damaged");
        p3gate_test_vita = 1;
        snprintf(settings, sizeof settings, "%s/ini", base);
        put("ini/orpheus.ini", "x");
        p3gate_vita_folder("", settings, found);
        CHECK(found[0] == '\0'); /* no folder */
        put("ini/Mods/Undub/data/Sound/V100001.AFS", cut ? "AFS" : "not an archive");
        p3gate_vita_folder("", settings, found);
        CHECK(strstr(found, "/ini/Mods/Undub") != NULL); /* another case, one folder too deep */
        p4_os_setenv("P4PC_MODS_DIR", found, 1);
        p3gate_resolve(NULL);
        CHECK(p3gate_state() == P3GATE_STATE_REFUSED && !p3gate_armed()); /* damaged: the disc's own files */
        CHECK(p3gate_loose_voices_notice() == NULL);
    } else if (!strcmp(scenario, "vita-loose")) {
        const char *text;
        p3gate_test_vita = 1;
        env("P4PC_MODS_PROFILE", "", 0);
        env("P4PC_MODS_PROOF", "", 0);
        put("loose/BTL/MODEL/PACK/BC001F/voice.bin", "a piece");
        put("loose/BTL/MODEL/PACK/BC002F/voice.bin", "a piece");
        put_pac("loose/BTL/MODEL/PACK/BC002F.PAC", 2); /* this one is merged */
        env("P4PC_MODS_DIR", "loose", 1);
        CHECK(p3gate_loose_voices_notice() == NULL); /* nothing is armed yet */
        p3gate_resolve(NULL);
        CHECK(p3gate_armed());
        text = p3gate_loose_voices_notice();
        CHECK(text != NULL && strstr(text, "Build the mod with Aemulus") != NULL);
    } else if (!strcmp(scenario, "vita-start")) {
        const int start = argc > 3 ? atoi(argv[3]) : 1;
        p3gate_test_vita = 1;
        env("P4PC_MODS_PROFILE", "", 0);
        env("P4PC_MODS_PROOF", "", 0);
        if (start == 1) {
            put_pac("undub/BTL/MODEL/PACK/BC001F.PAC", 2);
            put_pac("undub/BTL/SND_BENC/A.PAC", 1);
        }
        put("undub/DATA/SOUND/readme.txt", "no archive");
        if (start == 3) put_pac("undub/BTL/SND_BENC/A.PAC", 2);
        env("P4PC_MODS_DIR", "undub", 1);
        p3gate_resolve(NULL);
        CHECK(p3gate_armed() && p3gate_loose_voices_notice() == NULL);
        CHECK(p3gate_test_counts(0) == 0); /* nothing is hashed */
        CHECK(p3gate_test_counts(3) == (start == 1 ? 2 : start == 2 ? 0 : 1));
        CHECK(p3gate_test_counts(1) == (start == 1 ? 0 : start == 2 ? 3 : 2));
        p3gate_after_rules();
        CHECK(p4mods_register() == 0 && p4mods_file_count() == 3 && p3gate_test_stops() == 0);
    } else if (!strcmp(scenario, "boot-nonce")) {
        char state[1200];
        static const char a[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
        snprintf(state, sizeof state, "%s/state", base);
        p3gate_test_nonce("11111111111111111111111111111111");
        CHECK(p3gate_boot_check(state, a) == 0);
        CHECK(p3gate_boot_check(state, a) == 0); /* two unfinished starts */
        p3gate_test_nonce("22222222222222222222222222222222");
        p3gate_boot_done(state, a); /* a completion from another start: the record is not its own */
        p3gate_test_nonce("33333333333333333333333333333333");
        CHECK(p3gate_boot_check(state, a) == 1); /* still two unfinished: refused once */
    } else if (!strcmp(scenario, "cli-files")) {
        static const char *const disc[] = {"DATA/FIELD/F001.BIN", "DATA/FIELD/F002.BIN", "DATA/CAMP/PTYPNL.BIN", "BTL/BATTLE/SKILL.TBL", NULL};
        extern const char *const *p3gate_test_disc_keys;
        int k = argc > 3 ? atoi(argv[3]) : 0, rc;
        char mods[1200], outp[1200], *o, *x;
        char *check_args[] = {"p3pc", "--orpheus-mods", "check", "--mods", mods, NULL};
        char *plan_args[] = {"p3pc", "--orpheus-mods", "plan", "--explain", "--mods", mods, NULL};
        env("P4PC_MODS_PROFILE", "", 0); /* a --mods start is a player's */
        env("P4PC_MODS_PROOF", "", 0);
        env("P4PC_ISO", "", 0);
        if (k == 1) {
            put("nov/TV.TXT", "Hello from my mod!");
        } else {
            put("nov/DATA/FIELD/F001.BIN", "mod field");                 /* replaces */
            put("nov/DATA/CAMP/PTYPNL/a.tmx", "member");                 /* archive members (2, one line) */
            put("nov/DATA/CAMP/PTYPNL/b.tmx", "member");
            put("nov/P3F/DATA/FIELD/F002.BIN", "one too deep");          /* one folder too deep */
            put("nov/TV.TXT", "Hello from my mod!");                     /* not a disc file */
            put("nov/BTL/BATTLE/SKILL.tbp", "a table patch");
        }
        snprintf(mods, sizeof mods, "%s/nov", base);
        snprintf(outp, sizeof outp, "%s/out.txt", base);
        p3gate_test_disc_keys = k == 2 ? NULL : disc;
        fflush(stdout);
        if (freopen(outp, "wb", stdout) == NULL) return 2;
        out_redirected = 1;
        rc = p3gate_cli(argc > 4 && !strcmp(argv[4], "plan") ? 6 : 5, argc > 4 && !strcmp(argv[4], "plan") ? plan_args : check_args);
        fflush(stdout);
        o = slurp("out.txt");
        CHECK(o != NULL);
        if (o == NULL) o = calloc(1, 1);
        fprintf(stderr, "%s", o); /* the text, for the log */
        if (argc > 4 && !strcmp(argv[4], "plan")) {
            CHECK(rc == 0);
            CHECK((x = strstr(o, "Files and the disc")) != NULL);
            if (k == 0) {
                CHECK(strstr(o, "the mods folder: 1 of 6 files replace a game file; not used:") != NULL);
                CHECK(strstr(o, "DATA/CAMP/PTYPNL/ (2 files): edits inside the disc archive DATA/CAMP/PTYPNL.BIN") != NULL);
                CHECK(strstr(o, "P3F/ (1 file): one folder too deep: the disc has DATA/FIELD/F002.BIN") != NULL);
                CHECK(strstr(o, "TV.TXT: not a file of the disc") != NULL);
                CHECK(strstr(o, "BTL/BATTLE/SKILL.tbp: a table patch") != NULL);
                CHECK(strstr(o, "Files added to a folder after this plan are not used") != NULL);
            } else if (k == 2) {
                CHECK(strstr(o, "which files replace a game file is not known: no disc image is set") != NULL);
                CHECK(strstr(o, "BTL/BATTLE/SKILL.tbp: a table patch") != NULL && strstr(o, "TV.TXT") == NULL);
            }
        } else if (k == 0) {
            CHECK(rc == 0 && strncmp(o, "OK mode legacy", 14) == 0);
            CHECK(strstr(o, "files: 1 of 6 replace a game file; 5 are not used: 2 inside folders named like a disc archive") != NULL);
            CHECK(strstr(o, "1 one folder too deep") != NULL && strstr(o, "1 table patches") != NULL && strstr(o, "1 not files of the disc") != NULL);
        } else if (k == 1) {
            CHECK(rc == 3 && strncmp(o, "WARN mode legacy", 16) == 0 && strstr(o, " plan ") && strstr(o, " content "));
            CHECK(strstr(o, "WARN 0 of 1 files replace a game file: the game reads none of them") != NULL);
            CHECK(strstr(o, "1 not files of the disc") != NULL);
        } else {
            CHECK(rc == 0 && strncmp(o, "OK mode legacy", 14) == 0);
            CHECK(strstr(o, "files: 6; not used whatever the disc: 1 table patches") != NULL);
            CHECK(strstr(o, "files: 6; which of them replace a game file is not known: no disc image is set") != NULL);
        }
        free(o);
        CHECK(!exists("state/mods-boot.txt") && !exists("state/launch-plan.txt")); /* the CLI writes nothing */
    } else if (!strcmp(scenario, "cli")) {
        int k = argc > 3 ? atoi(argv[3]) : 0;
        char *cargs[] = {"p3pc", "--orpheus-mods", "check", "--elf", elf, NULL};
        if (k < 0 || k >= PARITY_COUNT) return 2;
        select_package(kParity[k].text);
        env("P4PC_MODS_PROFILE", kParity[k].profile ? kParity[k].profile : "proof", 0);
        fflush(stdout);
        printf("cli %d: rc=%d\n", k, p3gate_cli(5, cargs));
        CHECK(!exists("state/mods-boot.txt") && !exists("state/launch-plan.txt") && !exists("state/admission.txt")); /* the CLI writes nothing */
    } else {
        fprintf(stderr, "unknown scenario %s\n", scenario);
        return 2;
    }
    (void)n;
    fprintf(out_redirected ? stderr : stdout, "modgate_test %s: %s (%d checks, %d failed)\n", scenario, failures ? "FAILED" : "ok", checks, failures);
    return failures ? 1 : 0;
}
