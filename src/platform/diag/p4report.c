/* See p4report.h and docs/platform/diagnostics.md. */
#include "p4report.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "p4pc/hostpath.h"
#include "p4pc/os.h"

/* ---- the crash stamp and the acknowledgement ---- */

static const char *const kCrashFiles[] = {"orpheus.unclean.log", "p4pc-crash.log"};

static int join(char *out, size_t cap, const char *dir, const char *name)
{
    int n = snprintf(out, cap, "%s/%s", dir, name);

    return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int is_dump(const char *name)
{
    size_t n = strlen(name);

    return n > 4 && (strcmp(name + n - 4, ".dmp") == 0 || strcmp(name + n - 4, ".DMP") == 0);
}

typedef struct {
    char (*names)[96];
    size_t count, cap;
} NameList;

static void collect_dumps(const char *name, void *user)
{
    NameList *l = user;

    if (is_dump(name) && l->count < l->cap && strlen(name) < sizeof l->names[0] && strchr(name, '/') == NULL && strchr(name, '\\') == NULL) {
        strcpy(l->names[l->count++], name);
    }
}

int64_t p4report_crash_stamp(const char *dir)
{
    int64_t newest = 0;
    char path[1200];
    P4HostStat st;
    static char names[8][96];
    NameList dumps = {names, 0, 8};

    if (dir == NULL) {
        return 0;
    }
    for (size_t i = 0; i < sizeof kCrashFiles / sizeof kCrashFiles[0]; i++) {
        if (join(path, sizeof path, dir, kCrashFiles[i]) == 0 && p4_host_stat(path, &st) == 0 && st.is_file && st.size > 0 && st.mtime > newest) {
            newest = st.mtime;
        }
    }
    p4_os_list_dir(dir, collect_dumps, &dumps);
    for (size_t i = 0; i < dumps.count; i++) {
        if (join(path, sizeof path, dir, dumps.names[i]) == 0 && p4_host_stat(path, &st) == 0 && st.is_file && st.size > 0 && st.mtime > newest) {
            newest = st.mtime;
        }
    }
    return newest;
}

static int64_t acked_stamp(const char *dir)
{
    char path[1200], text[48];
    FILE *f;
    size_t got;

    if (join(path, sizeof path, dir, P4REPORT_ACK) != 0 || (f = p4_host_fopen(path, "rb")) == NULL) {
        return 0;
    }
    got = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[got] = '\0';
    return (int64_t)strtoll(text, NULL, 10);
}

int p4report_pending(const char *dir)
{
    const int64_t stamp = p4report_crash_stamp(dir);

    return stamp > 0 && stamp > acked_stamp(dir);
}

int p4report_ack(const char *dir)
{
    char path[1200], part[1210];
    FILE *f;
    int ok;

    if (dir == NULL || join(path, sizeof path, dir, P4REPORT_ACK) != 0 || snprintf(part, sizeof part, "%s.tmp", path) >= (int)sizeof part) {
        return -1;
    }
    f = p4_host_fopen(part, "wb");
    if (f == NULL) {
        return -1;
    }
    ok = fprintf(f, "%lld\n", (long long)p4report_crash_stamp(dir)) > 0;
    ok = fclose(f) == 0 && ok;
    if (!ok || p4_os_replace_file(part, path) != 0) {
        p4_host_remove(part);
        return -1;
    }
    return 0;
}

int p4report_folder(const char *dir, char *out, size_t cap)
{
    return dir != NULL ? join(out, cap, dir, P4REPORT_FOLDER) : -1;
}

/* ---- redaction ---- */

static char gHome[600], gUser[96];
static int gIdentityFixed;

void p4report_redact_identity(const char *home, const char *user)
{
    gIdentityFixed = 1;
    snprintf(gHome, sizeof gHome, "%s", home != NULL ? home : "");
    snprintf(gUser, sizeof gUser, "%s", user != NULL ? user : "");
}

static void read_identity(void)
{
    const char *home, *user;

    if (gIdentityFixed) {
        return;
    }
    home = p4_host_getenv("USERPROFILE");
    if (home == NULL || home[0] == '\0') {
        home = p4_host_getenv("HOME");
    }
    user = p4_host_getenv("USERNAME");
    if (user == NULL || user[0] == '\0') {
        user = p4_host_getenv("USER");
    }
    snprintf(gHome, sizeof gHome, "%s", home != NULL ? home : "");
    snprintf(gUser, sizeof gUser, "%s", user != NULL ? user : "");
}

static int word_char(unsigned char c)
{
    return isalnum(c) || c >= 0x80 || c == '_';
}

static int same_char(char a, char b)
{
    return a == b || ((a == '/' || a == '\\') && (b == '/' || b == '\\'));
}

size_t p4report_redact(const char *in, size_t n, char *out, size_t cap)
{
    const size_t home_len = strlen(gHome), user_len = strlen(gUser);
    size_t o = 0;

    read_identity();
    for (size_t i = 0; i < n && o + 8 < cap;) {
        size_t k = 0;

        /* a home folder of one character ("/") would swallow every path: only a real folder is replaced */
        if (home_len > 3 && i + home_len <= n) {
            while (k < home_len && same_char(in[i + k], gHome[k])) {
                k++;
            }
            if (k == home_len) {
                out[o++] = '~';
                i += home_len;
                continue;
            }
        }
        if (user_len >= 3 && i + user_len <= n && (i == 0 || !word_char((unsigned char)in[i - 1])) && memcmp(in + i, gUser, user_len) == 0 &&
            (i + user_len == n || !word_char((unsigned char)in[i + user_len]))) {
            memcpy(out + o, "<user>", 6);
            o += 6;
            i += user_len;
            continue;
        }
        out[o++] = in[i++];
    }
    return o;
}

size_t p4report_filter_settings(const char *in, size_t n, char *out, size_t cap)
{
    size_t o = 0, i = 0;

    while (i < n) {
        size_t end = i, eq = (size_t)-1;
        char key[128];
        size_t klen = 0, b = 0, e;
        int path_key = 0;

        while (end < n && in[end] != '\n') {
            if (in[end] == '=' && eq == (size_t)-1) {
                eq = end;
            }
            end++;
        }
        if (eq != (size_t)-1) {
            for (b = i; b < eq && isspace((unsigned char)in[b]); b++) {
            }
            for (e = eq; e > b && isspace((unsigned char)in[e - 1]); e--) {
            }
            for (size_t j = b; j < e && klen + 1 < sizeof key; j++) {
                key[klen++] = (char)tolower((unsigned char)in[j]);
            }
            key[klen] = '\0';
            if (klen > 0 && key[0] != '#' && key[0] != ';') {
                path_key = strstr(key, "iso") != NULL || strstr(key, "install") != NULL || strstr(key, "dir") != NULL || strstr(key, "path") != NULL ||
                           strstr(key, "root") != NULL || strstr(key, "hca_key") != NULL || strstr(key, "secret") != NULL || strstr(key, "token") != NULL;
            }
        }
        if (path_key) {
            int w = snprintf(out + o, o < cap ? cap - o : 0, "%s = (not exported)", key);

            if (w < 0 || o + (size_t)w >= cap) {
                break;
            }
            o += (size_t)w;
            if (end < n && o + 1 < cap) {
                out[o++] = '\n';
            }
        } else {
            size_t len = end - i + (end < n ? 1 : 0);

            if (o + len >= cap) {
                break;
            }
            memcpy(out + o, in + i, len);
            o += len;
        }
        i = end < n ? end + 1 : n;
    }
    return o;
}

/* ---- the zip: stored entries, one pass over memory ---- */

uint32_t p4report_crc32(uint32_t crc, const void *data, size_t n)
{
    static uint32_t table[256];
    const unsigned char *p = data;

    if (table[1] == 0) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;

            for (int k = 0; k < 8; k++) {
                c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            }
            table[i] = c;
        }
    }
    crc = ~crc;
    while (n--) {
        crc = table[(crc ^ *p++) & 0xff] ^ (crc >> 8);
    }
    return ~crc;
}

