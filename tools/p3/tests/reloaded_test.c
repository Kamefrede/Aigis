/* Reloaded-II's setup read natively (src/platform/files/reloaded.c) and played through the mods layers (mods_folder.c) over the real VFS (vfs.c),
 * with synthetic files only: no disc, no Reloaded-II. Checks finding the settings (a ReloadedII.json, its folder, Reloaded-II's program folder,
 * a Wine prefix with its drive links and $WINEPREFIX for "auto"), Windows paths mapped into the prefix without regard to case, the application
 * (by this program's path, by id, by name; two candidates refused), the enabled mods in Reloaded-II's load order with the mods they require, a
 * missing requirement refusing the whole set, code mods / Aemulus-only parts named, the P3F folder and the Aemulus-package-at-the-top layout,
 * later mods winning, provenance per mod, and mods off = nothing registered. Run by tools/p3/tests/mods_folder.sh (Linux and Wine). */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include "mods_folder.h"
#include "reloaded.h"
#include "vfs.h"
#include "p4pc/os.h"

static int checks, failures;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        checks++;                                                                                 \
        if (!(c)) {                                                                               \
            failures++;                                                                           \
            fprintf(stderr, "reloaded_test: FAIL line %d: %s\n", __LINE__, #c);                   \
        }                                                                                         \
    } while (0)

static char base[1024];

static void put(const char *relative, const char *text)
{
    char path[2048], dir[2048];
    snprintf(path, sizeof path, "%s/%s", base, relative);
    for (char *p = path + strlen(base) + 1; *p; p++) {
        if (*p == '/') {
            snprintf(dir, sizeof dir, "%.*s", (int)(p - path), path);
            p4_os_mkdir(dir);
        }
    }
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        fprintf(stderr, "reloaded_test: cannot write %s\n", path);
        exit(2);
    }
    fputs(text, f);
    fclose(f);
}

/* A path below base as Reloaded-II would write it into its JSON: Windows: the real path; Linux: inside the Wine prefix "pfx" (C: = pfx/drive_c,
 * Z: = /). Backslashes doubled for JSON. `in_c` = the path is below pfx/drive_c. */
