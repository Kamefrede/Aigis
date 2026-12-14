/* See reloaded.h, docs/MODS.md (players) and docs/p3/MODS-FILES.md (the contract).
 *
 * The files read are Reloaded-II's own (its on-disk format, read for interoperability; no Reloaded-II code is used): ReloadedII.json (the
 * launcher's settings: where its Apps and Mods folders are, LauncherPath), Apps/<AppId>/AppConfig.json (AppId, AppLocation, EnabledMods in the
 * order of the launcher's list) and Mods/.../ModConfig.json (ModId, ModName, ModVersion, the DLL fields, ModDependencies, SupportedAppId).
 * All are JSON as System.Text.Json writes them (property names case-sensitive, strings escaped, no comments). A small strict reader below. */
#define _POSIX_C_SOURCE 200809L

#include "reloaded.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/hostpath.h"
#include "p4pc/os.h"

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include <unistd.h>
#endif

#define RL_JSON_MAX (1 << 20) /* a config file larger than this is not Reloaded-II's */
#define RL_JSON_DEPTH 32
#define RL_SCAN_DEPTH 8       /* Mods/<group>/.../<mod>/ModConfig.json */
#define RL_ALL_MODS_MAX 4096
#define RL_APPS_MAX 512
#define RL_PATH (P4MODS_PATH_MAX)

/* ---- a small strict JSON reader ------------------------------------------------------------------------------------------------- */

enum { J_NULL, J_FALSE, J_TRUE, J_NUMBER, J_STRING, J_ARRAY, J_OBJECT };
typedef struct JNode {
    int type;
    char *key;   /* member name inside an object */
    char *text;  /* J_STRING: UTF-8 */
    struct JNode *child, *next;
} JNode;

typedef struct {
    const char *p, *end;
    int failed;
} JParser;

static void json_free(JNode *n)
{
    while (n != NULL) {
        JNode *next = n->next;
        json_free(n->child);
        free(n->key);
        free(n->text);
        free(n);
        n = next;
    }
}

static void skip_ws(JParser *j)
{
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')) j->p++;
}

static int hex4(const char *p, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return -1;
    }
    *out = v;
    return 0;
}

static char *parse_string(JParser *j)
{
    size_t cap = 64, n = 0;
    char *s;

    if (j->p >= j->end || *j->p != '"') { j->failed = 1; return NULL; }
    j->p++;
    s = malloc(cap);
    if (s == NULL) { j->failed = 1; return NULL; }
    for (;;) {
        unsigned c;
        if (j->p >= j->end) goto bad;
        if (n + 8 >= cap) {
            char *grown = realloc(s, cap * 2);
            if (grown == NULL) goto bad;
            s = grown;
            cap *= 2;
        }
        c = (unsigned char)*j->p++;
        if (c == '"') break;
        if (c < 0x20) goto bad;
        if (c != '\\') { s[n++] = (char)c; continue; }
        if (j->p >= j->end) goto bad;
        c = (unsigned char)*j->p++;
        switch (c) {
        case '"': case '\\': case '/': s[n++] = (char)c; break;
        case 'b': s[n++] = '\b'; break;
        case 'f': s[n++] = '\f'; break;
        case 'n': s[n++] = '\n'; break;
        case 'r': s[n++] = '\r'; break;
        case 't': s[n++] = '\t'; break;
        case 'u': {
            unsigned u, lo;
            if (j->end - j->p < 4 || hex4(j->p, &u) != 0) goto bad;
            j->p += 4;
            if (u >= 0xd800 && u <= 0xdbff) { /* a surrogate pair: \uD83D\uDE00 */
                if (j->end - j->p < 6 || j->p[0] != '\\' || j->p[1] != 'u' || hex4(j->p + 2, &lo) != 0 || lo < 0xdc00 || lo > 0xdfff) goto bad;
                j->p += 6;
                u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
            } else if (u >= 0xdc00 && u <= 0xdfff) {
                goto bad;
            }
            if (u == 0) goto bad; /* a NUL inside a name or path: refuse the file */
            if (u < 0x80) s[n++] = (char)u;
            else if (u < 0x800) { s[n++] = (char)(0xc0 | u >> 6); s[n++] = (char)(0x80 | (u & 0x3f)); }
            else if (u < 0x10000) { s[n++] = (char)(0xe0 | u >> 12); s[n++] = (char)(0x80 | (u >> 6 & 0x3f)); s[n++] = (char)(0x80 | (u & 0x3f)); }
            else { s[n++] = (char)(0xf0 | u >> 18); s[n++] = (char)(0x80 | (u >> 12 & 0x3f)); s[n++] = (char)(0x80 | (u >> 6 & 0x3f)); s[n++] = (char)(0x80 | (u & 0x3f)); }
            break;
        }
        default: goto bad;
        }
    }
    s[n] = '\0';
    return s;
bad:
    free(s);
    j->failed = 1;
    return NULL;
}

static JNode *parse_value(JParser *j, int depth);

static JNode *new_node(JParser *j, int type)
{
    JNode *n = calloc(1, sizeof *n);
    if (n == NULL) j->failed = 1;
    else n->type = type;
    return n;
}

static int literal(JParser *j, const char *word)
{
    size_t n = strlen(word);
    if ((size_t)(j->end - j->p) < n || memcmp(j->p, word, n) != 0) return 0;
    j->p += n;
    return 1;
}