typedef struct {
    char name[160];
    uint32_t crc, size, offset;
} Entry;

enum { MAX_ENTRIES = 600 };

typedef struct {
    FILE *f;
    uint64_t pos;
    Entry entries[MAX_ENTRIES];
    size_t count;
    int failed;
    uint16_t dos_time, dos_date;
} Zip;

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, uint32_t v)
{
    put16(p, v & 0xffff);
    put16(p + 2, v >> 16);
}

static void zip_write(Zip *z, const void *data, size_t n)
{
    if (!z->failed && n > 0 && fwrite(data, 1, n, z->f) != n) {
        z->failed = 1;
    }
    z->pos += n;
}

static void zip_add(Zip *z, const char *name, const void *data, size_t n)
{
    unsigned char h[30];
    Entry *e;

    if (z->count >= MAX_ENTRIES || n > 0x7fffffffu || z->pos > 0x7fffffffu || strlen(name) >= sizeof e->name) {
        z->failed = 1;
        return;
    }
    e = &z->entries[z->count++];
    snprintf(e->name, sizeof e->name, "%s", name);
    e->crc = p4report_crc32(0, data, n);
    e->size = (uint32_t)n;
    e->offset = (uint32_t)z->pos;
    memset(h, 0, sizeof h);
    put32(h, 0x04034b50u);
    put16(h + 4, 20);
    put16(h + 6, 0x0800); /* UTF-8 names */
    put16(h + 10, z->dos_time);
    put16(h + 12, z->dos_date);
    put32(h + 14, e->crc);
    put32(h + 18, e->size);
    put32(h + 22, e->size);
    put16(h + 26, (unsigned)strlen(name));
    zip_write(z, h, sizeof h);
    zip_write(z, name, strlen(name));
    zip_write(z, data, n);
}