static void win_path(const char *relative, int in_c, char *out, size_t cap)
{
    char raw[2048];
    size_t n = 0;
#ifdef _WIN32
    (void)in_c;
    snprintf(raw, sizeof raw, "%s/%s", base, relative);
#else
    if (in_c) snprintf(raw, sizeof raw, "C:\\%s", relative);
    else snprintf(raw, sizeof raw, "Z:%s/%s", base, relative);
#endif
    for (const char *p = raw; *p && n + 3 < cap; p++) {
        if (*p == '/' || *p == '\\') { out[n++] = '\\'; out[n++] = '\\'; }
        else out[n++] = *p;
    }
    out[n] = '\0';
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

static const P4ReloadedMod *mod_at(const P4ReloadedPlan *plan, int i) { return i < plan->count ? &plan->mods[i] : NULL; }

/* A Reloaded-II setup below `root` (relative to base; Linux: root is a Wine prefix "<root>/pfx", the files under its drive_c).
 * The JSON spells the folders in another case than they have on disk (r2\\APPS for R2/Apps), as can happen on Linux. */
static void setup(const char *root, const char *self_rel, int second_orpheus_app, int missing_dep)
{
    char r[512], p[1024], apps[1200], mods[1200], launcher[1200], self[1200], json[4096];
#ifdef _WIN32
    snprintf(r, sizeof r, "%s/drive_c/R2", root);
    snprintf(p, sizeof p, "%s/drive_c/users/me/AppData/Roaming/Reloaded-Mod-Loader-II/ReloadedII.json", root);
    {
        char a[600], m[600], l[600];
        snprintf(a, sizeof a, "%s/drive_c/r2/APPS", root);
        snprintf(m, sizeof m, "%s/drive_c/r2/mods", root);
        snprintf(l, sizeof l, "%s/Reloaded-II.exe", r);
        win_path(a, 0, apps, sizeof apps);
        win_path(m, 0, mods, sizeof mods);
        win_path(l, 0, launcher, sizeof launcher);
        (void)p;
    }
#else
    snprintf(r, sizeof r, "%s/pfx/drive_c/R2", root);
    snprintf(p, sizeof p, "%s/pfx/drive_c/users/me/AppData/Roaming/Reloaded-Mod-Loader-II/ReloadedII.json", root);
    win_path("r2/APPS", 1, apps, sizeof apps);   /* C:\r2\APPS for drive_c/R2/Apps */
    win_path("r2/mods", 1, mods, sizeof mods);
    win_path("R2/Reloaded-II.exe", 1, launcher, sizeof launcher);
    {
        char dd[1200], target[1200];
        snprintf(dd, sizeof dd, "%s/%s/pfx/dosdevices", base, root);
        p4_os_mkdir(dd);
        snprintf(dd, sizeof dd, "%s/%s/pfx/dosdevices/c:", base, root);
        snprintf(target, sizeof target, "../drive_c");
        (void)symlink(target, dd);
        snprintf(dd, sizeof dd, "%s/%s/pfx/dosdevices/z:", base, root);
        (void)symlink("/", dd);
    }
#endif
    win_path(self_rel, 0, self, sizeof self);
    snprintf(json, sizeof json,
             "\xef\xbb\xbf{\n  \"LauncherPath\": \"%s\",\n  \"ApplicationConfigDirectory\": \"%s\",\n  \"ModConfigDirectory\": \"%s\",\n"
             "  \"EnabledPlugins\": [],\n  \"FirstLaunch\": false,\n  \"LoaderSetupTimeout\": 30000,\n  \"NuGetFeeds\": [ { \"Name\": \"x\", \"URL\": \"https://e\\u0078ample/\" } ]\n}\n",
             launcher, apps, mods);
    {
        char rel[1200];
#ifdef _WIN32
        snprintf(rel, sizeof rel, "%s/drive_c/users/me/AppData/Roaming/Reloaded-Mod-Loader-II/ReloadedII.json", root);
#else
        snprintf(rel, sizeof rel, "%s/pfx/drive_c/users/me/AppData/Roaming/Reloaded-Mod-Loader-II/ReloadedII.json", root);
#endif
        put(rel, json);
        snprintf(rel, sizeof rel, "%s/Reloaded-II.exe", r);
        put(rel, "MZ");
        /* the owner's other game, untouched and ignored */
        snprintf(rel, sizeof rel, "%s/Apps/p5r.exe/AppConfig.json", r);
        put(rel, "{\"AppId\":\"p5r.exe\",\"AppName\":\"P5R\",\"AppLocation\":\"C:\\\\Games\\\\P5R\\\\P5R.exe\",\"EnabledMods\":[\"test.text\"]}");
        /* Orpheus, added from its program: AppId = the file name */
        snprintf(json, sizeof json,
                 "{\n  \"AppId\": \"p3pc.exe\",\n  \"AppName\": \"Orpheus\",\n  \"AppLocation\": \"%s\",\n  \"AppArguments\": \"\",\n  \"DontInject\": true,\n"
                 "  \"EnabledMods\": [\n    \"test.text\",\n    \"TEST.CODE\",\n    \"test.ui\",\n    \"test.notinstalled\"\n  ],\n"
                 "  \"SortedMods\": [\"test.text\", \"test.code\", \"test.ui\", \"test.other\"],\n  \"PluginData\": {}\n}\n", self);
        snprintf(rel, sizeof rel, "%s/Apps/p3pc.exe/AppConfig.json", r);
        put(rel, json);
        if (second_orpheus_app) {
            snprintf(rel, sizeof rel, "%s/Apps/p3pc/AppConfig.json", r);
            put(rel, "{\"AppId\":\"p3pc\",\"AppName\":\"Orpheus (Linux)\",\"AppLocation\":\"Z:\\\\nowhere\\\\p3pc\",\"EnabledMods\":[\"test.other\"]}");
        }
        /* the mods */
        snprintf(rel, sizeof rel, "%s/Mods/test.text/ModConfig.json", r);
        put(rel, "{\"ModId\":\"test.text\",\"ModName\":\"Text \\u00e9dit\",\"ModVersion\":\"1.2.0\",\"ModDll\":\"\",\"ModDependencies\":[],"
                 "\"SupportedAppId\":[\"p3pc.exe\"],\"PluginData\":{\"GameBananaDependencies\":{\"Item\":1}},\"IsUniversalMod\":false}");
        snprintf(rel, sizeof rel, "%s/Mods/test.text/P3F/data/field/f001.bin", r);
        put(rel, "text field");
        snprintf(rel, sizeof rel, "%s/Mods/test.text/P3F/BTL/BATTLE/MSG.TBL", r);
        put(rel, "text msg");
        snprintf(rel, sizeof rel, "%s/Mods/test.text/P3F/Package.xml", r); /* the Aemulus package's metadata: not game files, as for Aemulus */
        put(rel, "<Metadata/>");
        snprintf(rel, sizeof rel, "%s/Mods/test.text/P3F/Readme.TXT", r);
        put(rel, "read me");
        snprintf(rel, sizeof rel, "%s/Mods/test.text/P3F/DATA/preview.dds", r);
        put(rel, "dds");
        snprintf(rel, sizeof rel, "%s/Mods/test.code/ModConfig.json", r);
        put(rel, "{\"ModId\":\"test.code\",\"ModName\":\"Code\",\"ModVersion\":\"0.1\",\"ModDll\":\"code.dll\",\"SupportedAppId\":[\"p3pc.exe\"]}");
        snprintf(rel, sizeof rel, "%s/Mods/group/test.ui/ModConfig.json", r);
        snprintf(json, sizeof json, "{\"ModId\":\"test.ui\",\"ModName\":\"UI\",\"ModVersion\":\"2\",\"ModDependencies\":[\"test.base\"%s],"
                 "\"SupportedAppId\":[\"p5r.exe\"]}", missing_dep ? ",\"test.gone\"" : "");
        put(rel, json);
        snprintf(rel, sizeof rel, "%s/Mods/group/test.ui/P3F/DATA/FIELD/F001.BIN", r);
        put(rel, "ui field");
        snprintf(rel, sizeof rel, "%s/Mods/group/test.ui/P3F/tblpatches/SKILL.tbp", r);
        put(rel, "tbp");
        snprintf(rel, sizeof rel, "%s/Mods/group/test.ui/P3F/cheats/fix.pnach", r);
        put(rel, "patch=1");
        snprintf(rel, sizeof rel, "%s/Mods/group/test.ui/P3F/DATA/CAMP/PTYPNL/i_face.spr", r);
        put(rel, "member");
        /* an Aemulus package used as a Reloaded-II mod as it is: Package.xml at its top */
        snprintf(rel, sizeof rel, "%s/Mods/test.base/ModConfig.json", r);
        put(rel, "{\"ModId\":\"test.base\",\"ModName\":\"Base\",\"ModVersion\":\"1\",\"ModDependencies\":[]}");
        snprintf(rel, sizeof rel, "%s/Mods/test.base/Package.xml", r);
        put(rel, "<Metadata/>");
        snprintf(rel, sizeof rel, "%s/Mods/test.base/Preview.png", r);
        put(rel, "png");
        snprintf(rel, sizeof rel, "%s/Mods/test.base/DATA/INIT/ITEMTBL.BIN", r);
        put(rel, "base items");
        snprintf(rel, sizeof rel, "%s/Mods/test.other/ModConfig.json", r);
        put(rel, "{\"ModId\":\"test.other\",\"ModName\":\"Other\",\"ModVersion\":\"1\"}");
        snprintf(rel, sizeof rel, "%s/Mods/test.other/P3F/DATA/FIELD/F001.BIN", r);
        put(rel, "other field");
    }
}

static void path_of(const char *relative, char *out, size_t cap) { snprintf(out, cap, "%s/%s", base, relative); }

int main(void)
{
    static P4ReloadedPlan plan;
    char where[1200], self[1200], buf[256], msg[2048];
    P4VfsOrigin origin;
    int fd;

#ifdef _WIN32
    const char *tmp = getenv("TEMP");
    snprintf(base, sizeof base, "%s/reloaded_test_%lu", tmp ? tmp : ".", (unsigned long)GetCurrentProcessId());
    const char *pfx = "";
#else
    snprintf(base, sizeof base, "/tmp/reloaded_test_%ld", (long)getpid());
    const char *pfx = "/pfx";
#endif
    p4_os_mkdir(base);
    put("orpheus/p3pc.exe", "MZ");
    path_of("orpheus/p3pc.exe", self, sizeof self);
    setup("one", "orpheus/p3pc.exe", 0, 0);
    setup("two", "orpheus/other.exe", 1, 0);
    setup("three", "orpheus/p3pc.exe", 0, 1);

    /* off */
    CHECK(p4reloaded_plan_build(NULL, NULL, self, &plan) == P4RL_OFF);
    CHECK(p4reloaded_plan_build("", NULL, self, &plan) == P4RL_OFF);
    CHECK(p4reloaded_plan_build("0", NULL, self, &plan) == P4RL_OFF);

    /* the settings file itself; the application by this program's path */
    snprintf(where, sizeof where, "%s/one%s/drive_c/users/me/AppData/Roaming/Reloaded-Mod-Loader-II/ReloadedII.json", base, pfx);
    CHECK(p4reloaded_plan_build(where, NULL, self, &plan) == P4RL_READY);
    CHECK(strcmp(plan.app_id, "p3pc.exe") == 0 && plan.enabled == 4);
    /* load order: text, code, then ui's requirement base before ui; test.notinstalled skipped, test.other (not enabled) left out */
    CHECK(plan.count == 4);
    CHECK(mod_at(&plan, 0) && strcmp(mod_at(&plan, 0)->id, "test.text") == 0 && strcmp(mod_at(&plan, 0)->name, "Text \xc3\xa9" "dit") == 0);
    CHECK(mod_at(&plan, 0) && strcmp(mod_at(&plan, 0)->version, "1.2.0") == 0 && !mod_at(&plan, 0)->code && mod_at(&plan, 0)->data[0]);
    CHECK(mod_at(&plan, 1) && strcmp(mod_at(&plan, 1)->id, "test.code") == 0 && mod_at(&plan, 1)->code && mod_at(&plan, 1)->data[0] == '\0');
    CHECK(mod_at(&plan, 2) && strcmp(mod_at(&plan, 2)->id, "test.base") == 0 && mod_at(&plan, 2)->required_only && mod_at(&plan, 2)->package_root);
    CHECK(mod_at(&plan, 3) && strcmp(mod_at(&plan, 3)->id, "test.ui") == 0 && !mod_at(&plan, 3)->required_only && mod_at(&plan, 3)->other_app);
    CHECK(mod_at(&plan, 3) && strstr(mod_at(&plan, 3)->aemulus_only, "tblpatches") != NULL && strstr(mod_at(&plan, 3)->aemulus_only, "cheats") != NULL);
    CHECK(p4reloaded_notice(&plan, msg, sizeof msg) == 2);
    CHECK(strstr(msg, "Code: a Reloaded code mod (DLL)") != NULL && strstr(msg, "UI: ") != NULL && strstr(msg, "Text") == NULL);

    /* its folder, the program folder, the Wine prefix */
    snprintf(where, sizeof where, "%s/one%s/drive_c/users/me/AppData/Roaming/Reloaded-Mod-Loader-II", base, pfx);
    CHECK(p4reloaded_plan_build(where, NULL, self, &plan) == P4RL_READY && plan.count == 4);
    snprintf(where, sizeof where, "%s/one%s/drive_c/R2", base, pfx);
    CHECK(p4reloaded_plan_build(where, NULL, self, &plan) == P4RL_READY && plan.count == 4);
#ifdef _WIN32
    /* "auto" = %APPDATA%\Reloaded-Mod-Loader-II\ReloadedII.json; no Wine prefix on Windows */
    snprintf(where, sizeof where, "%s/one/drive_c/users/me/AppData/Roaming", base);
    p4_os_setenv("APPDATA", where, 1);
    CHECK(p4reloaded_plan_build("auto", NULL, self, &plan) == P4RL_READY && plan.count == 4);
    CHECK(plan.prefix[0] == '\0');
#else
    /* the Wine prefix itself, and "auto" through $WINEPREFIX */
    snprintf(where, sizeof where, "%s/one/pfx", base);
    CHECK(p4reloaded_plan_build(where, NULL, self, &plan) == P4RL_READY && plan.count == 4 && strcmp(plan.prefix, where) == 0);
    p4_os_setenv("WINEPREFIX", where, 1);
    CHECK(p4reloaded_plan_build("auto", NULL, self, &plan) == P4RL_READY && plan.count == 4);
#endif

    /* two Orpheus applications, neither is this program: refused unless one is named */
    snprintf(where, sizeof where, "%s/two%s/drive_c/R2", base, pfx);
    CHECK(p4reloaded_plan_build(where, NULL, self, &plan) == P4RL_REFUSED && strstr(plan.message, "more than one") != NULL);
    CHECK(p4reloaded_plan_build(where, "P3PC", self, &plan) == P4RL_READY && strcmp(plan.app_id, "p3pc") == 0);
    CHECK(plan.count == 1 && strcmp(plan.mods[0].id, "test.other") == 0); /* that application's own list */
    CHECK(p4reloaded_plan_build(where, "nope.exe", self, &plan) == P4RL_REFUSED);

    /* a missing requirement: the whole set is refused, as Reloaded-II refuses to start it */
    snprintf(where, sizeof where, "%s/three%s/drive_c/R2", base, pfx);
    CHECK(p4reloaded_plan_build(where, NULL, self, &plan) == P4RL_REFUSED && plan.count == 0);
    CHECK(strstr(plan.message, "test.ui needs test.gone") != NULL);
    CHECK(p4reloaded_notice(&plan, msg, sizeof msg) == 1 && strstr(msg, "test.gone") != NULL);

    /* nothing there */
    snprintf(where, sizeof where, "%s/orpheus", base);
    CHECK(p4reloaded_plan_build(where, NULL, self, &plan) == P4RL_REFUSED);

    /* mods off: nothing registered */
    p4_os_setenv("P4PC_MODS_DIR", "", 1);
    /* the run: Reloaded-II's mods as layers (this test program is not the application's AppLocation: found as the one p3pc.exe) */
    snprintf(where, sizeof where, "%s/one%s/drive_c/R2", base, pfx);
    p4_os_setenv("P4PC_RELOADED", where, 1);
    CHECK(p4mods_register() == 0);
    CHECK(p4mods_layer_count() == 3);  /* text, base, ui: code has no game files */
    CHECK(p4mods_file_count() == 5);   /* text 2, base 1 (Package.xml / Preview.png / ModConfig.json left out), ui 2 (the .tbp and .pnach left out) */
    CHECK(vfs_mount(NULL, NULL) == 0);
    p4mods_report();
    CHECK(read_all("cdrom0:\\DATA\\FIELD\\F001.BIN;1", buf, sizeof buf) > 0 && strcmp(buf, "ui field") == 0); /* the later mod wins */
    CHECK(read_all("btl/battle/msg.tbl", buf, sizeof buf) > 0 && strcmp(buf, "text msg") == 0);
    CHECK(read_all("DATA/INIT/ITEMTBL.BIN", buf, sizeof buf) > 0 && strcmp(buf, "base items") == 0);
    CHECK(vfs_open("PACKAGE.XML", 0) < 0 && vfs_open("PREVIEW.PNG", 0) < 0 && vfs_open("MODCONFIG.JSON", 0) < 0);
    CHECK(vfs_open("README.TXT", 0) < 0 && vfs_open("DATA/PREVIEW.DDS", 0) < 0);
    CHECK(vfs_open("TBLPATCHES/SKILL.TBP", 0) < 0 && vfs_open("CHEATS/FIX.PNACH", 0) < 0);
    fd = vfs_open("DATA/FIELD/F001.BIN", 0);
    CHECK(fd >= 0 && vfs_origin(fd, &origin) == 0 && origin.kind == P4_VFS_MOD && strcmp(origin.provider, "reloaded:test.ui") == 0);
    if (fd >= 0) vfs_close(fd);
    fd = vfs_open("DATA/INIT/ITEMTBL.BIN", 0);
    CHECK(fd >= 0 && vfs_origin(fd, &origin) == 0 && strcmp(origin.provider, "reloaded:test.base") == 0);
    if (fd >= 0) vfs_close(fd);

    printf("reloaded_test: %s (%d checks, %d failed)\n", failures ? "FAILED" : "ok", checks, failures);
    return failures ? 1 : 0;
}