static JNode *parse_value(JParser *j, int depth)
{
    JNode *n = NULL, **tail;

    skip_ws(j);
    if (j->failed || j->p >= j->end || depth > RL_JSON_DEPTH) { j->failed = 1; return NULL; }
    switch (*j->p) {
    case '{':
    case '[': {
        const int object = *j->p == '{';
        const char close = object ? '}' : ']';
        n = new_node(j, object ? J_OBJECT : J_ARRAY);
        if (n == NULL) return NULL;
        j->p++;
        tail = &n->child;
        skip_ws(j);
        if (j->p < j->end && *j->p == close) { j->p++; return n; }
        for (;;) {
            char *key = NULL;
            JNode *item;
            skip_ws(j);
            if (object) {
                key = parse_string(j);
                skip_ws(j);
                if (j->failed || j->p >= j->end || *j->p != ':') { free(key); j->failed = 1; break; }
                j->p++;
            }
            item = parse_value(j, depth + 1);
            if (item == NULL) { free(key); j->failed = 1; break; }
            item->key = key;
            *tail = item;
            tail = &item->next;
            skip_ws(j);
            if (j->p < j->end && *j->p == ',') { j->p++; continue; }
            if (j->p < j->end && *j->p == close) { j->p++; break; }
            j->failed = 1;
            break;
        }
        break;
    }
    case '"':
        n = new_node(j, J_STRING);
        if (n != NULL) n->text = parse_string(j);
        break;
    case 't': if (literal(j, "true")) n = new_node(j, J_TRUE); else j->failed = 1; break;
    case 'f': if (literal(j, "false")) n = new_node(j, J_FALSE); else j->failed = 1; break;
    case 'n': if (literal(j, "null")) n = new_node(j, J_NULL); else j->failed = 1; break;
    default:
        if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9')) {
            while (j->p < j->end && strchr("+-0123456789.eE", *j->p) != NULL) j->p++;
            n = new_node(j, J_NUMBER);
        } else {
            j->failed = 1;
        }
    }
    if (j->failed) {
        json_free(n);
        return NULL;
    }
    return n;
}

static char *read_file(const char *path, size_t limit, size_t *size)
{
    FILE *f = p4_host_fopen(path, "rb");
    char *text;
    size_t got;

    if (f == NULL) return NULL;
    text = malloc(limit + 1);
    if (text == NULL) { fclose(f); return NULL; }
    got = fread(text, 1, limit + 1, f);
    fclose(f);
    if (got > limit) { free(text); return NULL; }
    text[got] = '\0';
    if (size) *size = got;
    return text;
}

/* The document of a JSON file (a top-level object), or NULL. */
static JNode *json_load(const char *path)
{
    size_t size = 0;
    char *text = read_file(path, RL_JSON_MAX, &size);
    JParser j;
    JNode *root;

    if (text == NULL) return NULL;
    j.p = text;
    j.end = text + size;
    j.failed = 0;
    if (size >= 3 && memcmp(text, "\xef\xbb\xbf", 3) == 0) j.p += 3; /* a byte order mark */
    root = parse_value(&j, 0);
    skip_ws(&j);
    if (root != NULL && (j.failed || j.p != j.end || root->type != J_OBJECT)) {
        json_free(root);
        root = NULL;
    }
    free(text);
    return root;
}

static const JNode *json_get(const JNode *object, const char *key)
{
    if (object == NULL || object->type != J_OBJECT) return NULL;
    for (const JNode *n = object->child; n != NULL; n = n->next)
        if (n->key != NULL && strcmp(n->key, key) == 0) return n;
    return NULL;
}

static const char *json_str(const JNode *object, const char *key)
{
    const JNode *n = json_get(object, key);
    return n != NULL && n->type == J_STRING ? n->text : NULL;
}

static int json_true(const JNode *object, const char *key)
{
    const JNode *n = json_get(object, key);
    return n != NULL && n->type == J_TRUE;
}

/* ---- paths ----------------------------------------------------------------------------------------------------------------------- */

static char upper_ascii(char c) { return (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c); }

static int ascii_casecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = (unsigned char)upper_ascii(*a), y = (unsigned char)upper_ascii(*b);
        if (x != y || x == 0) return x - y;
    }
}

static int ends_with_ci(const char *name, const char *suffix)
{
    size_t n = strlen(name), s = strlen(suffix);
    return n >= s && ascii_casecmp(name + n - s, suffix) == 0;
}

static void copy_text(char *out, size_t cap, const char *text)
{
    snprintf(out, cap, "%s", text != NULL ? text : "");
}

static int join(char *out, size_t cap, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    const char *sep = n > 0 && (dir[n - 1] == '/' || dir[n - 1] == '\\') ? "" : "/";
    return snprintf(out, cap, "%s%s%s", dir, sep, name) < (int)cap ? 0 : -1;
}

static void parent_of(const char *path, char *out, size_t cap)
{
    const char *slash = strrchr(path, '/'), *back = strrchr(path, '\\');
    if (back != NULL && (slash == NULL || back > slash)) slash = back;
    if (slash == NULL) { copy_text(out, cap, "."); return; }
    snprintf(out, cap, "%.*s", (int)(slash - path), path);
    if (out[0] == '\0') copy_text(out, cap, "/");
}

static int is_dir(const char *path) { return p4_os_is_dir_nofollow(path); }

static int is_file(const char *path)
{
    P4HostStat st;
    return p4_host_stat(path, &st) == 0 && st.is_file;
}

typedef struct {
    const char *want;
    char found[260];
    int dirs_only;
    char (*names)[260];
    int count, capacity, failed;
} NameList;

static void collect(const char *name, void *user)
{
    NameList *l = user;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || strlen(name) >= 260) return;
    if (l->want != NULL) {
        if (l->found[0] == '\0' && ascii_casecmp(name, l->want) == 0) copy_text(l->found, sizeof l->found, name);
        return;
    }
    if (l->count == l->capacity) {
        int capacity = l->capacity ? l->capacity * 2 : 32;
        char (*grown)[260] = realloc(l->names, (size_t)capacity * sizeof *grown);
        if (grown == NULL) { l->failed = 1; return; }
        l->names = grown;
        l->capacity = capacity;
    }
    copy_text(l->names[l->count++], 260, name);
}