static void zip_finish(Zip *z)
{
    const uint64_t start = z->pos;
    unsigned char h[46], end[22];

    for (size_t i = 0; i < z->count; i++) {
        const Entry *e = &z->entries[i];

        memset(h, 0, sizeof h);
        put32(h, 0x02014b50u);
        put16(h + 4, 20);
        put16(h + 6, 20);
        put16(h + 8, 0x0800);
        put16(h + 12, z->dos_time);
        put16(h + 14, z->dos_date);
        put32(h + 16, e->crc);
        put32(h + 20, e->size);
        put32(h + 24, e->size);
        put16(h + 28, (unsigned)strlen(e->name));
        put32(h + 42, e->offset);
        zip_write(z, h, sizeof h);
        zip_write(z, e->name, strlen(e->name));
    }
    memset(end, 0, sizeof end);
    put32(end, 0x06054b50u);
    put16(end + 8, (unsigned)z->count);
    put16(end + 10, (unsigned)z->count);
    put32(end + 12, (uint32_t)(z->pos - start));
    put32(end + 16, (uint32_t)start);
    zip_write(z, end, sizeof end);
}

/* ---- reading the files ---- */

/* The file's last `limit` bytes (all of it when shorter), in a new buffer with *skipped = the bytes left out. NULL when it cannot be read or is empty. */
static char *read_tail(const char *path, size_t limit, size_t *len, size_t *skipped)
{
    FILE *f = p4_host_fopen(path, "rb");
    char *buf;
    long size;
    size_t take, got;

    *len = *skipped = 0;
    if (f == NULL) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) <= 0) {
        fclose(f);
        return NULL;
    }
    take = (size_t)size > limit ? limit : (size_t)size;
    *skipped = (size_t)size - take;
    buf = malloc(take + 1);
    if (buf == NULL || fseek(f, (long)*skipped, SEEK_SET) != 0) {
        free(buf);
        fclose(f);
        return NULL;
    }
    got = fread(buf, 1, take, f);
    fclose(f);
    buf[got] = '\0';
    *len = got;
    return buf;
}

/* The first `limit` bytes of a file in a new buffer (NUL terminated), or NULL. */
static char *read_head(const char *path, size_t limit, size_t *len)
{
    FILE *f = p4_host_fopen(path, "rb");
    char *buf = f != NULL ? malloc(limit + 1) : NULL;

    *len = 0;
    if (buf == NULL) {
        if (f != NULL) {
            fclose(f);
        }
        return NULL;
    }
    *len = fread(buf, 1, limit, f);
    buf[*len] = '\0';
    fclose(f);
    return buf;
}

/* A text file into the zip: its end, redacted, with a note when the start is left out; settings are filtered first. */
static void add_text_file(Zip *z, const char *name, const char *dir, const char *file, size_t limit, int settings)
{
    char path[1300], note[96];
    char *raw, *filtered = NULL, *red;
    size_t len, skipped, nlen = 0, rlen;
    const char *src;

    if (join(path, sizeof path, dir, file) != 0 || (raw = read_tail(path, limit, &len, &skipped)) == NULL) {
        return;
    }
    src = raw;
    if (settings) {
        const size_t room = len + 24 * (len + 1) + 1;

        filtered = malloc(room);
        if (filtered == NULL) {
            free(raw);
            return;
        }
        len = p4report_filter_settings(raw, len, filtered, room);
        src = filtered;
    }
    red = malloc(len * 2 + 160);
    if (red != NULL) {
        if (skipped > 0) {
            nlen = (size_t)snprintf(note, sizeof note, "[the first %lu bytes of this log are left out]\n", (unsigned long)skipped);
            memcpy(red, note, nlen);
        }
        rlen = p4report_redact(src, len, red + nlen, len * 2 + 64);
        zip_add(z, name, red, nlen + rlen);
        free(red);
    }
    free(filtered);
    free(raw);
}

static void add_binary_file(Zip *z, const char *name, const char *path, uint64_t limit)
{
    P4HostStat st;
    FILE *f;
    char *buf;
    size_t got;

    if (p4_host_stat(path, &st) != 0 || !st.is_file || st.size > limit || (f = p4_host_fopen(path, "rb")) == NULL) {
        return;
    }
    buf = malloc((size_t)st.size + 1);
    if (buf != NULL) {
        got = fread(buf, 1, (size_t)st.size, f);
        zip_add(z, name, buf, got);
        free(buf);
    }
    fclose(f);
}

/* ---- directory walks ---- */

typedef struct {
    char **names;
    size_t count, cap;
} Names;

static void names_add(const char *name, void *user)
{
    Names *l = user;

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || strlen(name) > 120 || strpbrk(name, "/\\") != NULL) {
        return;
    }
    if (l->count == l->cap) {
        char **grown = realloc(l->names, (l->cap ? l->cap * 2 : 16) * sizeof *grown);

        if (grown == NULL) {
            return;
        }
        l->names = grown;
        l->cap = l->cap ? l->cap * 2 : 16;
    }
    l->names[l->count] = malloc(strlen(name) + 1);
    if (l->names[l->count] != NULL) {
        strcpy(l->names[l->count++], name);
    }
}