static int compare_names(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

/* The entries of a folder, sorted (byte order): a fixed order whatever the file system's. 0 or -1. */
static int list_sorted(const char *dir, NameList *l)
{
    memset(l, 0, sizeof *l);
    if (p4_os_list_dir(dir, collect, l) != 0 || l->failed) {
        free(l->names);
        l->names = NULL;
        return -1;
    }
    if (l->count > 1) qsort(l->names, (size_t)l->count, sizeof *l->names, compare_names);
    return 0;
}

/* `dir`/`name` with the name's case as it is on disk (the exact name first): 0 found, -1 not. */
static int child_ci(const char *dir, const char *name, char *out, size_t cap)
{
    NameList l;
    if (join(out, cap, dir, name) == 0 && (is_dir(out) || is_file(out))) return 0;
    memset(&l, 0, sizeof l);
    l.want = name;
    if (p4_os_list_dir(dir, collect, &l) != 0 || l.found[0] == '\0') return -1;
    return join(out, cap, dir, l.found);
}

#ifndef _WIN32
/* A path made of '/'-separated components below `base`, each matched without regard to case when the exact one is missing (a Windows path
 * written by Reloaded-II may differ in case from the folder on a Linux file system). 0 when it exists, -1 otherwise. */
static int resolve_ci(const char *base, const char *rest, char *out, size_t cap)
{
    char work[RL_PATH], part[260];
    const char *p = rest;

    copy_text(work, sizeof work, base);
    while (*p != '\0') {
        size_t n = 0;
        while (*p == '/' || *p == '\\') p++;
        if (*p == '\0') break;
        while (*p != '\0' && *p != '/' && *p != '\\' && n + 1 < sizeof part) part[n++] = *p++;
        part[n] = '\0';
        if (strcmp(part, ".") == 0) continue;
        if (strcmp(part, "..") == 0) {
            char up[RL_PATH];
            parent_of(work, up, sizeof up);
            copy_text(work, sizeof work, up);
            continue;
        }
        if (child_ci(work, part, out, cap) != 0) return -1;
        copy_text(work, sizeof work, out);
    }
    copy_text(out, cap, work);
    return 0;
}
#endif

/* A path as Reloaded-II wrote it (a Windows path) -> a host path. `relative_to` is the folder a relative path is relative to.
 * Linux: X:\a\b is <prefix>/dosdevices/x:/a/b (Wine's drive links), else c: = <prefix>/drive_c and z: = /. 0, or -1 when it cannot be mapped
 * or does not exist. */
static int host_path(const P4ReloadedPlan *plan, const char *win, const char *relative_to, char *out, size_t cap)
{
    if (win == NULL || win[0] == '\0') return -1;
#ifdef _WIN32
    (void)plan;
    if ((win[0] != '\0' && win[1] == ':') || win[0] == '\\' || win[0] == '/') copy_text(out, cap, win);
    else if (relative_to == NULL || join(out, cap, relative_to, win) != 0) return -1;
    return is_dir(out) || is_file(out) ? 0 : -1;
#else
    char base[RL_PATH], link[RL_PATH];
    const char *rest;

    if (((win[0] | 0x20) >= 'a' && (win[0] | 0x20) <= 'z') && win[1] == ':') {
        const char letter = (char)(win[0] | 0x20);
        if (plan->prefix[0] == '\0') return -1;
        snprintf(link, sizeof link, "%s/dosdevices/%c:", plan->prefix, letter);
        if (p4_os_resolved_path(link, base, sizeof base) != 0) {
            if (letter == 'c') snprintf(base, sizeof base, "%s/drive_c", plan->prefix);
            else if (letter == 'z') copy_text(base, sizeof base, "/");
            else return -1;
        }
        rest = win + 2;
    } else if (win[0] == '/') {
        copy_text(base, sizeof base, "/"); /* already a host path */
        rest = win;
    } else if (win[0] == '\\') {
        return -1; /* \\server\share or a drive-relative path: nothing on Linux */
    } else {
        if (relative_to == NULL) return -1;
        copy_text(base, sizeof base, relative_to);
        rest = win;
    }
    return resolve_ci(base, rest, out, cap);
#endif
}

static int same_file(const char *a, const char *b)
{
    char x[RL_PATH], y[RL_PATH];
    if (p4_os_resolved_path(a, x, sizeof x) != 0) copy_text(x, sizeof x, a);
    if (p4_os_resolved_path(b, y, sizeof y) != 0) copy_text(y, sizeof y, b);
    for (char *p = x; *p; p++) if (*p == '\\') *p = '/';
    for (char *p = y; *p; p++) if (*p == '\\') *p = '/';
#ifdef _WIN32
    return ascii_casecmp(x, y) == 0;
#else
    return strcmp(x, y) == 0;
#endif
}

/* ---- where the setup is ---------------------------------------------------------------------------------------------------------- */

static int config_in_prefix(const char *prefix, char *out, size_t cap)
{
    char users[RL_PATH], user[RL_PATH], roaming[RL_PATH], path[RL_PATH];
    NameList l;
    int found = -1;

    if (join(users, sizeof users, prefix, "drive_c/users") != 0 || list_sorted(users, &l) != 0) return -1;
    for (int i = 0; i < l.count && found != 0; i++) {
        static const char *const roamings[] = {"AppData/Roaming", "Application Data"};
        if (join(user, sizeof user, users, l.names[i]) != 0 || !is_dir(user)) continue;
        for (size_t k = 0; k < 2 && found != 0; k++) {
            if (join(roaming, sizeof roaming, user, roamings[k]) == 0 && join(path, sizeof path, roaming, "Reloaded-Mod-Loader-II/ReloadedII.json") == 0 &&
                is_file(path)) {
                copy_text(out, cap, path);
                found = 0;
            }
        }
    }
    free(l.names);
    return found;
}

/* The Wine prefix a host path lies in ("" when none): the part before /drive_c/. */
static void prefix_of(const char *path, char *out, size_t cap)
{
    const char *at = strstr(path, "/drive_c/");
    out[0] = '\0';
    if (at != NULL) snprintf(out, cap, "%.*s", (int)(at - path), path);
}

#ifndef _WIN32
/* The Proton prefixes of every Steam library folder we know of: <steam>/steamapps/compatdata/<id>/pfx. */
static int scan_proton(const char *steam, char *out, size_t cap, char *prefix, size_t prefix_cap)
{
    char compat[RL_PATH], pfx[RL_PATH];
    NameList l;
    int found = -1;

    if (join(compat, sizeof compat, steam, "steamapps/compatdata") != 0 || list_sorted(compat, &l) != 0) return -1;
    for (int i = 0; i < l.count && found != 0; i++) {
        if (snprintf(pfx, sizeof pfx, "%s/%s/pfx", compat, l.names[i]) >= (int)sizeof pfx) continue;
        if (config_in_prefix(pfx, out, cap) == 0) {
            copy_text(prefix, prefix_cap, pfx);
            found = 0;
        }
    }
    free(l.names);
    return found;
}
#endif

/* Finds ReloadedII.json from `where`. 0 found (plan->config, plan->prefix set), -1 not (plan->message says why). */
static int locate(const char *where, P4ReloadedPlan *plan)
{
    char path[RL_PATH];

    plan->config[0] = plan->prefix[0] = '\0';
    if (strcmp(where, "auto") == 0 || strcmp(where, "1") == 0 || strcmp(where, "yes") == 0 || strcmp(where, "on") == 0) {
#ifdef _WIN32
        const char *appdata = p4_host_getenv("APPDATA");
        if (appdata != NULL && join(path, sizeof path, appdata, "Reloaded-Mod-Loader-II\\ReloadedII.json") == 0 && is_file(path)) {
            copy_text(plan->config, sizeof plan->config, path);
            return 0;
        }
        snprintf(plan->message, sizeof plan->message, "Reloaded-II's settings were not found (%%APPDATA%%\\Reloaded-Mod-Loader-II\\ReloadedII.json). "
                 "Start Reloaded-II once, or set the folder of Reloaded-II under [mods] reloaded in Orpheus's settings.");
        return -1;
#else
        const char *home = p4_host_getenv("HOME"), *wineprefix = p4_host_getenv("WINEPREFIX");
        char prefix[RL_PATH];
        if (wineprefix != NULL && wineprefix[0] != '\0' && config_in_prefix(wineprefix, plan->config, sizeof plan->config) == 0) {
            copy_text(plan->prefix, sizeof plan->prefix, wineprefix);
            return 0;
        }
        if (home != NULL) {
            static const char *const steams[] = {".steam/steam", ".local/share/Steam", ".var/app/com.valvesoftware.Steam/.local/share/Steam"};
            if (join(prefix, sizeof prefix, home, ".wine") == 0 && config_in_prefix(prefix, plan->config, sizeof plan->config) == 0) {
                copy_text(plan->prefix, sizeof plan->prefix, prefix);
                return 0;
            }
            for (size_t i = 0; i < sizeof steams / sizeof steams[0]; i++) {
                char steam[RL_PATH];
                if (join(steam, sizeof steam, home, steams[i]) == 0 && scan_proton(steam, plan->config, sizeof plan->config, plan->prefix, sizeof plan->prefix) == 0)
                    return 0;
            }
        }
        snprintf(plan->message, sizeof plan->message, "Reloaded-II's settings were not found in $WINEPREFIX, ~/.wine or Steam's Proton prefixes. "
                 "Set the Wine prefix (or the folder) Reloaded-II is installed in under [mods] reloaded in Orpheus's settings.");
        return -1;
#endif
    }
    if (is_file(where)) {
        copy_text(plan->config, sizeof plan->config, where);
    } else if (is_dir(where)) {
        char exe[RL_PATH];
        if (join(path, sizeof path, where, "ReloadedII.json") == 0 && is_file(path)) {
            copy_text(plan->config, sizeof plan->config, path);
        } else if (join(path, sizeof path, where, "drive_c") == 0 && is_dir(path)) {
            if (config_in_prefix(where, plan->config, sizeof plan->config) != 0) {
                snprintf(plan->message, sizeof plan->message, "The Wine prefix %s has no Reloaded-II settings (drive_c/users/<you>/AppData/Roaming/"
                         "Reloaded-Mod-Loader-II/ReloadedII.json): start Reloaded-II in it once.", where);
                return -1;
            }
            copy_text(plan->prefix, sizeof plan->prefix, where);
        } else if (child_ci(where, "Reloaded-II.exe", exe, sizeof exe) == 0) {
            /* Reloaded-II's program folder: its Apps and Mods are beside it (portable mode, or the defaults) */
            copy_text(plan->config, sizeof plan->config, exe);
        } else {
            snprintf(plan->message, sizeof plan->message, "%s holds neither Reloaded-II's settings (ReloadedII.json), nor Reloaded-II.exe, nor a Wine prefix.", where);
            return -1;
        }
    } else {
        snprintf(plan->message, sizeof plan->message, "The Reloaded-II location %s does not exist.", where);
        return -1;
    }
    if (plan->prefix[0] == '\0') {
        char resolved[RL_PATH];
        if (p4_os_resolved_path(plan->config, resolved, sizeof resolved) != 0) copy_text(resolved, sizeof resolved, plan->config);
        prefix_of(resolved, plan->prefix, sizeof plan->prefix);
    }
    return 0;
}

/* The Apps and Mods folders: ReloadedII.json's ApplicationConfigDirectory / ModConfigDirectory, or <launcher>/Apps and /Mods in portable mode
 * (portable.txt beside Reloaded-II.exe) or when they are missing. */
static int folders(P4ReloadedPlan *plan)
{
    char launcher_dir[RL_PATH], probe[RL_PATH];
    const char *apps = NULL, *mods = NULL, *launcher = NULL;
    JNode *settings = NULL;
    int portable = 0, have_launcher = 0;

    if (ends_with_ci(plan->config, ".exe")) { /* a program folder named directly */
        parent_of(plan->config, launcher_dir, sizeof launcher_dir);
        have_launcher = 1;
        portable = 1;
    } else {
        settings = json_load(plan->config);
        if (settings == NULL) {
            snprintf(plan->message, sizeof plan->message, "Reloaded-II's settings file %s could not be read (not Reloaded-II's JSON).", plan->config);
            return -1;
        }
        apps = json_str(settings, "ApplicationConfigDirectory");
        mods = json_str(settings, "ModConfigDirectory");
        launcher = json_str(settings, "LauncherPath");
        if (launcher != NULL && launcher[0] != '\0' && host_path(plan, launcher, NULL, probe, sizeof probe) == 0) {
            parent_of(probe, launcher_dir, sizeof launcher_dir);
            have_launcher = 1;
            portable = child_ci(launcher_dir, "portable.txt", probe, sizeof probe) == 0;
        }
    }
    if (!portable && apps != NULL && host_path(plan, apps, NULL, plan->apps, sizeof plan->apps) == 0 && is_dir(plan->apps) &&
        mods != NULL && host_path(plan, mods, NULL, plan->mods_dir, sizeof plan->mods_dir) == 0 && is_dir(plan->mods_dir)) {
        json_free(settings);
        return 0;
    }
    json_free(settings);
    if (have_launcher && child_ci(launcher_dir, "Apps", plan->apps, sizeof plan->apps) == 0 && child_ci(launcher_dir, "Mods", plan->mods_dir, sizeof plan->mods_dir) == 0)
        return 0;
    snprintf(plan->message, sizeof plan->message, "Reloaded-II's Apps and Mods folders (named in %s) were not found. Start Reloaded-II once so that it "
             "repairs its settings.", plan->config);
    return -1;
}

/* ---- applications and mods ------------------------------------------------------------------------------------------------------- */

typedef struct {
    char path[RL_PATH]; /* ModConfig.json */
    JNode *json;
    const char *id;
    int state;          /* 0 unvisited, 1 visiting, 2 done (the sort) */
    int wanted;         /* in the load set */
} AnyMod;

typedef struct {
    AnyMod *mods;
    int count, capacity, truncated;
} ModTable;

/* Reloaded-II's search: ModConfig.json at depth >= 2 below Mods (Mods/<x>/ModConfig.json), not below a folder that has one. */
static void scan_mods(const char *dir, int depth, ModTable *t)
{
    NameList l;
    char path[RL_PATH];

    if (depth > RL_SCAN_DEPTH || t->truncated) return;
    if (depth >= 1 && child_ci(dir, "ModConfig.json", path, sizeof path) == 0 && is_file(path)) {
        JNode *json = json_load(path);
        const char *id = json_str(json, "ModId");
        if (json == NULL || id == NULL || id[0] == '\0') { json_free(json); return; }
        if (t->count == t->capacity) {
            int capacity = t->capacity ? t->capacity * 2 : 64;
            AnyMod *grown;
            if (t->count >= RL_ALL_MODS_MAX || (grown = realloc(t->mods, (size_t)capacity * sizeof *grown)) == NULL) { json_free(json); t->truncated = 1; return; }
            t->mods = grown;
            t->capacity = capacity;
        }
        memset(&t->mods[t->count], 0, sizeof t->mods[0]);
        copy_text(t->mods[t->count].path, RL_PATH, path);
        t->mods[t->count].json = json;
        t->mods[t->count].id = id;
        t->count++;
        return;
    }
    if (list_sorted(dir, &l) != 0) return;
    for (int i = 0; i < l.count; i++) {
        if (join(path, sizeof path, dir, l.names[i]) == 0 && is_dir(path)) scan_mods(path, depth + 1, t);
    }
    free(l.names);
}

static AnyMod *find_mod(ModTable *t, const char *id)
{
    for (int i = 0; i < t->count; i++)
        if (ascii_casecmp(t->mods[i].id, id) == 0) return &t->mods[i]; /* Reloaded-II matches ids without regard to case */
    return NULL;
}

/* The application: AppLocation = this program, else the AppId asked for, else the one p3pc.exe / p3pc. 0 found (*app owned by caller), -1. */
static int find_app(P4ReloadedPlan *plan, const char *want_id, const char *self_exe, JNode **app, char *app_dir, size_t cap)
{
    NameList l;
    char dir[RL_PATH], path[RL_PATH], location[RL_PATH];
    JNode *by_name = NULL, *by_id = NULL, *by_self = NULL;
    char name_dir[RL_PATH] = "", id_dir[RL_PATH] = "", self_dir[RL_PATH] = "", names[512] = "";
    int named = 0, apps = 0;

    if (list_sorted(plan->apps, &l) != 0) {
        snprintf(plan->message, sizeof plan->message, "Reloaded-II's Apps folder %s cannot be read.", plan->apps);
        return -1;
    }
    for (int i = -1; i < l.count && apps < RL_APPS_MAX; i++) {
        JNode *json;
        const char *id, *where;
        if (i < 0) copy_text(dir, sizeof dir, plan->apps); /* Apps/AppConfig.json counts too (depth 1) */
        else if (join(dir, sizeof dir, plan->apps, l.names[i]) != 0 || !is_dir(dir)) continue;
        if (child_ci(dir, "AppConfig.json", path, sizeof path) != 0 || (json = json_load(path)) == NULL) continue;
        apps++;
        id = json_str(json, "AppId");
        where = json_str(json, "AppLocation");
        if (id == NULL) { json_free(json); continue; }
        if (by_self == NULL && self_exe != NULL && self_exe[0] != '\0' && where != NULL && host_path(plan, where, dir, location, sizeof location) == 0 &&
            same_file(location, self_exe)) {
            by_self = json;
            copy_text(self_dir, sizeof self_dir, dir);
            continue;
        }
        if (by_id == NULL && want_id != NULL && want_id[0] != '\0' && ascii_casecmp(id, want_id) == 0) {
            by_id = json;
            copy_text(id_dir, sizeof id_dir, dir);
            continue;
        }
        if (ascii_casecmp(id, "p3pc.exe") == 0 || ascii_casecmp(id, "p3pc") == 0) {
            size_t used = strlen(names);
            snprintf(names + used, sizeof names - used, "%s%s", named ? ", " : "", id);
            named++;
            if (by_name == NULL) {
                by_name = json;
                copy_text(name_dir, sizeof name_dir, dir);
                continue;
            }
        }
        json_free(json);
    }
    free(l.names);
    if (by_self != NULL || by_id != NULL || (by_name != NULL && named == 1)) {
        *app = by_self != NULL ? by_self : by_id != NULL ? by_id : by_name;
        copy_text(app_dir, cap, by_self != NULL ? self_dir : by_id != NULL ? id_dir : name_dir);
        if (*app != by_self) json_free(by_self);
        if (*app != by_id) json_free(by_id);
        if (*app != by_name) json_free(by_name);
        return 0;
    }
    json_free(by_self);
    json_free(by_id);
    json_free(by_name);
    if (want_id != NULL && want_id[0] != '\0')
        snprintf(plan->message, sizeof plan->message, "Reloaded-II has no application with the id %s (set under [mods] reloaded_app).", want_id);
    else if (named > 1)
        snprintf(plan->message, sizeof plan->message, "Reloaded-II has more than one Orpheus application (%s): name the one to use under [mods] reloaded_app "
                 "in Orpheus's settings.", names);
    else
        snprintf(plan->message, sizeof plan->message, "Orpheus is not set up in Reloaded-II yet. In Reloaded-II, add an application and pick Orpheus's "
                 "p3pc.exe (Linux: the p3pc program), then enable the mods for it.");
    return -1;
}

/* Reloaded-II's loader order: the enabled mods in the list's order, then the mods they require, each placed after what it requires (a depth-first
 * walk over ModDependencies in that order; a loop is cut where it closes, as Reloaded-II does). */
static void sort_visit(ModTable *t, AnyMod *m, AnyMod **out, int *n, int cap)
{
    const JNode *deps;
    if (m->state != 0) return;
    m->state = 1;
    deps = json_get(m->json, "ModDependencies");
    if (deps != NULL && deps->type == J_ARRAY)
        for (const JNode *d = deps->child; d != NULL; d = d->next)
            if (d->type == J_STRING) {
                AnyMod *dep = find_mod(t, d->text);
                if (dep != NULL && dep->wanted) sort_visit(t, dep, out, n, cap);
            }
    m->state = 2;
    if (*n < cap) out[(*n)++] = m;
}

/* Marks what `m` requires (transitively) as wanted, appending newly wanted mods to order[]. A missing one is named in missing (returns -1). */
static int want_deps(ModTable *t, AnyMod *m, AnyMod **order, int *n, int cap, char *missing, size_t missing_cap)
{
    const JNode *deps = json_get(m->json, "ModDependencies");
    int rc = 0;
    if (deps == NULL || deps->type != J_ARRAY) return 0;
    for (const JNode *d = deps->child; d != NULL; d = d->next) {
        AnyMod *dep;
        if (d->type != J_STRING) continue;
        dep = find_mod(t, d->text);
        if (dep == NULL) {
            size_t used = strlen(missing);
            snprintf(missing + used, missing_cap - used, "%s- %s needs %s, which is not installed in Reloaded-II", used ? "\n" : "", m->id, d->text);
            rc = -1;
            continue;
        }
        if (dep->wanted) continue;
        dep->wanted = 1;
        if (*n < cap) order[(*n)++] = dep;
        if (want_deps(t, dep, order, n, cap, missing, missing_cap) != 0) rc = -1;
    }
    return rc;
}

/* What in a mod's game files only Aemulus's Build or PCSX2 can use. */
typedef struct {
    char found[200];
} AemScan;

static void note(AemScan *s, const char *what)
{
    size_t used = strlen(s->found);
    if (strstr(s->found, what) != NULL) return;
    snprintf(s->found + used, sizeof s->found - used, "%s%s", used ? ", " : "", what);
}

static void scan_aemulus(const char *dir, int depth, AemScan *s)
{
    NameList l;
    char path[RL_PATH];

    if (depth > 12 || list_sorted(dir, &l) != 0) return;
    for (int i = 0; i < l.count; i++) {
        const char *name = l.names[i];
        if (join(path, sizeof path, dir, name) != 0) continue;
        if (is_dir(path)) {
            if (ascii_casecmp(name, "cheats") == 0 || ascii_casecmp(name, "cheats_ws") == 0) note(s, "PCSX2 code patches (cheats/)");
            else if (ascii_casecmp(name, "texture_override") == 0) note(s, "PCSX2 texture replacements (texture_override/)");
            else if (ascii_casecmp(name, "tblpatches") == 0) note(s, "table patches (tblpatches/)");
            else if (ascii_casecmp(name, "spdpatches") == 0) note(s, "sprite patches (spdpatches/)");
            else if (ascii_casecmp(name, "binarypatches") == 0) note(s, "binary patches (binarypatches/)");
            else scan_aemulus(path, depth + 1, s);
        } else if (ends_with_ci(name, ".pnach")) {
            note(s, "PCSX2 code patches (.pnach)");
        } else if (ends_with_ci(name, ".tbp") || ends_with_ci(name, ".tblpatch")) {
            note(s, "table patches (.tbp)");
        } else if (ends_with_ci(name, ".flow") || ends_with_ci(name, ".msg")) {
            note(s, "script/message sources (.flow/.msg, compiled by Aemulus)");
        } else if (ends_with_ci(name, ".bp")) {
            note(s, "binary patches (.bp)");
        } else if (ascii_casecmp(name, "mods.aem") == 0) {
            note(s, "archive edits listed in mods.aem");
        }
    }
    free(l.names);
}

static int has_text(const JNode *json, const char *key)
{
    const char *v = json_str(json, key);
    return v != NULL && v[0] != '\0';
}

static void fill_mod(P4ReloadedPlan *plan, AnyMod *m, const char *app_id, int enabled, P4ReloadedMod *out)
{
    const JNode *apps = json_get(m->json, "SupportedAppId");
    char path[RL_PATH];
    AemScan scan;

    memset(out, 0, sizeof *out);
    copy_text(out->id, sizeof out->id, m->id);
    copy_text(out->name, sizeof out->name, json_str(m->json, "ModName"));
    copy_text(out->version, sizeof out->version, json_str(m->json, "ModVersion"));
    parent_of(m->path, out->dir, sizeof out->dir);
    out->required_only = !enabled;
    out->code = has_text(m->json, "ModDll") || has_text(m->json, "ModNativeDll32") || has_text(m->json, "ModNativeDll64") ||
                has_text(m->json, "ModR2RManagedDll32") || has_text(m->json, "ModR2RManagedDll64");
    if (apps != NULL && apps->type == J_ARRAY && apps->child != NULL && !json_true(m->json, "IsUniversalMod")) {
        out->other_app = 1;
        for (const JNode *a = apps->child; a != NULL; a = a->next)
            if (a->type == J_STRING && ascii_casecmp(a->text, app_id) == 0) out->other_app = 0;
    }
    if (child_ci(out->dir, P4RL_DATA_DIR, path, sizeof path) == 0 && is_dir(path)) {
        copy_text(out->data, sizeof out->data, path);
    } else if (child_ci(out->dir, "Package.xml", path, sizeof path) == 0 && is_file(path)) {
        copy_text(out->data, sizeof out->data, out->dir);
        out->package_root = 1;
    }
    memset(&scan, 0, sizeof scan);
    if (out->data[0] != '\0') scan_aemulus(out->data, 0, &scan);
    copy_text(out->aemulus_only, sizeof out->aemulus_only, scan.found);
    (void)plan;
}

int p4reloaded_plan_build(const char *where, const char *app_id_override, const char *self_exe, P4ReloadedPlan *plan)
{
    JNode *app = NULL;
    char app_dir[RL_PATH], missing[1200] = "";
    const char *app_id;
    const JNode *enabled;
    ModTable table;
    AnyMod **order = NULL, **sorted = NULL;
    int n = 0, sorted_count = 0, data_mods = 0;

    memset(plan, 0, sizeof *plan);
    memset(&table, 0, sizeof table);
    if (where == NULL || where[0] == '\0' || strcmp(where, "0") == 0 || strcmp(where, "off") == 0 || strcmp(where, "no") == 0)
        return plan->state = P4RL_OFF;
    plan->state = P4RL_REFUSED;
    if (locate(where, plan) != 0 || folders(plan) != 0) return plan->state;
    if (find_app(plan, app_id_override, self_exe, &app, app_dir, sizeof app_dir) != 0) return plan->state;
    app_id = json_str(app, "AppId");
    copy_text(plan->app_id, sizeof plan->app_id, app_id);
    scan_mods(plan->mods_dir, 0, &table);
    enabled = json_get(app, "EnabledMods");
    order = calloc((size_t)table.count + 1, sizeof *order);
    sorted = calloc((size_t)table.count + 1, sizeof *sorted);
    if (order == NULL || sorted == NULL) {
        snprintf(plan->message, sizeof plan->message, "Out of memory reading Reloaded-II's mods.");
        goto done;
    }
    /* the enabled mods in the list's order (an id with no installed mod is skipped, as Reloaded-II's launcher does) */
    if (enabled != NULL && enabled->type == J_ARRAY)
        for (const JNode *e = enabled->child; e != NULL; e = e->next) {
            AnyMod *m;
            if (e->type != J_STRING) continue;
            plan->enabled++;
            m = find_mod(&table, e->text);
            if (m == NULL || m->wanted) continue;
            m->wanted = 2; /* enabled */
            order[n++] = m;
        }
    for (int i = 0, enabled_count = n; i < enabled_count; i++)
        (void)want_deps(&table, order[i], order, &n, table.count, missing, sizeof missing);
    if (missing[0] != '\0') {
        snprintf(plan->message, sizeof plan->message, "Reloaded-II's mods for Orpheus cannot be loaded: a required mod is missing.\n\n%s\n\n"
                 "Reloaded-II itself would refuse to start this set. Install the missing mods in Reloaded-II (or disable the mods that need them); "
                 "the game starts without Reloaded-II's mods.", missing);
        goto done;
    }
    for (int i = 0; i < n; i++) sort_visit(&table, order[i], sorted, &sorted_count, n);
    for (int i = 0; i < sorted_count; i++) {
        P4ReloadedMod mod;
        fill_mod(plan, sorted[i], plan->app_id, sorted[i]->wanted == 2, &mod);
        if (mod.data[0] != '\0') data_mods++;
        if (plan->count >= P4RL_MODS_MAX) {
            snprintf(plan->message, sizeof plan->message, "More than %d mods are enabled for Orpheus in Reloaded-II; Orpheus plays at most %d at once. "
                     "Disable some; the game starts without Reloaded-II's mods.", P4RL_MODS_MAX, P4RL_MODS_MAX);
            goto done;
        }
        plan->mods[plan->count++] = mod;
    }
    (void)data_mods;
    plan->state = P4RL_READY;
done:
    free(order);
    free(sorted);
    for (int i = 0; i < table.count; i++) json_free(table.mods[i].json);
    free(table.mods);
    json_free(app);
    if (plan->state != P4RL_READY) plan->count = 0;
    return plan->state;
}

/* ---- the run's plan -------------------------------------------------------------------------------------------------------------- */

static void self_path(char *out, size_t cap)
{
    out[0] = '\0';
#ifdef _WIN32
    wchar_t wide[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(NULL, wide, (DWORD)(sizeof wide / sizeof wide[0]));
    if (n > 0 && n < sizeof wide / sizeof wide[0]) (void)p4_host_narrow(wide, out, cap);
#elif defined(__linux__)
    ssize_t n = readlink("/proc/self/exe", out, cap - 1);
    out[n > 0 ? n : 0] = '\0';
#else
    (void)cap;
#endif
}

const P4ReloadedPlan *p4reloaded_plan(void)
{
    static P4ReloadedPlan *plan;
    static int built;
    char self[RL_PATH];

    if (built) return plan;
    built = 1;
    plan = calloc(1, sizeof *plan);
    if (plan == NULL) return NULL;
    self_path(self, sizeof self);
    p4reloaded_plan_build(p4_host_getenv("P4PC_RELOADED"), p4_host_getenv("P4PC_RELOADED_APP"), self, plan);
    if (plan->state == P4RL_OFF) return plan;
    fprintf(stderr, "p3pc: reloaded: settings %s%s%s\n", plan->config[0] ? plan->config : "(not found)", plan->prefix[0] ? ", Wine prefix " : "", plan->prefix);
    if (plan->state == P4RL_REFUSED) {
        fprintf(stderr, "p3pc: reloaded: not used: %s\n", plan->message);
        return plan;
    }
    fprintf(stderr, "p3pc: reloaded: application %s (Apps %s, Mods %s): %d enabled, %d to load (later wins)\n", plan->app_id, plan->apps, plan->mods_dir,
            plan->enabled, plan->count);
    for (int i = 0; i < plan->count; i++) {
        const P4ReloadedMod *m = &plan->mods[i];
        fprintf(stderr, "p3pc: reloaded: %d. %s %s (%s)%s: %s%s%s%s%s\n", i + 1, m->id, m->version, m->name, m->required_only ? " [required by another mod]" : "",
                m->data[0] ? (m->package_root ? "Aemulus package at the mod's top, folders only: " : "game files ") : "no Persona 3 FES files",
                m->data, m->code ? "; its DLL (Reloaded code) does not run in Orpheus" : "", m->aemulus_only[0] ? "; needs Aemulus/PCSX2, left out: " : "",
                m->aemulus_only);
        if (m->other_app) fprintf(stderr, "p3pc: reloaded: %s says it is for other applications (SupportedAppId), not %s; loaded because it is enabled\n", m->id, plan->app_id);
    }
    return plan;
}

int p4reloaded_notice(const P4ReloadedPlan *plan, char *message, size_t cap)
{
    char names[1400] = "";
    size_t used = 0;
    int named = 0;

    message[0] = '\0';
    if (plan == NULL || plan->state == P4RL_OFF) return 0;
    if (plan->state == P4RL_REFUSED) {
        snprintf(message, cap, "%s", plan->message);
        return 1;
    }
    for (int i = 0; i < plan->count; i++) {
        const P4ReloadedMod *m = &plan->mods[i];
        char why[400] = "";
        if (m->code && m->data[0] == '\0') snprintf(why, sizeof why, "a Reloaded code mod (DLL): Orpheus cannot run mod code");
        else if (m->data[0] == '\0') snprintf(why, sizeof why, "no Persona 3 FES files (no %s folder): nothing to load", P4RL_DATA_DIR);
        else if (m->code) snprintf(why, sizeof why, "its files load, its code (DLL) cannot run in Orpheus");
        if (m->aemulus_only[0] != '\0') {
            size_t w = strlen(why);
            snprintf(why + w, sizeof why - w, "%s%s left out (only Aemulus or PCSX2 can use them)", w ? "; " : "", m->aemulus_only);
        }
        if (why[0] == '\0') continue;
        int k = snprintf(names + used, sizeof names - used, "%s- %s: %s", named ? "\n" : "", m->name[0] ? m->name : m->id, why);
        if (k > 0 && used + (size_t)k < sizeof names) used += (size_t)k;
        named++;
    }
    if (named)
        snprintf(message, cap, "Some of the mods enabled for Orpheus in Reloaded-II cannot fully work in Orpheus:\n\n%s\n\nEverything else of your Reloaded-II "
                 "mods is used.", names);
    return named;
}

int p4reloaded_injected(void)
{
#ifdef _WIN32
    return GetModuleHandleW(L"Reloaded.Mod.Loader.Bootstrapper.dll") != NULL || GetModuleHandleW(L"Reloaded.Mod.Loader.dll") != NULL;
#else
    return 0;
#endif
}

int p4reloaded_started_by_reloaded(void)
{
#ifdef _WIN32
    DWORD self = GetCurrentProcessId(), parent = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W entry;
    int yes = 0;
    if (snap == INVALID_HANDLE_VALUE) return 0;
    entry.dwSize = sizeof entry;
    for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry))
        if (entry.th32ProcessID == self) { parent = entry.th32ParentProcessID; break; }
    if (parent != 0) {
        entry.dwSize = sizeof entry;
        for (BOOL ok = Process32FirstW(snap, &entry); ok; ok = Process32NextW(snap, &entry))
            if (entry.th32ProcessID == parent) { yes = lstrcmpiW(entry.szExeFile, L"Reloaded-II.exe") == 0; break; }
    }
    CloseHandle(snap);
    return yes;
#else
    return 0;
#endif
}