static int names_cmp(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void names_free(Names *l)
{
    for (size_t i = 0; i < l->count; i++) {
        free(l->names[i]);
    }
    free(l->names);
    memset(l, 0, sizeof *l);
}

/* "  name" lines of a folder, sorted: which mods and packs are installed (names only, never contents). */
static void list_folder(char *text, size_t cap, const char *title, const char *dir)
{
    Names l = {0};

    snprintf(text + strlen(text), cap - strlen(text), "%s\n", title);
    if (dir != NULL && p4_os_list_dir(dir, names_add, &l) == 0 && l.count > 0) {
        qsort(l.names, l.count, sizeof *l.names, names_cmp);
        for (size_t i = 0; i < l.count && i < 300 && strlen(text) + 160 < cap; i++) {
            snprintf(text + strlen(text), cap - strlen(text), "  %s\n", l.names[i]);
        }
    } else {
        snprintf(text + strlen(text), cap - strlen(text), "  (none)\n");
    }
    names_free(&l);
}

/* The files below a folder, as saves/<relative path>; a budget keeps a stray huge tree out. */
static void add_tree(Zip *z, const char *prefix, const char *dir, int depth, uint64_t *budget)
{
    Names l = {0};

    if (depth > 4 || p4_os_list_dir(dir, names_add, &l) != 0) {
        names_free(&l);
        return;
    }
    qsort(l.names, l.count, sizeof *l.names, names_cmp);
    for (size_t i = 0; i < l.count && !z->failed; i++) {
        char path[1300], entry[170];
        P4HostStat st;

        if (join(path, sizeof path, dir, l.names[i]) != 0 || snprintf(entry, sizeof entry, "%s/%s", prefix, l.names[i]) >= (int)sizeof entry ||
            p4_host_stat(path, &st) != 0) {
            continue;
        }
        if (st.is_dir) {
            add_tree(z, entry, path, depth + 1, budget);
        } else if (st.is_file && st.size <= *budget && z->count + 8 < MAX_ENTRIES) {
            *budget -= st.size;
            add_binary_file(z, entry, path, st.size);
        }
    }
    names_free(&l);
}

static void dump_names(const char *dir, Names *out)
{
    Names all = {0};

    if (p4_os_list_dir(dir, names_add, &all) == 0) {
        qsort(all.names, all.count, sizeof *all.names, names_cmp);
        for (size_t i = 0; i < all.count && out->count < 8; i++) {
            if (is_dump(all.names[i])) {
                names_add(all.names[i], out);
            }
        }
    }
    names_free(&all);
}

/* The lines of the log's header that name the build, system, graphics card and driver, display and settings: the facts of a report. */
static void header_facts(const char *log, size_t len, char *out, size_t cap)
{
    size_t at = 0, i = 0;
    int lines = 0;

    out[0] = '\0';
    while (i < len && lines < 400 && at + 300 < cap) {
        size_t end = i, n;
        const char *l = log + i;

        while (end < len && log[end] != '\n') {
            end++;
        }
        n = end - i;
        if (n > 0 && n < 280 &&
            (strncmp(l, "p4diag: ", 8) == 0 || strncmp(l, "p4gl:", 5) == 0 || strncmp(l, "p4snd: output", 13) == 0 || strncmp(l, "p4pc: build", 11) == 0 ||
             strncmp(l, "p4pc: context:", 14) == 0) &&
            strncmp(l, "p4diag: perf", 12) != 0 && strncmp(l, "p4diag: summary", 15) != 0 && strncmp(l, "p4diag: hitch", 13) != 0 &&
            strncmp(l, "p4diag: clean", 13) != 0 && strncmp(l, "p4diag: audio", 13) != 0) {
            memcpy(out + at, l, n);
            at += n;
            out[at++] = '\n';
            out[at] = '\0';
        }
        i = end + 1;
        lines++;
    }
}

static void clock_text(int64_t now, char *out, size_t cap, struct tm *tm_out)
{
    time_t t = (time_t)now;
    struct tm *tm = localtime(&t);

    if (tm == NULL) {
        snprintf(out, cap, "unknown time");
        memset(tm_out, 0, sizeof *tm_out);
        tm_out->tm_year = 126;
        tm_out->tm_mday = 1;
        return;
    }
    *tm_out = *tm;
    strftime(out, cap, "%Y-%m-%d %H:%M:%S %z", tm);
}

static int fail(char *error, size_t cap, const char *why)
{
    if (error != NULL && cap > 0) {
        snprintf(error, cap, "%s", why);
    }
    return -1;
}

#ifdef __vita__
/* No reason line: a player closes the game from the home screen, which leaves no clean-exit line either. */
#define REPORT_TITLE "Persona 3 FES for PS Vita: crash report\n"
#define REPORT_WHY ""
#define REPORT_WHERE "Attach this zip to a new issue at https://github.com/Kamefrede/Aigis/issues and say what you were doing.\n"
#else
#define REPORT_TITLE "Orpheus (Persona 3 FES PC) crash report\n"
#define REPORT_WHY "why: the last run ended without the clean-exit line (a crash, a kill or a power cut)\n"
#define REPORT_WHERE "Attach this zip to a new issue at https://github.com/Raikaru/Orpheus/issues and say what you were doing.\n"
#endif

int p4report_create(const P4ReportOptions *o, char *zip_path, size_t cap, char *error, size_t error_cap)
{
    static const char *const logs[] = {"orpheus.log", "orpheus.prev.log", "orpheus.unclean.log", "p4pc-crash.log"};
    char dir[1200], path[1300], part[1320], when[64], stamp[32], logpath[1300], facts[16384], mods[16384];
    char *report, *red;
    const size_t tail = o != NULL && o->log_tail > 0 ? o->log_tail : P4REPORT_LOG_TAIL;
    size_t used, rlen, len;
    int64_t now;
    struct tm tm;
    Zip *z;
    int attempt, ok;
    P4HostStat st;
    Names dumps = {0};

    if (error != NULL && error_cap > 0) {
        error[0] = '\0';
    }
    if (o == NULL || o->profile_dir == NULL || o->profile_dir[0] == '\0') {
        return fail(error, error_cap, "no profile folder");
    }
    if (p4report_folder(o->profile_dir, dir, sizeof dir) != 0) {
        return fail(error, error_cap, "the folder name is too long");
    }
    if (p4_host_stat(dir, &st) != 0 && p4_host_mkdir(dir) != 0 && p4_host_stat(dir, &st) != 0) {
        return fail(error, error_cap, "cannot create the crash-reports folder");
    }
    now = o->now != 0 ? o->now : (int64_t)time(NULL);
    clock_text(now, when, sizeof when, &tm);
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    for (attempt = 1;; attempt++) {
        int n = attempt == 1 ? snprintf(path, sizeof path, "%s/orpheus-report-%s.zip", dir, stamp)
                             : snprintf(path, sizeof path, "%s/orpheus-report-%s-%d.zip", dir, stamp, attempt);

        if (n <= 0 || (size_t)n >= sizeof path || attempt > 99) {
            return fail(error, error_cap, "cannot name the report");
        }
        if (p4_host_stat(path, &st) != 0) {
            break;
        }
    }
    if (snprintf(part, sizeof part, "%s.part", path) >= (int)sizeof part) {
        return fail(error, error_cap, "the folder name is too long");
    }

    /* the facts: the header of the log of the crashed run (the unclean copy), else of the last run */
    facts[0] = '\0';
    for (int k = 0; k < 2; k++) {
        char *head;

        if (join(logpath, sizeof logpath, o->profile_dir, k == 0 ? "orpheus.unclean.log" : "orpheus.log") == 0 && (head = read_head(logpath, 64u << 10, &len)) != NULL) {
            if (len > 0) {
                header_facts(head, len, facts, sizeof facts);
            }
            free(head);
            if (facts[0] != '\0') {
                break;
            }
        }
    }
    report = malloc(32768);
    z = calloc(1, sizeof *z);
    if (report == NULL || z == NULL) {
        free(report);
        free(z);
        return fail(error, error_cap, "out of memory");
    }
    z->dos_time = (uint16_t)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
    z->dos_date = (uint16_t)(((tm.tm_year - 80 > 0 ? tm.tm_year - 80 : 0) << 9) | ((tm.tm_mon + 1) << 5) | (tm.tm_mday > 0 ? tm.tm_mday : 1));
    z->f = p4_host_fopen(part, "wb");
    if (z->f == NULL) {
        free(report);
        free(z);
        return fail(error, error_cap, "cannot write in the crash-reports folder");
    }

    used = (size_t)snprintf(report, 32768,
                            REPORT_TITLE
                            "created: %s\n"
                            "version: %s\n"
                            "build: %s\n"
                            REPORT_WHY
                            "\n"
                            REPORT_WHERE
                            "It holds the game's logs (your user name and home folder are replaced), your settings without any path or private key,\n"
                            "the list of your mods, and the facts below. It never holds your disc image or game files. Saves: %s.\n"
                            "\n"
                            "Facts from the log's header (system, graphics card and driver):\n%s",
                            when, o->version != NULL && o->version[0] != '\0' ? o->version : "unknown", o->build != NULL && o->build[0] != '\0' ? o->build : "unknown",
                            o->include_saves ? "INCLUDED (you chose this)" : "not included", facts[0] != '\0' ? facts : "(no log header found)\n");
    if (used >= 32768) {
        used = 32767;
    }
    red = malloc(used * 2 + 64);
    if (red != NULL) {
        rlen = p4report_redact(report, used, red, used * 2 + 64);
        zip_add(z, "report.txt", red, rlen);
        free(red);
    }
    free(report);

    for (size_t i = 0; i < sizeof logs / sizeof logs[0]; i++) {
        add_text_file(z, logs[i], o->profile_dir, logs[i], tail, 0);
    }
    add_text_file(z, "orpheus.ini", o->profile_dir, "orpheus.ini", 1u << 20, 1);

    mods[0] = '\0';
    list_folder(mods, sizeof mods, "mods folder:", o->mods_dir);
    list_folder(mods, sizeof mods, "packs folder:", o->packs_dir);
    {
        char *redm = malloc(sizeof mods * 2);

        if (redm != NULL) {
            zip_add(z, "mods.txt", redm, p4report_redact(mods, strlen(mods), redm, sizeof mods * 2));
            free(redm);
        }
    }

    dump_names(o->profile_dir, &dumps);
    for (size_t i = 0; i < dumps.count; i++) {
        char src[1300], entry[140];

        snprintf(entry, sizeof entry, "dumps/%s", dumps.names[i]);
        if (join(src, sizeof src, o->profile_dir, dumps.names[i]) == 0) {
            add_binary_file(z, entry, src, 32u << 20);
        }
    }
    names_free(&dumps);

    if (o->include_saves && o->save_dir != NULL) {
        uint64_t budget = 64u << 20;

        add_tree(z, "saves", o->save_dir, 0, &budget);
    }

    zip_finish(z);
    ok = !z->failed;
    ok = fclose(z->f) == 0 && ok;
    free(z);
    if (!ok || p4_os_rename(part, path) != 0) {
        p4_host_remove(part);
        return fail(error, error_cap, "cannot finish the report (is the disk full?)");
    }
    if (snprintf(zip_path, cap, "%s", path) >= (int)cap) {
        return fail(error, error_cap, "the path does not fit");
    }
    return 0;
}
