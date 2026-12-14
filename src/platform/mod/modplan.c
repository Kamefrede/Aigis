/* See modplan.h. Pure C: no file system, no environment, no allocation outside the input and the plan. */
#include "modplan.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/content_digest.h"

static const char *const kCodeNames[MP_CODE_COUNT] = {
    "OK", "INPUT", "DUPLICATE_ID", "ALIAS", "MISSING", "INCOMPATIBLE", "CYCLE", "LEGACY", "TEXTURES", "RULES",
    "PROVIDER", "CONFLICT_DECISION", "CONFLICT_PRODUCT", "LIMIT", "LOCK", "DRIFT", "SOURCE", "BOOT",
    "CONFLICT_FIELD", "DATA_KEY", "DATA_VALUE", "DATA_SEMANTIC", "DATA_STALE", "UNAVAILABLE"};

const char *mp_code_name(int code) { return code >= 0 && code < MP_CODE_COUNT ? kCodeNames[code] : "?"; }

const char *mp_kind_name(int kind)
{
    switch (kind) {
    case MP_KIND_LEGACY: return "legacy";
    case MP_KIND_FILES: return "files";
    case MP_KIND_TEXTURES: return "textures";
    case MP_KIND_RULES: return "rules";
    case MP_KIND_DATA: return "data";
    default: return "?";
    }
}

const char *mp_mode_name(int mode)
{
    switch (mode) {
    case MP_MODE_OFF: return "off";
    case MP_MODE_MANAGE: return "manage";
    case MP_MODE_LEGACY: return "legacy";
    case MP_MODE_CHECKED: return "checked";
    default: return "?";
    }
}

void mp_sha256(const void *data, size_t size, char out[MP_HEX]) { p4_content_digest(data, size, out); }

/* ---- the input ---- */

static void copy(char *dst, size_t cap, const char *src) { snprintf(dst, cap, "%s", src ? src : ""); }

void mp_input_init(MpInput *in)
{
    memset(in, 0, sizeof *in);
    copy(in->disc_id, sizeof in->disc_id, "SLUS-21621");
    copy(in->disc_sha256, sizeof in->disc_sha256, "-");
    copy(in->scenario, sizeof in->scenario, "journey");
    in->max_legacy = 1;   /* one trusted external build (REVIEW §2 "two trust tiers") */
    in->max_textures = 1; /* the renderer takes one pack folder */
    in->max_rules = 1;    /* ABI 0: one package at a time */
    /* The linked providers (src/platform/mod/p3mod_registry.c, provider ABI 0.3): what each can own and observe. The game's gate
     * rebuilds these rows from the registry it is linked with (modgate.c p3gate_catalogue) and the gate test requires the two to be
     * equal (modgate_test catalogue), so a provider added there without a row here fails the test, not a player. */
    copy(in->providers[0].id, sizeof in->providers[0].id, "orpheus.noop");
    copy(in->providers[0].decisions, sizeof in->providers[0].decisions, "damage.before_clamp");
    copy(in->providers[0].events, sizeof in->providers[0].events, "battle.begin,battle.end,trace,rand,facts");
    copy(in->providers[1].id, sizeof in->providers[1].id, "orpheus.demo-damage");
    copy(in->providers[1].decisions, sizeof in->providers[1].decisions, "damage.before_clamp");
    copy(in->providers[1].events, sizeof in->providers[1].events, "trace");
    copy(in->providers[2].id, sizeof in->providers[2].id, "orpheus.fixture-stall");
    copy(in->providers[2].decisions, sizeof in->providers[2].decisions, "fixture.order_hold");
    copy(in->providers[2].events, sizeof in->providers[2].events, "battle.begin,battle.end,trace,rand");
    in->providers[2].fixture = 1;
    copy(in->providers[3].id, sizeof in->providers[3].id, "orpheus.fixture-facts");   /* the fact broker's negative-test fixture */
    copy(in->providers[3].events, sizeof in->providers[3].events, "battle.begin,battle.end,facts");
    in->providers[3].fixture = 1;
    in->n_providers = 4;
    /* damage.before_clamp transforms a value the code computes: it owns no file. ai.tables is reserved for the AI rules seams
     * (REVIEW X17/X27): no linked provider has it yet, but its product is classified already so that an opaque replacement of the
     * tables is refused the day one is linked. */
    copy(in->decisions[0].name, sizeof in->decisions[0].name, "damage.before_clamp");
    copy(in->decisions[1].name, sizeof in->decisions[1].name, "ai.tables");
    copy(in->decisions[1].products, sizeof in->decisions[1].products, "battle.ai");
    copy(in->decisions[2].name, sizeof in->decisions[2].name, "fixture.order_hold"); /* a test fixture's decision: owns no file */
    in->n_decisions = 3;
    /* a product is every logical alias of one thing the game reads: Journey's and The Answer's AI tables are one product */
    copy(in->products[0].name, sizeof in->products[0].name, "battle.ai");
    copy(in->products[0].keys, sizeof in->products[0].keys, "BTL/BATTLE/AICALC.TBL,BTL/BATTLE/AICALC_F.TBL");
    in->n_products = 1;
}

void mp_input_free(MpInput *in)
{
    for (int i = 0; i < in->n_sources; i++) {
        for (int k = 0; k < in->sources[i].n_files; k++) free(in->sources[i].files[k].key);
        free(in->sources[i].files);
        free(in->sources[i].patches);
    }
    free(in->sources);
    in->sources = NULL;
    in->n_sources = in->cap_sources = 0;
    free(in->pristine);
    in->pristine = NULL;
    in->n_pristine = in->cap_pristine = 0;
}

MpSource *mp_add_source(MpInput *in, int kind, const char *id, const char *version)
{
    MpSource *s;

    if (in->n_sources == in->cap_sources) {
        int cap = in->cap_sources ? in->cap_sources * 2 : 8;
        MpSource *grown = realloc(in->sources, (size_t)cap * sizeof *grown);
        if (grown == NULL) return NULL;
        in->sources = grown;
        in->cap_sources = cap;
    }
    s = &in->sources[in->n_sources++];
    memset(s, 0, sizeof *s);
    s->kind = kind;
    copy(s->id, sizeof s->id, id);
    copy(s->version, sizeof s->version, version && version[0] ? version : "-");
    copy(s->label, sizeof s->label, id);
    copy(s->package_sha256, sizeof s->package_sha256, "-");
    return s;
}

static int is_hex64(const char *h)
{
    if (h == NULL || strlen(h) != 64) return 0;
    for (int i = 0; i < 64; i++)
        if (!((h[i] >= '0' && h[i] <= '9') || (h[i] >= 'a' && h[i] <= 'f'))) return 0;
    return 1;
}

int mp_canonical_key(const char *in, char *out, size_t cap)
{
    static const struct { const char *from, *to; } containers[] = {
        {"BTL.CVM/", "BTL/"}, {"DATA.CVM/", "DATA/"}, {"BGM.CVM/", "BGM/"}, {"BTL:", "BTL/"}, {"VOL:", "DATA/"}, {"DATA:", "DATA/"},
        {"BGM:", "BGM/"}, {"CDV:", ""}, {"CDROM0:", ""}, {"HOST:", ""}};
    char t[MP_KEY_MAX * 2];
    size_t n = 0;
    const char *p = in;

    if (in == NULL || cap < 2) return -1;
    /* upper case, '/' separators, no doubled separators */
    for (; *p && n + 1 < sizeof t; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == 0x7f) return -1;
        if (c == '\\') c = '/';
        if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
        if (c == '/' && (n == 0 || t[n - 1] == '/')) continue;
        t[n++] = (char)c;
    }
    if (*p) return -1;
    t[n] = '\0';
    while (n > 0 && t[n - 1] == '/') t[--n] = '\0';
    /* the ISO 9660 version suffix */
    if (n > 2 && t[n - 2] == ';' && t[n - 1] == '1') t[n -= 2] = '\0';
    p = t;
    while (p[0] == '.' && p[1] == '/') p += 2;
    for (size_t i = 0; i < sizeof containers / sizeof containers[0]; i++) {
        size_t l = strlen(containers[i].from);
        if (strncmp(p, containers[i].from, l) == 0) {
            char rest[MP_KEY_MAX * 2];
            const char *r = p + l;
            while (*r == '/') r++;
            snprintf(rest, sizeof rest, "%s%s", containers[i].to, r);
            return mp_canonical_key(rest, out, cap); /* each step removes a prefix: bounded */
        }
    }
    if (*p == '\0' || strlen(p) >= cap || strlen(p) >= MP_KEY_MAX) return -1;
    /* no "." or ".." segment, no ':' (a device prefix this table does not know) */
    for (const char *seg = p; *seg;) {
        const char *end = strchr(seg, '/');
        size_t l = end ? (size_t)(end - seg) : strlen(seg);
        if ((l == 1 && seg[0] == '.') || (l == 2 && seg[0] == '.' && seg[1] == '.')) return -1;
        if (memchr(seg, ':', l) != NULL) return -1;
        seg += l;
        if (*seg == '/') seg++;
    }
    memcpy(out, p, strlen(p) + 1);
    return 0;
}

int mp_check_id(const char *id)
{
    size_t n = id ? strlen(id) : 0;
    if (n == 0 || n >= MP_ID_MAX || strstr(id, "..")) return -1;
    for (size_t i = 0; i < n; i++) {
        char c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_' || c == ':' ||
              c == '+'))
            return -1;
    }
    return 0;
}

int mp_add_file(MpSource *s, const char *key, uint64_t size, const char *sha256)
{
    char canon[MP_KEY_MAX];

    if (mp_canonical_key(key, canon, sizeof canon) != 0 || !is_hex64(sha256)) {
        if (s->malformed++ == 0) copy(s->malformed_key, sizeof s->malformed_key, key);
        return -1;
    }
    if (s->n_files == s->cap_files) {
        int cap = s->cap_files ? s->cap_files * 2 : 64;
        MpFile *grown = realloc(s->files, (size_t)cap * sizeof *grown);
        if (grown == NULL) return -1;
        s->files = grown;
        s->cap_files = cap;
    }
    s->files[s->n_files].key = malloc(strlen(canon) + 1);
    if (s->files[s->n_files].key == NULL) return -1;
    memcpy(s->files[s->n_files].key, canon, strlen(canon) + 1);
    s->files[s->n_files].size = size;
    memcpy(s->files[s->n_files].sha256, sha256, MP_HEX);
    s->n_files++;
    return 0;
}

int mp_add_setting(MpInput *in, const char *key, const char *value, int cosmetic)
{
    if (in->n_settings >= MP_SETTINGS_MAX || key == NULL || !key[0] || strlen(key) >= sizeof in->settings[0].key ||
        strlen(value ? value : "") >= sizeof in->settings[0].value)
        return -1;
    copy(in->settings[in->n_settings].key, sizeof in->settings[0].key, key);
    copy(in->settings[in->n_settings].value, sizeof in->settings[0].value, value);
    in->settings[in->n_settings].cosmetic = cosmetic;
    in->n_settings++;
    return 0;
}

int mp_add_relation(MpSource *s, const char *field, const char *id)
{
    char (*list)[MP_ID_MAX];
    int *count;

    if (!strcmp(field, "requires")) list = s->requires, count = &s->n_requires;
    else if (!strcmp(field, "incompatible")) list = s->incompatible, count = &s->n_incompatible;
    else if (!strcmp(field, "after")) list = s->after, count = &s->n_after;
    else if (!strcmp(field, "before")) list = s->before, count = &s->n_before;
    else return -1;
    if (*count >= MP_LIST_MAX || mp_check_id(id) != 0) return -1;
    copy(list[*count], MP_ID_MAX, id);
    (*count)++;
    return 0;
}

/* ---- the data schema (A1: generated by tools/p3/modschema_gen.py from the decomp at the pin + config/modapi/schema/fields.tsv, constraints.tsv) ---- */

enum { MS_T_U8 = 1, MS_T_S8, MS_T_U16, MS_T_S16, MS_T_TEXT };
/* the class of an id-enum assignment: only MS_ID and MS_DUP_TEXT rows are ids a mod may address (REVIEW 8: 628/1,006/259 assignments
 * are not that many usable ids) */
enum { MS_ID = 1, MS_DUP_TEXT, MS_UNNAMED, MS_SENTINEL, MS_ALIAS, MS_COUNT, MS_RANGE_END, MS_RANGE_BOUND, MS_GAP };
typedef struct { const char *field, *member, *product; int type, writable; long long lo, hi; } MsField;
typedef struct { const char *id, *field, *when, *rule; } MsConstraint;
typedef struct { const char *key; int id, cls; const char *name; } MsRow;
#include "modschema_table.inc"

const char *mp_schema_sha256(void) { return MS_SCHEMA_SHA256; }
const char *mp_schema_pin(void) { return MS_DECOMP_PIN; }

static const char *const kOpNames[] = {"?", "set", "add", "scale", "atLeast", "atMost"};
const char *mp_op_name(int op) { return op >= MP_OP_SET && op <= MP_OP_ATMOST ? kOpNames[op] : "?"; }
int mp_op_parse(const char *word)
{
    for (int op = MP_OP_SET; op <= MP_OP_ATMOST; op++)
        if (!strcmp(word, kOpNames[op])) return op;
    return 0;
}

/* a row key / field name: [a-z0-9_/.:-] (keys) or letters (fields); bounded */
static int check_token(const char *s, size_t cap, int field)
{
    size_t n = s ? strlen(s) : 0;
    if (n == 0 || n >= cap) return -1;
    for (size_t i = 0; i < n; i++) {
        char ch = s[i];
        int ok = field ? ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z'))
                       : ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '/' || ch == '.' || ch == ':' || ch == '-');
        if (!ok) return -1;
    }
    return 0;
}

int mp_add_patch(MpSource *s, const MpPatch *p)
{
    if (check_token(p->row, sizeof p->row, 0) || check_token(p->field, sizeof p->field, 1) || p->op < MP_OP_SET || p->op > MP_OP_ATMOST ||
        memchr(p->at, '\0', sizeof p->at) == NULL || strchr(p->at, ' ') || strchr(p->at, '\n') || p->at[0] == '/' || p->at[0] == '\\' ||
        strstr(p->at, ":/") || strstr(p->at, ":\\") || strstr(p->at, "..")) {
        if (s->malformed++ == 0) copy(s->malformed_key, sizeof s->malformed_key, p->row);
        return -1;
    }
    if (s->n_patches == s->cap_patches) {
        int cap = s->cap_patches ? s->cap_patches * 2 : 16;
        MpPatch *grown = realloc(s->patches, (size_t)cap * sizeof *grown);
        if (grown == NULL) {
            if (s->malformed++ == 0) copy(s->malformed_key, sizeof s->malformed_key, "(out of memory)");
            return -1;
        }
        s->patches = grown;
        s->cap_patches = cap;
    }
    s->patches[s->n_patches++] = *p;
    return 0;
}

int mp_add_pristine(MpInput *in, const char *row, const char *field, int64_t value)
{
    if (check_token(row, MP_ROWKEY_MAX, 0) || check_token(field, MP_FIELD_MAX, 1)) return -1;
    if (in->n_pristine == in->cap_pristine) {
        int cap = in->cap_pristine ? in->cap_pristine * 2 : 32;
        MpPristine *grown = realloc(in->pristine, (size_t)cap * sizeof *grown);
        if (grown == NULL) return -1;
        in->pristine = grown;
        in->cap_pristine = cap;
    }
    copy(in->pristine[in->n_pristine].row, MP_ROWKEY_MAX, row);
    copy(in->pristine[in->n_pristine].field, MP_FIELD_MAX, field);
    in->pristine[in->n_pristine].value = value;
    in->n_pristine++;
    return 0;
}

int mp_add_choice(MpInput *in, const char *row, const char *field, const char *digest, const char *owner)
{
    if (in->n_choices >= MP_CHOICES_MAX || check_token(row, MP_ROWKEY_MAX, 0) || check_token(field, MP_FIELD_MAX, 1) || !is_hex64(digest) ||
        mp_check_id(owner) != 0)
        return -1;
    copy(in->choices[in->n_choices].row, MP_ROWKEY_MAX, row);
    copy(in->choices[in->n_choices].field, MP_FIELD_MAX, field);
    copy(in->choices[in->n_choices].digest, MP_HEX, digest);
    copy(in->choices[in->n_choices].owner, MP_ID_MAX, owner);
    in->n_choices++;
    return 0;
}

/* ---- comma lists ---- */

static int list_has(const char *list, const char *item)
{
    size_t l = strlen(item);
    for (const char *p = list; p && *p;) {
        const char *e = strchr(p, ',');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == l && strncmp(p, item, l) == 0) return 1;
        p = e ? e + 1 : NULL;
    }
    return 0;
}

/* the first item of `list` that `allowed` does not have (copied to out, cut to cap): 1, else 0 */
static int first_missing(const char *list, const char *allowed, char *out, size_t cap)
{
    for (const char *p = list; p && *p;) {
        const char *e = strchr(p, ',');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        char item[MP_KEY_MAX];
        if (n > 0) {
            if (n >= sizeof item) n = sizeof item - 1;
            memcpy(item, p, n);
            item[n] = '\0';
            if (!list_has(allowed, item)) {
                snprintf(out, cap, "%s", item);
                return 1;
            }
        }
        p = e ? e + 1 : NULL;
    }
    return 0;
}

/* visits the items of a comma list; stops when the visitor returns nonzero (returned) */
static int list_each(const char *list, int (*visit)(const char *item, void *user), void *user)
{
    char item[MP_KEY_MAX];
    for (const char *p = list; p && *p;) {
        const char *e = strchr(p, ',');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n > 0 && n < sizeof item) {
            int r;
            memcpy(item, p, n);
            item[n] = '\0';
            if ((r = visit(item, user)) != 0) return r;
        }
        p = e ? e + 1 : NULL;
    }
    return 0;
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

/* the sorted, deduplicated form of a comma list */
static void list_sorted(const char *list, char *out, size_t cap)
{
    char buf[512], *items[64];
    int n = 0;
    size_t used = 0;
    copy(buf, sizeof buf, list);
    for (char *p = buf; *p && n < 64;) {
        char *e = strchr(p, ',');
        if (e) *e = '\0';
        if (*p) items[n++] = p;
        if (!e) break;
        p = e + 1;
    }
    qsort(items, (size_t)n, sizeof items[0], cmp_str);
    out[0] = '\0';
    for (int i = 0; i < n; i++) {
        if (i > 0 && !strcmp(items[i], items[i - 1])) continue;
        int w = snprintf(out + used, cap - used, "%s%s", used ? "," : "", items[i]);
        if (w < 0 || used + (size_t)w >= cap) break;
        used += (size_t)w;
    }
}

/* ---- the text builder ---- */

typedef struct {
    char *p;
    size_t n, cap;
    int failed;
} Buf;

static void buf_put(Buf *b, const char *s, size_t n)
{
    if (b->failed) return;
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (b->n + n + 1 > cap) cap *= 2;
        char *grown = realloc(b->p, cap);
        if (grown == NULL) { b->failed = 1; return; }
        b->p = grown;
        b->cap = cap;
    }
    memcpy(b->p + b->n, s, n);
    b->n += n;
    b->p[b->n] = '\0';
}

/* a record: the tag, then every field as <length>:<bytes>, one line (fields never hold a newline: keys, ids and hashes are checked) */
static void record(Buf *b, const char *tag, int count, ...)
{
    va_list ap;
    char len[24];
    buf_put(b, tag, strlen(tag));
    va_start(ap, count);
    for (int i = 0; i < count; i++) {
        const char *f = va_arg(ap, const char *);
        int w = snprintf(len, sizeof len, " %u:", (unsigned)strlen(f));
        buf_put(b, len, (size_t)w);
        buf_put(b, f, strlen(f));
    }
    va_end(ap);
    buf_put(b, "\n", 1);
}

/* ---- resolving ---- */

typedef struct {
    const MpInput *in;
    MpPlan *plan;
    int *sorted_files[MP_SOURCES_MAX]; /* per source: its files' indices in key order */
    int pos[MP_SOURCES_MAX];           /* per source: its position in the load order (1-based), 0 = not placed */
    char digest[MP_SOURCES_MAX][MP_HEX]; /* per source: the sha256 of its sorted file list (the last tie-break) */
    /* data patches (resolve_data) */
    int data;                          /* a data source is selected */
    int computed;                      /* the values below were computed (the plan carries the data records) */
    int *dref_s, *dref_p, n_dref;      /* every patch (source, index) in canonical order: row, field, load position, serial */
    struct DVal *dvals;
    int n_dvals;
    unsigned char *pristine_used;      /* per input pristine row: read by the plan (serialized) */
    int choice_used[MP_CHOICES_MAX];
} Ctx;

static const MpSource *src(const Ctx *c, int i) { return &c->in->sources[i]; }

static void refuse(Ctx *c, int code, const char *fmt, ...)
{
    va_list ap;
    if (c->plan->code != MP_OK) return; /* the first refusal in canonical order is the one reported */
    c->plan->code = code;
    va_start(ap, fmt);
    vsnprintf(c->plan->refusal, sizeof c->plan->refusal, fmt, ap);
    va_end(ap);
}

static const MpFile *g_sort_files;
static int cmp_file_index(const void *a, const void *b)
{
    const MpFile *x = &g_sort_files[*(const int *)a], *y = &g_sort_files[*(const int *)b];
    int r = strcmp(x->key, y->key);
    if (r) return r;
    r = strcmp(x->sha256, y->sha256);
    return r ? r : (x->size < y->size ? -1 : x->size > y->size);
}

static void source_digest(const Ctx *c, int i, char out[MP_HEX]);
static const MpSource *g_sort_sources;
static int cmp_source_id(const void *a, const void *b)
{
    const MpSource *x = &g_sort_sources[*(const int *)a], *y = &g_sort_sources[*(const int *)b];
    int r = strcmp(x->id, y->id);
    if (r) return r;
    if (x->kind != y->kind) return x->kind - y->kind;
    return strcmp(x->version, y->version);
}

static int find_id(const Ctx *c, const char *id)
{
    for (int i = 0; i < c->in->n_sources; i++)
        if (!strcmp(src(c, i)->id, id)) return i;
    return -1;
}

/* ready-node order: the selection rank, then the kind (legacy, files, textures, rules), then the id in ASCII */
static int before_in_tie(const Ctx *c, int a, int b)
{
    const MpSource *x = src(c, a), *y = src(c, b);
    if (x->rank != y->rank) return x->rank < y->rank;
    if (x->kind != y->kind) return x->kind < y->kind;
    if (strcmp(x->id, y->id)) return strcmp(x->id, y->id) < 0;
    /* only two sources with one id (refused anyway) get here: the plan text must still not depend on the discovery order */
    if (strcmp(x->version, y->version)) return strcmp(x->version, y->version) < 0;
    return strcmp(c->digest[a], c->digest[b]) < 0;
}

/* edge a -> b: a loads before b */
static int edge(const Ctx *c, int a, int b)
{
    const MpSource *x = src(c, a), *y = src(c, b);
    for (int k = 0; k < y->n_requires; k++) if (!strcmp(y->requires[k], x->id)) return 1;
    for (int k = 0; k < y->n_after; k++) if (!strcmp(y->after[k], x->id)) return 1;
    for (int k = 0; k < x->n_before; k++) if (!strcmp(x->before[k], y->id)) return 1;
    return 0;
}

static void topo_sort(Ctx *c)
{
    int n = c->in->n_sources, placed = 0, indeg[MP_SOURCES_MAX];
    for (int b = 0; b < n; b++) {
        indeg[b] = 0;
        for (int a = 0; a < n; a++) if (a != b && edge(c, a, b)) indeg[b]++;
    }
    while (placed < n) {
        int pick = -1;
        for (int i = 0; i < n; i++)
            if (!c->pos[i] && indeg[i] == 0 && (pick < 0 || before_in_tie(c, i, pick))) pick = i;
        if (pick < 0) break;
        c->pos[pick] = ++placed;
        c->plan->order[c->plan->n++] = pick;
        for (int b = 0; b < n; b++) if (!c->pos[b] && b != pick && edge(c, pick, b)) indeg[b]--;
    }
    if (placed < n) {
        /* name the two smallest ids still waiting: they are on (or behind) the cycle */
        int a = -1, b = -1;
        for (int i = 0; i < n; i++) {
            if (c->pos[i]) continue;
            if (a < 0 || strcmp(src(c, i)->id, src(c, a)->id) < 0) { b = a; a = i; }
            else if (b < 0 || strcmp(src(c, i)->id, src(c, b)->id) < 0) b = i;
        }
        refuse(c, MP_ERR_CYCLE, "%s and %s cannot be ordered: their requires / after / before declarations form a cycle", src(c, a)->id,
               b >= 0 ? src(c, b)->id : src(c, a)->id);
        /* place the rest in tie order so that explain still lists everything */
        while (placed < n) {
            int pick = -1;
            for (int i = 0; i < n; i++) if (!c->pos[i] && (pick < 0 || before_in_tie(c, i, pick))) pick = i;
            c->pos[pick] = ++placed;
            c->plan->order[c->plan->n++] = pick;
        }
    }
}

static int is_layer(int kind) { return kind == MP_KIND_LEGACY || kind == MP_KIND_FILES; }

static const MpProviderDef *find_provider(const MpInput *in, const char *id)
{
    for (int i = 0; i < in->n_providers; i++) if (!strcmp(in->providers[i].id, id)) return &in->providers[i];
    return NULL;
}
static const MpDecisionDef *find_decision(const MpInput *in, const char *name)
{
    for (int i = 0; i < in->n_decisions; i++) if (!strcmp(in->decisions[i].name, name)) return &in->decisions[i];
    return NULL;
}
static const MpProductDef *find_product(const MpInput *in, const char *name)
{
    for (int i = 0; i < in->n_products; i++) if (!strcmp(in->products[i].name, name)) return &in->products[i];
    return NULL;
}

static int has_key(const Ctx *c, int s, const char *key)
{
    const MpSource *x = src(c, s);
    int lo = 0, hi = x->n_files;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2, r = strcmp(x->files[c->sorted_files[s][mid]].key, key);
        if (r == 0) return 1;
        if (r < 0) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

/* the rules checks: providers, decisions, two owners of one decision, a file layer replacing an owned product */
typedef struct { Ctx *c; int s; const char *decision; const char *product; int stop; } Walk;

static int check_owned_key(const char *key, void *user)
{
    Walk *w = user;
    Ctx *c = w->c;
    char canon[MP_KEY_MAX];
    if (mp_canonical_key(key, canon, sizeof canon) != 0) return 0;
    for (int k = 0; k < c->plan->n; k++) {
        int f = c->plan->order[k];
        if (!is_layer(src(c, f)->kind) || !has_key(c, f, canon)) continue;
        refuse(c, MP_ERR_PRODUCT,
               "%s (%s) replaces %s as a whole file, but rules package %s owns that product (%s, decision %s of provider %s): an opaque replacement "
               "would bypass it. Remove the file from %s or turn off one of the two",
               src(c, f)->id, mp_kind_name(src(c, f)->kind), canon, src(c, w->s)->id, w->product, w->decision, src(c, w->s)->provider, src(c, f)->id);
        return 1;
    }
    return 0;
}

static int check_owned_product(const char *product, void *user)
{
    Walk *w = user;
    const MpProductDef *p = find_product(w->c->in, product);
    if (p == NULL) return 0;
    w->product = product;
    return list_each(p->keys, check_owned_key, w);
}

static int check_decision(const char *decision, void *user)
{
    Walk *w = user;
    Ctx *c = w->c;
    const MpSource *s = src(c, w->s);
    const MpProviderDef *p = find_provider(c->in, s->provider);
    const MpDecisionDef *d = find_decision(c->in, decision);
    if (p == NULL || d == NULL || !list_has(p->decisions, decision)) {
        refuse(c, MP_ERR_PROVIDER, "rules package %s claims decision %s, which provider %s %s", s->id, decision, s->provider,
               p == NULL ? "is not linked into this build" : "cannot own");
        return 1;
    }
    /* an earlier rules package (load order) owning the same decision */
    for (int k = 0; k < c->plan->n; k++) {
        int o = c->plan->order[k];
        if (o == w->s) break;
        if (src(c, o)->kind == MP_KIND_RULES && list_has(src(c, o)->owns, decision)) {
            refuse(c, MP_ERR_DECISION, "rules packages %s and %s both own decision %s: one owner per decision (turn one off)", src(c, o)->id, s->id,
                   decision);
            return 1;
        }
    }
    w->decision = decision;
    return list_each(d->products, check_owned_product, w);
}

typedef struct { Ctx *c; const char *owner; } CatWalk;
static int cat_product_known(const char *product, void *user)
{
    CatWalk *w = user;
    if (find_product(w->c->in, product) == NULL) {
        refuse(w->c, MP_ERR_INPUT, "catalogue: decision %s names product %s, which the catalogue does not define", w->owner, product);
        return 1;
    }
    return 0;
}
static int cat_key_ok(const char *key, void *user)
{
    CatWalk *w = user;
    char canon[MP_KEY_MAX];
    if (mp_canonical_key(key, canon, sizeof canon) != 0 || strcmp(canon, key) != 0) {
        refuse(w->c, MP_ERR_INPUT, "catalogue: product %s has the key '%s', which is not a canonical product key", w->owner, key);
        return 1;
    }
    return 0;
}

static void check_catalogue(Ctx *c)
{
    const MpInput *in = c->in;
    for (int i = 0; i < in->n_providers; i++)
        for (int j = i + 1; j < in->n_providers; j++)
            if (!strcmp(in->providers[i].id, in->providers[j].id)) refuse(c, MP_ERR_INPUT, "catalogue: provider %s is listed twice", in->providers[i].id);
    for (int i = 0; i < in->n_decisions; i++) {
        CatWalk w = {c, in->decisions[i].name};
        for (int j = i + 1; j < in->n_decisions; j++)
            if (!strcmp(in->decisions[i].name, in->decisions[j].name)) refuse(c, MP_ERR_INPUT, "catalogue: decision %s is listed twice", in->decisions[i].name);
        (void)list_each(in->decisions[i].products, cat_product_known, &w);
    }
    for (int i = 0; i < in->n_products; i++) {
        CatWalk w = {c, in->products[i].name};
        for (int j = i + 1; j < in->n_products; j++)
            if (!strcmp(in->products[i].name, in->products[j].name)) refuse(c, MP_ERR_INPUT, "catalogue: product %s is listed twice", in->products[i].name);
        if (!in->products[i].keys[0]) refuse(c, MP_ERR_INPUT, "catalogue: product %s has no key", in->products[i].name);
        (void)list_each(in->products[i].keys, cat_key_ok, &w);
    }
    for (int i = 0; i < in->n_settings; i++)
        for (int j = i + 1; j < in->n_settings; j++)
            if (!strcmp(in->settings[i].key, in->settings[j].key))
                refuse(c, MP_ERR_INPUT, "setting %s is given twice (%s and %s): one value per setting", in->settings[i].key,
                       strcmp(in->settings[i].value, in->settings[j].value) < 0 ? in->settings[i].value : in->settings[j].value,
                       strcmp(in->settings[i].value, in->settings[j].value) < 0 ? in->settings[j].value : in->settings[i].value);
    /* a source that requires, follows or precedes itself: topo_sort ignores self edges, so refuse them here */
    for (int i = 0; i < in->n_sources; i++) {
        const MpSource *s = &in->sources[i];
        for (int k = 0; k < s->n_requires; k++) if (!strcmp(s->requires[k], s->id)) refuse(c, MP_ERR_CYCLE, "%s requires itself", s->id);
        for (int k = 0; k < s->n_after; k++) if (!strcmp(s->after[k], s->id)) refuse(c, MP_ERR_CYCLE, "%s declares itself after itself", s->id);
        for (int k = 0; k < s->n_before; k++) if (!strcmp(s->before[k], s->id)) refuse(c, MP_ERR_CYCLE, "%s declares itself before itself", s->id);
    }
}

static int sha_equal_everywhere(const Ctx *c, int first, int last, const int *refs_src, const int *refs_file)
{
    for (int k = first + 1; k <= last; k++)
        if (strcmp(src(c, refs_src[k])->files[refs_file[k]].sha256, src(c, refs_src[first])->files[refs_file[first]].sha256)) return 0;
    return 1;
}

/* every (key, source) of the file layers, sorted by key then load position */
typedef struct { int *s, *f, n; } Refs;
static const Ctx *g_refs_ctx;
static const Refs *g_refs;
static int cmp_ref(const void *a, const void *b)
{
    int i = *(const int *)a, j = *(const int *)b;
    const char *ka = src(g_refs_ctx, g_refs->s[i])->files[g_refs->f[i]].key, *kb = src(g_refs_ctx, g_refs->s[j])->files[g_refs->f[j]].key;
    int r = strcmp(ka, kb);
    return r ? r : g_refs_ctx->pos[g_refs->s[i]] - g_refs_ctx->pos[g_refs->s[j]];
}

static void build_refs(Ctx *c, Refs *r)
{
    int total = 0, *perm, *s2, *f2;
    memset(r, 0, sizeof *r);
    for (int i = 0; i < c->in->n_sources; i++) if (is_layer(src(c, i)->kind)) total += src(c, i)->n_files;
    if (total == 0) return;
    r->s = malloc((size_t)total * sizeof(int));
    r->f = malloc((size_t)total * sizeof(int));
    perm = malloc((size_t)total * sizeof(int));
    s2 = malloc((size_t)total * sizeof(int));
    f2 = malloc((size_t)total * sizeof(int));
    if (!r->s || !r->f || !perm || !s2 || !f2) {
        free(r->s); free(r->f); free(perm); free(s2); free(f2);
        memset(r, 0, sizeof *r);
        return;
    }
    for (int i = 0; i < c->in->n_sources; i++)
        if (is_layer(src(c, i)->kind))
            for (int k = 0; k < src(c, i)->n_files; k++) { r->s[r->n] = i; r->f[r->n] = k; r->n++; }
    for (int i = 0; i < r->n; i++) perm[i] = i;
    g_refs_ctx = c;
    g_refs = r;
    qsort(perm, (size_t)r->n, sizeof *perm, cmp_ref);
    for (int i = 0; i < r->n; i++) { s2[i] = r->s[perm[i]]; f2[i] = r->f[perm[i]]; }
    free(r->s); free(r->f); free(perm);
    r->s = s2;
    r->f = f2;
}

static void source_digest(const Ctx *c, int i, char out[MP_HEX])
{
    Buf b = {0};
    const MpSource *s = src(c, i);
    char size[24];
    for (int k = 0; k < s->n_files; k++) {
        const MpFile *f = &s->files[c->sorted_files[i][k]];
        snprintf(size, sizeof size, "%llu", (unsigned long long)f->size);
        record(&b, "file", 3, f->key, size, f->sha256);
    }
    mp_sha256(b.p ? b.p : "", b.n, out);
    free(b.p);
}

/* ---- data patches: the calculus (docs/p3/MODAPI-DATA.md; Agreement B v1 6.1) ---- */

typedef struct DVal {
    int first, last;          /* the group's patches: dref[first..last] */
    const MsField *f;
    int64_t pristine, final;
    int choice;               /* the recorded pick used, or -1 */
    int done;                 /* final is computed (a refusal can stop a group half way) */
} DVal;

static const MpPatch *dpatch(const Ctx *c, int k) { return &src(c, c->dref_s[k])->patches[c->dref_p[k]]; }

static int cmp_dref(const Ctx *c, int a, int b)
{
    const MpPatch *x = dpatch(c, a), *y = dpatch(c, b);
    int r = strcmp(x->row, y->row);
    if (r) return r;
    if ((r = strcmp(x->field, y->field))) return r;
    if (c->pos[c->dref_s[a]] != c->pos[c->dref_s[b]]) return c->pos[c->dref_s[a]] < c->pos[c->dref_s[b]] ? -1 : 1;
    if (x->serial != y->serial) return x->serial < y->serial ? -1 : 1;
    /* two operations with one serial (refused INPUT): the plan text still must not depend on the input's order */
    if (x->op != y->op) return x->op < y->op ? -1 : 1;
    if (x->value != y->value) return x->value < y->value ? -1 : 1;
    if (x->num != y->num) return x->num < y->num ? -1 : 1;
    if (x->den != y->den) return x->den < y->den ? -1 : 1;
    if (x->has_expect != y->has_expect || x->expect != y->expect) return x->has_expect != y->has_expect ? x->has_expect - y->has_expect : (x->expect < y->expect ? -1 : 1);
    if (x->exclusive != y->exclusive) return x->exclusive - y->exclusive;
    return strcmp(x->at, y->at);
}

/* a stable bottom-up merge sort of dref by cmp_dref (no global scratch: the planner stays reentrant here) */
static int sort_drefs(Ctx *c)
{
    int n = c->n_dref, *ts = malloc((size_t)(n ? n : 1) * sizeof(int)), *tp = malloc((size_t)(n ? n : 1) * sizeof(int));
    if (!ts || !tp) { free(ts); free(tp); return -1; }
    for (int w = 1; w < n; w *= 2) {
        for (int lo = 0; lo < n; lo += 2 * w) {
            int mid = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n, i = lo, j = mid, k = lo;
            while (i < mid || j < hi) {
                int take_i = j >= hi || (i < mid && cmp_dref(c, i, j) <= 0);
                int from = take_i ? i++ : j++;
                ts[k] = c->dref_s[from];
                tp[k++] = c->dref_p[from];
            }
        }
        memcpy(c->dref_s, ts, (size_t)n * sizeof(int));
        memcpy(c->dref_p, tp, (size_t)n * sizeof(int));
    }
    free(ts);
    free(tp);
    return 0;
}

static const MsField *find_field(const char *name)
{
    for (size_t i = 0; i < sizeof kMsFields / sizeof kMsFields[0]; i++)
        if (!strcmp(kMsFields[i].field, name) && !strcmp(kMsFields[i].product, "skills.journey")) return &kMsFields[i];
    return NULL;
}

static const MsRow *find_row(const char *key)
{
    for (size_t i = 0; i < sizeof kMsSkillRows / sizeof kMsSkillRows[0]; i++)
        if (!strcmp(kMsSkillRows[i].key, key)) return &kMsSkillRows[i];
    return NULL;
}

static const char *row_class_words(int cls)
{
    switch (cls) {
    case MS_UNNAMED: return "an unnamed row (no text of its own in the retail data: no permanent key yet)";
    case MS_SENTINEL: return "a placeholder or debug row (a sentinel, not a skill)";
    case MS_ALIAS: return "a second name of another id (an alias)";
    case MS_COUNT: return "a count, not an id";
    case MS_RANGE_END: return "a range end (one past the last id), not an id";
    case MS_RANGE_BOUND: return "a range bound of the id enum, not a row key";
    default: return "not an id";
    }
}

/* the pristine value of (row, field): 1 and *v, else 0. A row given twice with different values is refused at the start of resolve_data. */
static int pristine_of(Ctx *c, const char *row, const char *field, int64_t *v)
{
    for (int i = 0; i < c->in->n_pristine; i++)
        if (!strcmp(c->in->pristine[i].row, row) && !strcmp(c->in->pristine[i].field, field)) {
            *v = c->in->pristine[i].value;
            if (c->pristine_used) c->pristine_used[i] = 1;
            return 1;
        }
    return 0;
}

/* the merged value of (row, field): the plan's value when a group resolved it, else pristine */
static int merged_of(Ctx *c, const char *row, const char *field, int64_t *v)
{
    for (int i = 0; i < c->n_dvals; i++)
        if (!strcmp(dpatch(c, c->dvals[i].first)->row, row) && !strcmp(c->dvals[i].f->field, field)) {
            *v = c->dvals[i].final;
            return 1;
        }
    return pristine_of(c, row, field, v);
}

/* "a.mod (set 60 at data/skills.toml:3)" */
static void describe(const Ctx *c, int k, char *out, size_t cap)
{
    const MpPatch *p = dpatch(c, k);
    char val[48];
    if (p->op == MP_OP_SCALE) snprintf(val, sizeof val, "%lld/%lld", (long long)p->num, (long long)p->den);
    else snprintf(val, sizeof val, "%lld", (long long)p->value);
    snprintf(out, cap, "%s (%s %s%s%s)", src(c, c->dref_s[k])->id, mp_op_name(p->op), val, p->at[0] ? " at " : "", p->at);
}

/* every contributor of a group, "; "-joined */
static void describe_all(const Ctx *c, int first, int last, char *out, size_t cap)
{
    size_t used = 0;
    out[0] = '\0';
    for (int k = first; k <= last && used + 1 < cap; k++) {
        char one[256];
        describe(c, k, one, sizeof one);
        int w = snprintf(out + used, cap - used, "%s%s", k > first ? "; " : "", one);
        if (w < 0) break;
        used += (size_t)w < cap - used ? (size_t)w : cap - used - 1;
    }
}

static int64_t gcd64(int64_t a, int64_t b)
{
    if (a < 0) a = -a;
    if (b < 0) b = -b;
    while (b) { int64_t t = a % b; a = b; b = t; }
    return a ? a : 1;
}

/* the conflict set of a group with distinct set values: what a recorded pick is keyed by (REVIEW 6.1 "Choice is consent": schema,
 * scenario, pristine value and the complete normalized set of contributions with their owners and versions) */
static void conflict_digest(const Ctx *c, const DVal *d, char out[MP_HEX])
{
    Buf b = {0};
    char num[32], val[48];
    snprintf(num, sizeof num, "%lld", (long long)d->pristine);
    record(&b, "orpheus-conflict", 6, "1", MS_REV_BINDING, MS_REV_SEMANTIC, c->in->scenario, dpatch(c, d->first)->row, d->f->field);
    record(&b, "pristine", 1, num);
    /* the setters, by owner id then value (a load-order change alone keeps the pick: `after` orders, it never chooses) */
    {
        int idx[MP_PATCHES_MAX], n = 0;
        for (int k = d->first; k <= d->last && n < MP_PATCHES_MAX; k++)
            if (dpatch(c, k)->op == MP_OP_SET) idx[n++] = k;
        for (int i = 1; i < n; i++)
            for (int j = i; j > 0; j--) {
                const MpSource *x = src(c, c->dref_s[idx[j - 1]]), *y = src(c, c->dref_s[idx[j]]);
                int r = strcmp(x->id, y->id);
                if (r < 0 || (r == 0 && dpatch(c, idx[j - 1])->value <= dpatch(c, idx[j])->value)) break;
                int t = idx[j]; idx[j] = idx[j - 1]; idx[j - 1] = t;
            }
        for (int i = 0; i < n; i++) {
            const MpSource *s = src(c, c->dref_s[idx[i]]);
            snprintf(val, sizeof val, "%lld", (long long)dpatch(c, idx[i])->value);
            record(&b, "set", 3, s->id, s->version, val);
        }
    }
    mp_sha256(b.p ? b.p : "", b.n, out);
    free(b.p);
}

/* `after` is never consent (D4 as corrected by DESIGN-v2 9): a setter that loads after every other setter by its own declaration is only
 * the launcher's suggested default. Returns the dref index of that setter, or -1. */
static int suggested_setter(const Ctx *c, const DVal *d)
{
    int best = -1;
    for (int k = d->first; k <= d->last; k++) {
        const MpSource *s = src(c, c->dref_s[k]);
        int all = dpatch(c, k)->op == MP_OP_SET;
        for (int o = d->first; o <= d->last && all; o++) {
            const MpSource *t = src(c, c->dref_s[o]);
            int declared = 0;
            if (dpatch(c, o)->op != MP_OP_SET || t == s) continue;
            for (int r = 0; r < s->n_after; r++) if (!strcmp(s->after[r], t->id)) declared = 1;
            for (int r = 0; r < s->n_requires; r++) if (!strcmp(s->requires[r], t->id)) declared = 1;
            for (int r = 0; r < t->n_before; r++) if (!strcmp(t->before[r], s->id)) declared = 1;
            all = declared;
        }
        if (all) best = k;
    }
    return best;
}

/* evaluates one condition list ("EffectKind in 8,9;Flags has 0x2") on a merged row: 1 holds, 0 not, -1 an input missing (*missing) */
static int when_holds(Ctx *c, const char *row, const char *when, char *missing, size_t mcap)
{
    char buf[256], *next;
    copy(buf, sizeof buf, when);
    for (char *cond = buf; cond; cond = next) {
        char field[MP_FIELD_MAX], verb[8], list[160];
        next = strchr(cond, ';');
        if (next) *next++ = '\0';
        int64_t v;
        int hit = 0;
        if (sscanf(cond, "%31s %7s %159s", field, verb, list) != 3) return 0;
        if (!merged_of(c, row, field, &v)) {
            copy(missing, mcap, field);
            return -1;
        }
        if (!strcmp(verb, "has")) hit = (v & strtoll(list, NULL, 0)) != 0;
        else {
            for (char *p = list; *p;) {
                char *e;
                long long x = strtoll(p, &e, 0);
                if (e == p) break;
                if (x == v) hit = 1;
                p = *e == ',' ? e + 1 : e;
            }
        }
        if (!hit) return 0;
    }
    return 1;
}

static void resolve_data(Ctx *c)
{
    const MpInput *in = c->in;
    int first_data = -1, total = 0;

    for (int k = 0; k < c->plan->n; k++) {
        const MpSource *s = src(c, c->plan->order[k]);
        if (s->kind != MP_KIND_DATA) continue;
        if (first_data < 0) first_data = c->plan->order[k];
        total += s->n_patches;
    }
    if (first_data < 0) return;
    c->data = 1;
    if (!in->data_planning) {
        refuse(c, MP_ERR_UNAVAILABLE, "data package %s: data patches are not available in this build (planning only: the publisher that arms them is "
               "lane A3). Plan it with `limit data=1` (orpheus-mods plan --input) to see the result; nothing is armed", src(c, first_data)->id);
        return;
    }
    if (strcmp(in->scenario, "journey")) {
        refuse(c, MP_ERR_UNAVAILABLE, "data package %s: scenario %s has no data schema in this build (Journey only: Journey and The Answer are "
               "not substitutes, Agreement B v1 item 4)", src(c, first_data)->id, in->scenario);
        return;
    }
    if (in->data_schema[0] && strcmp(in->data_schema, MS_SCHEMA_SHA256)) {
        refuse(c, MP_ERR_DATA_STALE, "data package %s was checked against data schema %.16s..., this build has %.16s... (decomp pin %.12s): check it "
               "again", src(c, first_data)->id, in->data_schema, MS_SCHEMA_SHA256, MS_DECOMP_PIN);
        return;
    }
    if (total > MP_PATCHES_MAX) {
        refuse(c, MP_ERR_LIMIT, "%d data patches selected; at most %d per plan", total, MP_PATCHES_MAX);
        return;
    }
    /* the pristine rows: one value each */
    for (int i = 0; i < in->n_pristine; i++)
        for (int j = i + 1; j < in->n_pristine; j++)
            if (!strcmp(in->pristine[i].row, in->pristine[j].row) && !strcmp(in->pristine[i].field, in->pristine[j].field) &&
                in->pristine[i].value != in->pristine[j].value) {
                refuse(c, MP_ERR_INPUT, "two pristine values of %s %s (%lld and %lld)", in->pristine[i].row, in->pristine[i].field,
                       (long long)in->pristine[i].value, (long long)in->pristine[j].value);
                return;
            }
    c->pristine_used = calloc((size_t)(in->n_pristine ? in->n_pristine : 1), 1);
    c->dref_s = malloc((size_t)(total ? total : 1) * sizeof(int));
    c->dref_p = malloc((size_t)(total ? total : 1) * sizeof(int));
    c->dvals = malloc((size_t)(total ? total : 1) * sizeof(DVal));
    if (!c->pristine_used || !c->dref_s || !c->dref_p || !c->dvals) {
        refuse(c, MP_ERR_LIMIT, "out of memory");
        return;
    }
    /* 1. every patch on its own, sources in load order, patches by serial (the refusal does not depend on the input's order) */
    for (int k = 0; k < c->plan->n; k++) {
        int si = c->plan->order[k];
        const MpSource *s = src(c, si);
        if (s->kind != MP_KIND_DATA) continue;
        for (int a = 0; a < s->n_patches; a++)
            for (int b2 = a + 1; b2 < s->n_patches; b2++)
                if (s->patches[a].serial == s->patches[b2].serial)
                    refuse(c, MP_ERR_INPUT, "data package %s has two operations with serial %u (%s %s and %s %s): every operation needs its own", s->id,
                           (unsigned)s->patches[a].serial, s->patches[a].row, s->patches[a].field, s->patches[b2].row, s->patches[b2].field);
        for (int a = 0; a < s->n_patches; a++) {
            c->dref_s[c->n_dref] = si;
            c->dref_p[c->n_dref++] = a;
        }
    }
    if (sort_drefs(c) != 0) {
        refuse(c, MP_ERR_LIMIT, "out of memory");
        return;
    }
    for (int k = 0; k < c->n_dref; k++) {
        const MpPatch *p = dpatch(c, k);
        const MpSource *s = src(c, c->dref_s[k]);
        const MsRow *row;
        const MsField *f;
        char who[256];
        describe(c, k, who, sizeof who);
        if (!strncmp(p->row, "new:", 4) || !strncmp(p->row, "new/", 4)) {
            refuse(c, MP_ERR_UNAVAILABLE, "%s adds a new row %s: new rows aren't available in this Orpheus (zero allocatable until lane F8 attests a "
                   "compatible set of free ids)", who, p->row);
            continue;
        }
        if (strncmp(p->row, "skill/", 6)) {
            refuse(c, MP_ERR_DATA_KEY, "%s: %s is not a row of a writable table in this schema (Data.Skills only: skill/<key>)", who, p->row);
            continue;
        }
        if ((row = find_row(p->row)) == NULL) {
            refuse(c, MP_ERR_DATA_KEY, "%s: there is no skill %s in this schema (keys are the permanent skill keys, e.g. skill/agi)", who, p->row);
            continue;
        }
        if (row->cls != MS_ID && row->cls != MS_DUP_TEXT) {
            refuse(c, MP_ERR_DATA_KEY, "%s: %s (%s) is %s", who, p->row, row->name, row_class_words(row->cls));
            continue;
        }
        if ((f = find_field(p->field)) == NULL) {
            refuse(c, MP_ERR_DATA_KEY, "%s: skills have no field %s in this schema", who, p->field);
            continue;
        }
        if (!f->writable) {
            refuse(c, MP_ERR_DATA_KEY, "%s: %s %s is read-only in this build (%s has no exposure row yet)", who, p->row, f->field, f->member);
            continue;
        }
        if (row->id >= MS_SKILL_ROWS) {
            refuse(c, MP_ERR_DATA_KEY, "%s: %s (id %#x) has no SKILL #1 row (ids from %#x are passives: attributes and a name only), so no %s", who,
                   p->row, (unsigned)row->id, (unsigned)MS_SKILL_ROWS, f->field);
            continue;
        }
        if (p->op == MP_OP_SCALE && p->den == 0) {
            refuse(c, MP_ERR_DATA_VALUE, "%s: a scale with a zero denominator", who);
            continue;
        }
        if ((p->op == MP_OP_SET || p->op == MP_OP_ATLEAST || p->op == MP_OP_ATMOST) && (p->value < f->lo || p->value > f->hi)) {
            refuse(c, MP_ERR_DATA_VALUE, "%s: %s %s must be between %lld and %lld", who, p->row, f->field, f->lo, f->hi);
            continue;
        }
        if (p->op == MP_OP_ADD && (p->value < f->lo - f->hi || p->value > f->hi - f->lo)) {
            refuse(c, MP_ERR_DATA_VALUE, "%s: an add of %lld is wider than the field's whole range %lld..%lld", who, (long long)p->value, f->lo, f->hi);
            continue;
        }
        (void)s;
    }
    if (c->plan->code != MP_OK) return;
    /* 2. per (row, field): D4 set -> exact product of the scales, one truncation -> exact sum of the adds -> clamps -> schema range */
    for (int a = 0; a < c->n_dref;) {
        int e = a;
        DVal *d = &c->dvals[c->n_dvals];
        const MpPatch *p0 = dpatch(c, a);
        int64_t base, num = 1, den = 1, sum = 0, lo = INT64_MIN, hi = INT64_MAX, v;
        int n_sets = 0, lo_k = -1, hi_k = -1, set_k = -1, owners = 0, exclusive = -1;
        char all[1024];

        while (e + 1 < c->n_dref && !strcmp(dpatch(c, e + 1)->row, p0->row) && !strcmp(dpatch(c, e + 1)->field, p0->field)) e++;
        memset(d, 0, sizeof *d);
        d->first = a;
        d->last = e;
        d->f = find_field(p0->field);
        d->choice = -1;
        describe_all(c, a, e, all, sizeof all);
        if (!pristine_of(c, p0->row, p0->field, &d->pristine)) {
            refuse(c, MP_ERR_INPUT, "no pristine value of %s %s: the planner computes only from the pristine data (the gate reads it at prepare)", p0->row,
                   p0->field);
            return;
        }
        c->n_dvals++;
        for (int k = a; k <= e; k++) {
            const MpPatch *p = dpatch(c, k);
            if (k == a || c->dref_s[k] != c->dref_s[k - 1]) owners++;
            if (p->exclusive && exclusive < 0) exclusive = k;
            if (p->has_expect && p->expect != d->pristine) {
                char who[256];
                describe(c, k, who, sizeof who);
                refuse(c, MP_ERR_DATA_STALE, "%s expects %s %s to be %lld in the pristine data, but it is %lld: the package was made for other data", who,
                       p->row, p->field, (long long)p->expect, (long long)d->pristine);
                return;
            }
            if (p->op != MP_OP_SET) continue;
            /* one package setting one field to two values is its own mistake, not a choice for the player */
            for (int o = a; o < k; o++)
                if (c->dref_s[o] == c->dref_s[k] && dpatch(c, o)->op == MP_OP_SET && dpatch(c, o)->value != p->value) {
                    char x[256], y[256];
                    describe(c, o, x, sizeof x);
                    describe(c, k, y, sizeof y);
                    refuse(c, MP_ERR_INPUT, "%s and %s: one package sets %s %s to two values", x, y, p->row, p->field);
                    return;
                }
            if (set_k < 0 || dpatch(c, set_k)->value != p->value) {
                int seen = 0;
                for (int o = a; o < k; o++) if (dpatch(c, o)->op == MP_OP_SET && dpatch(c, o)->value == p->value) seen = 1;
                if (!seen) n_sets++;
            }
            if (set_k < 0) set_k = k;
        }
        if (exclusive >= 0 && owners > 1) {
            char x[256];
            describe(c, exclusive, x, sizeof x);
            snprintf(c->plan->conflict_row, sizeof c->plan->conflict_row, "%s", p0->row);
            snprintf(c->plan->conflict_field, sizeof c->plan->conflict_field, "%s", p0->field);
            refuse(c, MP_ERR_FIELD, "%s %s: %s is an inseparable (exclusive) change, and other packages change the same field: %s. Turn one off "
                   "(an exclusive change has one owner; no pick splits it)", p0->row, p0->field, x, all);
            return;
        }
        if (n_sets > 1) {
            char digest[MP_HEX];
            int pick = -1, stale = -1;
            conflict_digest(c, d, digest);
            for (int i = 0; i < in->n_choices; i++) {
                if (strcmp(in->choices[i].row, p0->row) || strcmp(in->choices[i].field, p0->field)) continue;
                if (strcmp(in->choices[i].digest, digest)) { stale = i; continue; }
                for (int k = a; k <= e; k++)
                    if (dpatch(c, k)->op == MP_OP_SET && !strcmp(src(c, c->dref_s[k])->id, in->choices[i].owner)) { pick = k; break; }
                if (pick < 0) {
                    refuse(c, MP_ERR_INPUT, "the recorded pick for %s %s names %s, which sets no value there", p0->row, p0->field, in->choices[i].owner);
                    return;
                }
                d->choice = i;
                c->choice_used[i] = 1;
                break;
            }
            if (pick < 0) {
                int sug = suggested_setter(c, d);
                char hint[320] = "";
                if (sug >= 0) {
                    int w = snprintf(hint, sizeof hint, "; %s loads after the others by its own declaration: that orders them, it does not choose; the "
                                     "launcher suggests its value", src(c, c->dref_s[sug])->id);
                    (void)w;
                }
                snprintf(c->plan->conflict_row, sizeof c->plan->conflict_row, "%s", p0->row);
                snprintf(c->plan->conflict_field, sizeof c->plan->conflict_field, "%s", p0->field);
                memcpy(c->plan->conflict_digest, digest, MP_HEX);
                refuse(c, MP_ERR_FIELD, "%s %s (pristine %lld): %d packages set different values: %s. Pick one value (the pick is recorded for exactly "
                       "this set, conflict %.16s)%s%s", p0->row, p0->field, (long long)d->pristine, n_sets, all, digest,
                       stale >= 0 ? "; the recorded pick was for another set of contributions (a package, a version or a value changed): pick "
                                    "again" : "", hint);
                return;
            }
            set_k = pick;
        }
        base = set_k >= 0 ? dpatch(c, set_k)->value : d->pristine;
        for (int k = a; k <= e; k++) {
            const MpPatch *p = dpatch(c, k);
            if (p->op == MP_OP_SCALE) {
                int64_t g, n2 = p->num, d2 = p->den;
                if (d2 < 0) { n2 = -n2; d2 = -d2; }
                g = gcd64(num, d2); num /= g; d2 /= g;
                g = gcd64(n2, den); n2 /= g; den /= g;
                if (__builtin_mul_overflow(num, n2, &num) || __builtin_mul_overflow(den, d2, &den)) {
                    refuse(c, MP_ERR_DATA_VALUE, "%s %s: the scales multiply beyond the exact range: %s", p0->row, p0->field, all);
                    return;
                }
            } else if (p->op == MP_OP_ADD) {
                if (__builtin_add_overflow(sum, p->value, &sum)) {
                    refuse(c, MP_ERR_DATA_VALUE, "%s %s: the adds overflow: %s", p0->row, p0->field, all);
                    return;
                }
            } else if (p->op == MP_OP_ATLEAST && (lo_k < 0 || p->value > lo)) {
                lo = p->value;
                lo_k = k;
            } else if (p->op == MP_OP_ATMOST && (hi_k < 0 || p->value < hi)) {
                hi = p->value;
                hi_k = k;
            }
        }
        if (lo_k >= 0 && hi_k >= 0 && lo > hi) {
            char x[256], y[256];
            describe(c, lo_k, x, sizeof x);
            describe(c, hi_k, y, sizeof y);
            refuse(c, MP_ERR_DATA_VALUE, "%s %s: the bounds cross: %s asks at least %lld, %s at most %lld", p0->row, p0->field, x, (long long)lo, y,
                   (long long)hi);
            return;
        }
        /* one truncation toward zero at the end of the product (C division truncates toward zero; never -0 for integers) */
        if (__builtin_mul_overflow(base, num, &v)) {
            refuse(c, MP_ERR_DATA_VALUE, "%s %s: %lld x %lld/%lld overflows: %s", p0->row, p0->field, (long long)base, (long long)num, (long long)den, all);
            return;
        }
        v /= den;
        if (__builtin_add_overflow(v, sum, &v)) {
            refuse(c, MP_ERR_DATA_VALUE, "%s %s: the adds overflow: %s", p0->row, p0->field, all);
            return;
        }
        if (lo_k >= 0 && v < lo) v = lo;
        if (hi_k >= 0 && v > hi) v = hi;
        if (v < d->f->lo || v > d->f->hi) {
            refuse(c, MP_ERR_DATA_VALUE, "%s %s would be %lld, outside %lld..%lld (the field's range): %s", p0->row, p0->field, (long long)v, d->f->lo,
                   d->f->hi, all);
            return;
        }
        d->final = v;
        d->done = 1;
        c->plan->data_values++;
        if (v != d->pristine) c->plan->data_changed++;
        a = e + 1;
    }
    /* 3. the cross-field constraints, on the merged rows */
    for (int i = 0; i < c->n_dvals; i++) {
        const DVal *d = &c->dvals[i];
        const char *row = dpatch(c, d->first)->row;
        for (size_t k = 0; k < sizeof kMsConstraints / sizeof kMsConstraints[0]; k++) {
            const MsConstraint *m = &kMsConstraints[k];
            char missing[MP_FIELD_MAX] = "", all[1024];
            int holds, bad = 0;
            long long rlo = 0, rhi = 0, cls = 0;
            if (strcmp(m->field, d->f->field)) continue;
            holds = when_holds(c, row, m->when, missing, sizeof missing);
            if (holds < 0) {
                refuse(c, MP_ERR_INPUT, "constraint %s of %s %s needs the pristine %s of %s: the planner never guesses a row", m->id, row, d->f->field,
                       missing, row);
                return;
            }
            if (!holds) continue;
            if (sscanf(m->rule, "range %lld..%lld", &rlo, &rhi) == 2) bad = d->final < rlo || d->final > rhi;
            else if (!strcmp(m->rule, "unchanged")) bad = d->final != d->pristine;
            else if (sscanf(m->rule, "sameclass %lld", &cls) == 1) bad = (d->final == cls) != (d->pristine == cls);
            if (!bad) continue;
            describe_all(c, d->first, d->last, all, sizeof all);
            refuse(c, MP_ERR_DATA_SEMANTIC, "%s %s would be %lld (pristine %lld), which breaks constraint %s (when %s: %s): %s", row, d->f->field,
                   (long long)d->final, (long long)d->pristine, m->id, m->when, m->rule, all);
            return;
        }
    }
    c->computed = 1;
}

static void free_data(Ctx *c)
{
    free(c->dref_s);
    free(c->dref_p);
    free(c->dvals);
    free(c->pristine_used);
    c->dref_s = c->dref_p = NULL;
    c->dvals = NULL;
    c->pristine_used = NULL;
    c->n_dref = c->n_dvals = 0;
}

/* the data records of the canonical texts (only when a data source is selected: other plans keep their bytes). The content closure has the
 * schema, the normalized operations and the resolved values; the full plan adds the source lines (support text). */
static void serialize_data(Ctx *c, const int *ordinals, int closure, Buf *b)
{
    char ord[24], ser[24], val[48], num[32], num2[32];
    if (!c->data) return;
    snprintf(num, sizeof num, "%d", MP_DATA_FORMAT);
    record(b, "data", 3, num, MS_SCHEMA_SHA256, c->in->scenario);
    for (int k = 0; k < c->n_dref; k++) {
        const MpPatch *p = dpatch(c, k);
        snprintf(ord, sizeof ord, "%d", ordinals[c->dref_s[k]]);
        snprintf(ser, sizeof ser, "%u", (unsigned)p->serial);
        if (p->op == MP_OP_SCALE) snprintf(val, sizeof val, "%lld/%lld", (long long)p->num, (long long)p->den);
        else snprintf(val, sizeof val, "%lld", (long long)p->value);
        if (p->has_expect) snprintf(num2, sizeof num2, "%lld", (long long)p->expect);
        else copy(num2, sizeof num2, "-");
        record(b, "patch", 8, ord, ser, p->row, p->field, mp_op_name(p->op), val, num2, p->exclusive ? "exclusive" : "-");
        if (!closure && p->at[0]) record(b, "at", 3, ord, ser, p->at);
    }
    if (!c->computed) return;
    for (int i = 0; i < c->in->n_pristine; i++) {
        /* the pristine values the plan read, in (row, field) order */
        int best = -1;
        for (int j = 0; j < c->in->n_pristine; j++) {
            if (!c->pristine_used[j] || c->pristine_used[j] == 2) continue;
            if (best < 0 || strcmp(c->in->pristine[j].row, c->in->pristine[best].row) < 0 ||
                (!strcmp(c->in->pristine[j].row, c->in->pristine[best].row) && strcmp(c->in->pristine[j].field, c->in->pristine[best].field) < 0))
                best = j;
        }
        if (best < 0) break;
        c->pristine_used[best] = 2;
        snprintf(val, sizeof val, "%lld", (long long)c->in->pristine[best].value);
        record(b, "pristine", 3, c->in->pristine[best].row, c->in->pristine[best].field, val);
    }
    for (int i = 0; i < c->in->n_pristine; i++) if (c->pristine_used[i] == 2) c->pristine_used[i] = 1; /* the second text needs them again */
    for (int i = 0; i < c->n_dvals; i++) {
        const DVal *d = &c->dvals[i];
        char list[512];
        size_t used = 0;
        list[0] = '\0';
        for (int k = d->first; k <= d->last; k++) {
            int w;
            if (k > d->first && c->dref_s[k] == c->dref_s[k - 1]) continue;
            w = snprintf(list + used, sizeof list - used, "%s%d", used ? "," : "", ordinals[c->dref_s[k]]);
            if (w > 0 && used + (size_t)w < sizeof list) used += (size_t)w;
        }
        snprintf(num, sizeof num, "%lld", (long long)d->pristine);
        snprintf(num2, sizeof num2, "%lld", (long long)d->final);
        record(b, "value", 5, dpatch(c, d->first)->row, d->f->field, num, num2, list);
        if (d->choice >= 0) {
            const MpChoice *ch = &c->in->choices[d->choice];
            record(b, "choice", 4, ch->row, ch->field, ch->digest, ch->owner);
        }
    }
}

/* key, then value, then class: a total order (a duplicate key is refused, but the refused plan's text must not depend on qsort either) */
static int cmp_setting(const void *a, const void *b)
{
    const MpSetting *x = a, *y = b;
    int r = strcmp(x->key, y->key);
    if (r == 0) r = strcmp(x->value, y->value);
    return r ? r : x->cosmetic - y->cosmetic;
}

/* the canonical text; closure = 1: the content/rules closure (no presentation-only source or setting, no mode) */
static void serialize(Ctx *c, const Refs *refs, int closure, Buf *b)
{
    const MpInput *in = c->in;
    MpSetting settings[MP_SETTINGS_MAX];
    char num[24], num2[24], ord[24], digest[MP_HEX], list[512];
    int ordinal = 0, ordinals[MP_SOURCES_MAX];

    record(b, closure ? "orpheus-content-closure" : "orpheus-launch-plan", 1, "1");
    if (!closure) record(b, "mode", 1, mp_mode_name(c->plan->mode));
    record(b, "disc", 2, in->disc_id, in->disc_sha256);
    memcpy(settings, in->settings, sizeof settings);
    qsort(settings, (size_t)in->n_settings, sizeof settings[0], cmp_setting);
    for (int i = 0; i < in->n_settings; i++)
        if (!closure || !settings[i].cosmetic) record(b, "setting", 3, settings[i].key, settings[i].value, settings[i].cosmetic ? "cosmetic" : "gameplay");
    for (int k = 0; k < c->plan->n; k++) ordinals[c->plan->order[k]] = 0;
    for (int k = 0; k < c->plan->n; k++) {
        int i = c->plan->order[k];
        const MpSource *s = src(c, i);
        if (closure && s->kind == MP_KIND_TEXTURES) continue; /* presentation only: a texture update does not strand a save */
        ordinals[i] = ++ordinal;
        snprintf(ord, sizeof ord, "%d", ordinal);
        snprintf(num, sizeof num, "%d", s->n_files);
        source_digest(c, i, digest);
        record(b, "source", 5, ord, mp_kind_name(s->kind), s->id, s->version, num);
        record(b, "digest", 2, ord, digest);
        if (s->kind == MP_KIND_RULES) {
            char owns[256], observes[256];
            list_sorted(s->owns, owns, sizeof owns);
            list_sorted(s->observes, observes, sizeof observes);
            record(b, "rules", 5, ord, s->provider, owns, observes, s->package_sha256);
        }
        {
            static const char *const fields[] = {"requires", "incompatible", "after", "before"};
            const char (*lists[4])[MP_ID_MAX] = {s->requires, s->incompatible, s->after, s->before};
            const int counts[4] = {s->n_requires, s->n_incompatible, s->n_after, s->n_before};
            for (int f = 0; f < 4; f++) {
                size_t used = 0;
                list[0] = '\0';
                for (int k2 = 0; k2 < counts[f]; k2++) {
                    int w = snprintf(list + used, sizeof list - used, "%s%s", used ? "," : "", lists[f][k2]);
                    if (w > 0 && used + (size_t)w < sizeof list) used += (size_t)w;
                }
                if (counts[f]) {
                    char sorted[512];
                    list_sorted(list, sorted, sizeof sorted);
                    record(b, fields[f], 2, ord, sorted);
                }
            }
        }
    }
    /* the files, per source in load order, each source's in key order */
    for (int k = 0; k < c->plan->n; k++) {
        int i = c->plan->order[k];
        const MpSource *s = src(c, i);
        if (!ordinals[i] || s->n_files == 0) continue;
        snprintf(ord, sizeof ord, "%d", ordinals[i]);
        for (int f = 0; f < s->n_files; f++) {
            const MpFile *file = &s->files[c->sorted_files[i][f]];
            snprintf(num, sizeof num, "%llu", (unsigned long long)file->size);
            record(b, "file", 4, ord, file->key, num, file->sha256);
        }
    }
    /* the winner of every file more than one layer has */
    for (int a = 0; a < refs->n;) {
        int e = a;
        while (e + 1 < refs->n && !strcmp(src(c, refs->s[e + 1])->files[refs->f[e + 1]].key, src(c, refs->s[a])->files[refs->f[a]].key)) e++;
        if (e > a) {
            snprintf(ord, sizeof ord, "%d", ordinals[refs->s[e]]);
            snprintf(num2, sizeof num2, "%d", e - a + 1);
            record(b, "winner", 3, src(c, refs->s[a])->files[refs->f[a]].key, ord, num2);
        }
        a = e + 1;
    }
    serialize_data(c, ordinals, closure, b);
    record(b, "end", 0);
}

int mp_resolve(const MpInput *in, MpPlan *plan)
{
    Ctx c;
    Refs refs;
    int byid[MP_SOURCES_MAX], n = in->n_sources;
    Buf full = {0}, clos = {0};

    memset(plan, 0, sizeof *plan);
    memset(&c, 0, sizeof c);
    c.in = in;
    c.plan = plan;
    if (n > MP_SOURCES_MAX) {
        plan->code = MP_ERR_LIMIT;
        snprintf(plan->refusal, sizeof plan->refusal, "%d sources selected; at most %d", n, MP_SOURCES_MAX);
        return plan->code;
    }
    for (int i = 0; i < n; i++) {
        const MpSource *s = src(&c, i);
        c.sorted_files[i] = malloc((size_t)(s->n_files ? s->n_files : 1) * sizeof(int));
        if (c.sorted_files[i] == NULL) {
            for (int k = 0; k < i; k++) free(c.sorted_files[k]);
            plan->code = MP_ERR_LIMIT;
            snprintf(plan->refusal, sizeof plan->refusal, "out of memory");
            return plan->code;
        }
        for (int k = 0; k < s->n_files; k++) c.sorted_files[i][k] = k;
        g_sort_files = s->files;
        if (s->n_files > 1) qsort(c.sorted_files[i], (size_t)s->n_files, sizeof(int), cmp_file_index);
        byid[i] = i;
    }
    for (int i = 0; i < n; i++) source_digest(&c, i, c.digest[i]);
    g_sort_sources = in->sources;
    qsort(byid, (size_t)n, sizeof byid[0], cmp_source_id);

    /* 0. the catalogue and the settings: an unresolvable product or alias row, a duplicate row or setting is refused, never skipped
     * (stage-0 review 5 item 4) */
    check_catalogue(&c);
    /* 1. the sources themselves, in id order */
    for (int k = 0; k < n; k++) {
        const MpSource *s = src(&c, byid[k]);
        if (s->kind < MP_KIND_LEGACY || s->kind > MP_KIND_DATA || mp_check_id(s->id) != 0)
            refuse(&c, MP_ERR_INPUT, "source '%s': not a valid id or kind", s->id);
        else if (s->malformed)
            refuse(&c, MP_ERR_INPUT, "%s: %d file names are not game paths (the first: '%s')", s->id, s->malformed, s->malformed_key);
        if (k > 0 && !strcmp(s->id, src(&c, byid[k - 1])->id))
            refuse(&c, MP_ERR_DUPLICATE_ID, "two selected sources are both %s (%s %s and %s %s): one version per id", s->id,
                   mp_kind_name(src(&c, byid[k - 1])->kind), src(&c, byid[k - 1])->version, mp_kind_name(s->kind), s->version);
        for (int f = 1; f < s->n_files; f++) {
            const char *a = s->files[c.sorted_files[byid[k]][f - 1]].key, *b = s->files[c.sorted_files[byid[k]][f]].key;
            if (!strcmp(a, b)) {
                refuse(&c, MP_ERR_ALIAS, "%s has two files that are one product %s (names that differ only in case, separators or container spelling)",
                       s->id, a);
                break;
            }
        }
    }
    /* 2. how many of each kind this build can arm */
    {
        int counts[5] = {0}, first[5] = {-1, -1, -1, -1, -1}, second[5] = {-1, -1, -1, -1, -1};
        for (int k = 0; k < n; k++) {
            int kind = src(&c, byid[k])->kind;
            if (kind < 1 || kind > 4) continue;
            if (counts[kind] == 0) first[kind] = byid[k];
            else if (counts[kind] == 1) second[kind] = byid[k];
            counts[kind]++;
        }
        if (in->max_legacy && counts[MP_KIND_LEGACY] > in->max_legacy)
            refuse(&c, MP_ERR_LEGACY, "%s and %s are both trusted external builds (legacy); one at a time", src(&c, first[1])->id, src(&c, second[1])->id);
        if (in->max_textures && counts[MP_KIND_TEXTURES] > in->max_textures)
            refuse(&c, MP_ERR_TEXTURES, "%s and %s are both texture packs; this build plays one pack folder", src(&c, first[3])->id, src(&c, second[3])->id);
        if (in->max_rules && counts[MP_KIND_RULES] > in->max_rules)
            refuse(&c, MP_ERR_RULES, "%s and %s are both rules packages; this build (mod ABI 0) arms one at a time", src(&c, first[4])->id,
                   src(&c, second[4])->id);
    }
    /* 3. requirements and incompatibilities, in id order */
    for (int k = 0; k < n; k++) {
        const MpSource *s = src(&c, byid[k]);
        for (int r = 0; r < s->n_requires; r++)
            if (find_id(&c, s->requires[r]) < 0) refuse(&c, MP_ERR_MISSING, "%s requires %s, which is not selected", s->id, s->requires[r]);
        for (int r = 0; r < s->n_incompatible; r++)
            if (find_id(&c, s->incompatible[r]) >= 0)
                refuse(&c, MP_ERR_INCOMPATIBLE, "%s declares itself incompatible with %s, and both are selected", s->id, s->incompatible[r]);
    }
    /* 4. the load order */
    topo_sort(&c);
    plan->mode = MP_MODE_OFF;
    for (int i = 0; i < n; i++) {
        if (src(&c, i)->kind == MP_KIND_LEGACY) plan->mode = MP_MODE_LEGACY;
        else if (plan->mode == MP_MODE_OFF) plan->mode = MP_MODE_CHECKED;
    }
    /* 5. rules: providers, decisions, owners, owned products (in load order) */
    for (int k = 0; k < plan->n; k++) {
        int i = plan->order[k];
        const MpSource *s = src(&c, i);
        Walk w;
        if (s->kind != MP_KIND_RULES) continue;
        if (find_provider(in, s->provider) == NULL) {
            refuse(&c, MP_ERR_PROVIDER, "rules package %s names provider %s, which is not linked into this build", s->id, s->provider);
            continue;
        }
        {
            const MpProviderDef *p = find_provider(in, s->provider);
            char bad[64];
            if (p->fixture && !in->allow_fixtures) {
                refuse(&c, MP_ERR_PROVIDER, "rules package %s names provider %s, a test fixture, not a mod: a player run never admits it", s->id,
                       s->provider);
                continue;
            }
            /* check = arm: an observer the provider does not take is refused here, as the host refuses it at boot */
            if (first_missing(s->observes, p->events, bad, sizeof bad)) {
                refuse(&c, MP_ERR_PROVIDER, "rules package %s observes %s, which provider %s does not take", s->id, bad, s->provider);
                continue;
            }
        }
        memset(&w, 0, sizeof w);
        w.c = &c;
        w.s = i;
        (void)list_each(s->owns, check_decision, &w);
    }
    /* 6. data patches: the calculus per (row, field) from the pristine values, then the cross-field constraints */
    resolve_data(&c);
    /* 7. the shared files and the canonical texts */
    build_refs(&c, &refs);
    for (int a = 0; a < refs.n;) {
        int e = a;
        while (e + 1 < refs.n && !strcmp(src(&c, refs.s[e + 1])->files[refs.f[e + 1]].key, src(&c, refs.s[a])->files[refs.f[a]].key)) e++;
        if (e > a) {
            plan->shared_keys++;
            if (sha_equal_everywhere(&c, a, e, refs.s, refs.f)) plan->identical_keys++;
        }
        a = e + 1;
    }
    serialize(&c, &refs, 0, &full);
    serialize(&c, &refs, 1, &clos);
    if (full.failed || clos.failed) {
        free(full.p);
        free(clos.p);
        full.p = clos.p = NULL;
        full.n = clos.n = 0;
        refuse(&c, MP_ERR_LIMIT, "out of memory");
    }
    plan->canonical = full.p;
    plan->canonical_len = full.n;
    plan->closure = clos.p;
    plan->closure_len = clos.n;
    mp_sha256(full.p ? full.p : "", full.n, plan->plan_sha256);
    mp_sha256(clos.p ? clos.p : "", clos.n, plan->content_sha256);
    if (in->lock[0] && strcmp(in->lock, plan->plan_sha256) != 0)
        refuse(&c, MP_ERR_LOCK, "the selection was locked to plan %.16s..., but it resolves to %.16s... now (a package or file changed): review "
               "`plan --explain` and lock again", in->lock, plan->plan_sha256);
    free(refs.s);
    free(refs.f);
    free_data(&c);
    for (int i = 0; i < n; i++) free(c.sorted_files[i]);
    return plan->code;
}

void mp_plan_free(MpPlan *plan)
{
    free(plan->canonical);
    free(plan->closure);
    plan->canonical = plan->closure = NULL;
}

/* ---- explain ---- */

static const char *kind_words(int kind)
{
    switch (kind) {
    case MP_KIND_LEGACY: return "trusted external build (legacy: its own sources and their conflicts are not visible)";
    case MP_KIND_FILES: return "whole-file package";
    case MP_KIND_TEXTURES: return "texture pack (presentation only: not in the content hash)";
    case MP_KIND_RULES: return "rules package";
    case MP_KIND_DATA: return "data package (typed patches, merged per field from the pristine data)";
    default: return "?";
    }
}

void mp_explain(const MpInput *in, const MpPlan *plan, FILE *out)
{
    Ctx c;
    Refs refs;
    int pos[MP_SOURCES_MAX] = {0};

    memset(&c, 0, sizeof c);
    c.in = in;
    c.plan = (MpPlan *)plan;
    fprintf(out, "Launch plan (format %d): mode %s\n", MP_PLAN_FORMAT, mp_mode_name(plan->mode));
    fprintf(out, "  disc %s, executable sha256 %s\n", in->disc_id, in->disc_sha256);
    fprintf(out, "  plan sha256    %s  (support: everything below)\n", plan->plan_sha256);
    fprintf(out, "  content sha256 %s  (save compatibility: file layers, rules, data, gameplay settings)\n", plan->content_sha256);
    if (plan->n == 0) fprintf(out, "Nothing is selected: the game runs as without mods.\n");
    else fprintf(out, "Load order (a later file layer wins a file both have):\n");
    for (int k = 0; k < plan->n; k++) {
        const MpSource *s = &in->sources[plan->order[k]];
        pos[plan->order[k]] = k + 1;
        fprintf(out, "  %d. %-8s %s %s  [%s]%s%s\n", k + 1, mp_kind_name(s->kind), s->id, s->version, kind_words(s->kind),
                strcmp(s->label, s->id) ? " - " : "", strcmp(s->label, s->id) ? s->label : "");
        if (s->kind == MP_KIND_RULES)
            fprintf(out, "       provider %s, owns %s, observes %s, package sha256 %.16s...\n", s->provider, s->owns[0] ? s->owns : "(nothing)",
                    s->observes[0] ? s->observes : "(nothing)", s->package_sha256);
        else if (s->kind == MP_KIND_DATA)
            fprintf(out, "       %d patches\n", s->n_patches);
        else
            fprintf(out, "       %d files\n", s->n_files);
        for (int r = 0; r < s->n_requires; r++) fprintf(out, "       requires %s\n", s->requires[r]);
        for (int r = 0; r < s->n_after; r++) fprintf(out, "       after %s%s\n", s->after[r], find_id(&c, s->after[r]) < 0 ? " (not selected: no effect)" : "");
        for (int r = 0; r < s->n_before; r++) fprintf(out, "       before %s%s\n", s->before[r], find_id(&c, s->before[r]) < 0 ? " (not selected: no effect)" : "");
        for (int r = 0; r < s->n_incompatible; r++) fprintf(out, "       incompatible with %s\n", s->incompatible[r]);
    }
    /* the shared files: who wins and why */
    for (int i = 0; i < in->n_sources && i < MP_SOURCES_MAX; i++) {
        c.pos[i] = pos[i];
        c.sorted_files[i] = malloc((size_t)(in->sources[i].n_files ? in->sources[i].n_files : 1) * sizeof(int));
        if (c.sorted_files[i] == NULL) continue;
        for (int k = 0; k < in->sources[i].n_files; k++) c.sorted_files[i][k] = k;
        g_sort_files = in->sources[i].files;
        if (in->sources[i].n_files > 1) qsort(c.sorted_files[i], (size_t)in->sources[i].n_files, sizeof(int), cmp_file_index);
    }
    build_refs(&c, &refs);
    if (plan->shared_keys)
        fprintf(out, "Files in more than one layer: %d (%d with the same bytes in each):\n", plan->shared_keys, plan->identical_keys);
    for (int a = 0; a < refs.n;) {
        int e = a;
        const char *key = in->sources[refs.s[a]].files[refs.f[a]].key;
        while (e + 1 < refs.n && !strcmp(in->sources[refs.s[e + 1]].files[refs.f[e + 1]].key, key)) e++;
        if (e > a) {
            const MpSource *w = &in->sources[refs.s[e]];
            int same = sha_equal_everywhere(&c, a, e, refs.s, refs.f);
            fprintf(out, "  %s: %s wins over ", key, w->id);
            for (int k = a; k < e; k++) fprintf(out, "%s%s", k > a ? ", " : "", in->sources[refs.s[k]].id);
            if (same) fprintf(out, " (identical bytes: all of them are credited)\n");
            else fprintf(out, " (later in the load order: %d > %d)\n", pos[refs.s[e]], pos[refs.s[e - 1]]);
        }
        a = e + 1;
    }
    /* rules ownership */
    for (int k = 0; k < plan->n; k++) {
        const MpSource *s = &in->sources[plan->order[k]];
        if (s->kind != MP_KIND_RULES) continue;
        fprintf(out, "Rules package %s owns: %s\n", s->id, s->owns[0] ? s->owns : "(no decision)");
        for (const char *p = s->owns; *p;) {
            char d[64];
            const char *e = strchr(p, ',');
            size_t l = e ? (size_t)(e - p) : strlen(p);
            const MpDecisionDef *def;
            snprintf(d, sizeof d, "%.*s", (int)(l < sizeof d ? l : sizeof d - 1), p);
            def = find_decision(in, d);
            fprintf(out, "  %s: %s\n", d, def == NULL ? "unknown decision" : def->products[0] ? def->products : "owns no file (a value the code computes)");
            p = e ? e + 1 : p + l;
        }
    }
    /* data patches: recomputed from the same input (the plan keeps only the canonical text) */
    for (int i = 0; i < in->n_sources; i++) {
        Ctx d;
        MpPlan scratch;
        if (in->sources[i].kind != MP_KIND_DATA) continue;
        memset(&d, 0, sizeof d);
        memset(&scratch, 0, sizeof scratch);
        d.in = in;
        d.plan = &scratch;
        scratch.n = plan->n;
        memcpy(scratch.order, plan->order, sizeof scratch.order);
        for (int k = 0; k < in->n_sources && k < MP_SOURCES_MAX; k++) d.pos[k] = pos[k];
        resolve_data(&d);
        fprintf(out, "Data patches (schema %.16s..., decomp pin %.12s, scenario %s), each value computed from the pristine data:\n", MS_SCHEMA_SHA256,
                MS_DECOMP_PIN, in->scenario);
        for (int v = 0; v < d.n_dvals; v++) {
            const DVal *dv = &d.dvals[v];
            if (!dv->done) break; /* the group a refusal stopped */
            fprintf(out, "  %s %s: %lld -> %lld%s\n", dpatch(&d, dv->first)->row, dv->f->field, (long long)dv->pristine, (long long)dv->final,
                    dv->final == dv->pristine ? " (unchanged)" : "");
            for (int k = dv->first; k <= dv->last; k++) {
                char who[256];
                const MpPatch *p = dpatch(&d, k);
                describe(&d, k, who, sizeof who);
                fprintf(out, "       %s%s\n", who,
                        dv->choice >= 0 && p->op == MP_OP_SET && strcmp(src(&d, d.dref_s[k])->id, in->choices[dv->choice].owner) ? "  (not picked)" : "");
            }
            if (dv->choice >= 0) fprintf(out, "       the player's recorded pick: %s (conflict %.16s)\n", in->choices[dv->choice].owner, in->choices[dv->choice].digest);
        }
        if (plan->code == MP_ERR_FIELD && plan->conflict_digest[0])
            fprintf(out, "  Conflict on %s %s: the launcher asks the player to pick one value and records it in the lock as\n"
                         "    choice %s %s %s <package id>\n  (`after` orders packages, it never chooses: D4)\n",
                    plan->conflict_row, plan->conflict_field, plan->conflict_row, plan->conflict_field, plan->conflict_digest);
        free_data(&d);
        break;
    }
    {
        int layers = 0, textures = 0;
        for (int i = 0; i < in->n_sources; i++) {
            if (is_layer(in->sources[i].kind)) layers++;
            if (in->sources[i].kind == MP_KIND_TEXTURES) textures++;
        }
        if (layers && textures)
            fprintf(out, "Note: a texture pack names textures by their pixels; a file layer that replaces a model or image file can change those, and the "
                         "pack's image for it is then not used.\n");
        for (int i = 0; i < in->n_sources; i++)
            if (in->sources[i].kind == MP_KIND_LEGACY)
                fprintf(out, "Note: %s is a trusted external build: Orpheus sees its result, not the packages it was built from; a run with it is not a "
                             "reference fixture.\n", in->sources[i].id);
    }
    {
        int data = 0;
        for (int i = 0; i < in->n_sources; i++) data |= in->sources[i].kind == MP_KIND_DATA;
        if (plan->code == MP_OK)
            fprintf(out, "Result: OK (%s)\n", !plan->n ? "nothing armed"
                                             : data ? "planned; data patches are planning only in this build: the publisher that arms them is lane A3"
                                                    : "the plan is armed as listed");
        else fprintf(out, "Result: REFUSED %s: %s\n  Nothing is armed: the game starts with every mod off.\n", mp_code_name(plan->code), plan->refusal);
    }
    free(refs.s);
    free(refs.f);
    for (int i = 0; i < in->n_sources && i < MP_SOURCES_MAX; i++) free(c.sorted_files[i]);
}

/* ---- the text input ---- */

static int kind_of(const char *w)
{
    if (!strcmp(w, "legacy")) return MP_KIND_LEGACY;
    if (!strcmp(w, "files")) return MP_KIND_FILES;
    if (!strcmp(w, "textures")) return MP_KIND_TEXTURES;
    if (!strcmp(w, "rules")) return MP_KIND_RULES;
    if (!strcmp(w, "data")) return MP_KIND_DATA;
    return 0;
}

static int split(char *line, char **tok, int max)
{
    int n = 0;
    for (char *p = line; *p && n < max;) {
        while (*p == ' ' || *p == '\t') *p++ = '\0';
        if (!*p) break;
        tok[n++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
    }
    return n;
}

typedef struct { MpSource *s; const char *field; } RelAdd;
static int add_rel(const char *item, void *user)
{
    RelAdd *r = user;
    return mp_add_relation(r->s, r->field, item) != 0;
}

/* an exact decimal integer: optional '-', digits, no overflow, nothing else. 0 / -1 */
static int parse_i64(const char *s, int64_t *out)
{
    int neg = *s == '-';
    uint64_t v = 0, lim = neg ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;
    const char *p = s + neg;
    if (*p == '\0') return -1;
    for (; *p; p++) {
        if (*p < '0' || *p > '9' || v > (lim - (uint64_t)(*p - '0')) / 10) return -1;
        v = v * 10 + (uint64_t)(*p - '0');
    }
    *out = neg ? (int64_t)(0 - v) : (int64_t)v;
    return 0;
}

/* a limit: 0..1000, nothing else (a negative or garbage limit is a parse error, not an unlimited or broken count check) */
static int parse_count(const char *s, int *out)
{
    int64_t v;
    if (parse_i64(s, &v) != 0 || v < 0 || v > 1000) return -1;
    *out = (int)v;
    return 0;
}

/* "N/D": a bounded exact rational (|N|, |D| <= MP_SCALE_MAX; D = 0 is kept and refused by the plan, naming the package) */
static int parse_scale(const char *s, int64_t *num, int64_t *den)
{
    char a[32];
    const char *slash = strchr(s, '/');
    if (slash == NULL || (size_t)(slash - s) >= sizeof a) return -1;
    memcpy(a, s, (size_t)(slash - s));
    a[slash - s] = '\0';
    if (parse_i64(a, num) != 0 || parse_i64(slash + 1, den) != 0) return -1;
    if (*num < -MP_SCALE_MAX || *num > MP_SCALE_MAX || *den < -MP_SCALE_MAX || *den > MP_SCALE_MAX) return -1;
    return 0;
}

int mp_parse_input(const char *text, MpInput *in, char *expect, size_t expect_cap, char *why, size_t why_cap)
{
    char *buf = malloc(strlen(text) + 1), *next;
    MpSource *cur = NULL;
    int line_no = 0, header = 0, rc = 0;

    if (expect && expect_cap) expect[0] = '\0';
    if (buf == NULL) { snprintf(why, why_cap, "out of memory"); return -1; }
    memcpy(buf, text, strlen(text) + 1);
    for (char *line = buf; line && rc == 0; line = next) {
        char *tok[24];
        int n;
        next = strchr(line, '\n');
        if (next) *next++ = '\0';
        line_no++;
        {
            size_t l = strlen(line);
            while (l && (line[l - 1] == '\r' || line[l - 1] == ' ')) line[--l] = '\0';
        }
        if (line[0] == '#' || line[0] == '\0') continue;
        n = split(line, tok, 24);
        if (n == 0) continue;
#define FAIL(...) do { snprintf(why, why_cap, "line %d: ", line_no); snprintf(why + strlen(why), why_cap - strlen(why), __VA_ARGS__); rc = -1; } while (0)
        if (!header) {
            if (n != 2 || strcmp(tok[0], "orpheus-plan-input") || strcmp(tok[1], "1")) FAIL("the first line must be 'orpheus-plan-input 1'");
            header = 1;
        } else if (!strcmp(tok[0], "disc") && n == 3) {
            copy(in->disc_id, sizeof in->disc_id, tok[1]);
            copy(in->disc_sha256, sizeof in->disc_sha256, tok[2]);
        } else if (!strcmp(tok[0], "setting") && (n == 3 || (n == 4 && !strcmp(tok[3], "cosmetic")))) {
            if (mp_add_setting(in, tok[1], tok[2], n == 4)) FAIL("bad setting");
        } else if (!strcmp(tok[0], "limit")) {
            for (int k = 1; k < n; k++) {
                if (!strncmp(tok[k], "legacy=", 7)) { if (parse_count(tok[k] + 7, &in->max_legacy) != 0) FAIL("bad limit %s (a count 0..1000)", tok[k]); }
                else if (!strncmp(tok[k], "textures=", 9)) { if (parse_count(tok[k] + 9, &in->max_textures) != 0) FAIL("bad limit %s (a count 0..1000)", tok[k]); }
                else if (!strncmp(tok[k], "rules=", 6)) { if (parse_count(tok[k] + 6, &in->max_rules) != 0) FAIL("bad limit %s (a count 0..1000)", tok[k]); }
                else if (!strncmp(tok[k], "fixtures=", 9)) { if (parse_count(tok[k] + 9, &in->allow_fixtures) != 0) FAIL("bad limit %s (a count 0..1000)", tok[k]); }
                else if (!strncmp(tok[k], "data=", 5)) { if (parse_count(tok[k] + 5, &in->data_planning) != 0) FAIL("bad limit %s (a count 0..1000)", tok[k]); }
                else FAIL("unknown limit %s", tok[k]);
            }
        } else if (!strcmp(tok[0], "lock") && n == 2) {
            copy(in->lock, sizeof in->lock, tok[1]);
        } else if (!strcmp(tok[0], "provider") && n >= 3 && n <= 5) {
            if (in->n_providers >= MP_CATALOGUE_MAX) FAIL("too many providers");
            else if (n == 5 && strcmp(tok[4], "fixture")) FAIL("provider ID DECISIONS [EVENTS [fixture]]");
            else {
                MpProviderDef *p = &in->providers[in->n_providers++];
                copy(p->id, sizeof p->id, tok[1]);
                copy(p->decisions, sizeof p->decisions, strcmp(tok[2], "-") ? tok[2] : "");
                copy(p->events, sizeof p->events, n >= 4 && strcmp(tok[3], "-") ? tok[3] : "");
                p->fixture = n == 5;
                p->synthetic = 1;
            }
        } else if (!strcmp(tok[0], "decision") && n == 3) {
            if (in->n_decisions >= MP_CATALOGUE_MAX) FAIL("too many decisions");
            else {
                MpDecisionDef *d = &in->decisions[in->n_decisions++];
                copy(d->name, sizeof d->name, tok[1]);
                copy(d->products, sizeof d->products, strcmp(tok[2], "-") ? tok[2] : "");
            }
        } else if (!strcmp(tok[0], "product") && n == 3) {
            if (in->n_products >= MP_CATALOGUE_MAX) FAIL("too many products");
            else {
                MpProductDef *p = &in->products[in->n_products++];
                copy(p->name, sizeof p->name, tok[1]);
                copy(p->keys, sizeof p->keys, tok[2]);
            }
        } else if (!strcmp(tok[0], "source") && n >= 4) {
            int kind = kind_of(tok[1]);
            if (!kind) { FAIL("unknown kind %s", tok[1]); break; }
            cur = mp_add_source(in, kind, tok[2], tok[3]);
            if (cur == NULL) { FAIL("out of memory"); break; }
            for (int k = 4; k < n && rc == 0; k++) {
                char *eq = strchr(tok[k], '=');
                if (eq == NULL) { FAIL("expected key=value, got %s", tok[k]); break; }
                *eq++ = '\0';
                if (!strcmp(tok[k], "rank")) { int64_t r; if (parse_i64(eq, &r) != 0 || r < -1000000 || r > 1000000) FAIL("bad rank %s", eq); else cur->rank = (int)r; }
                else if (!strcmp(tok[k], "label")) copy(cur->label, sizeof cur->label, eq);
                else if (!strcmp(tok[k], "provider")) copy(cur->provider, sizeof cur->provider, eq);
                else if (!strcmp(tok[k], "owns")) copy(cur->owns, sizeof cur->owns, eq);
                else if (!strcmp(tok[k], "observes")) copy(cur->observes, sizeof cur->observes, eq);
                else if (!strcmp(tok[k], "package")) copy(cur->package_sha256, sizeof cur->package_sha256, eq);
                else if (!strcmp(tok[k], "requires") || !strcmp(tok[k], "incompatible") || !strcmp(tok[k], "after") || !strcmp(tok[k], "before")) {
                    RelAdd r = {cur, tok[k]};
                    if (list_each(eq, add_rel, &r)) FAIL("bad %s list", tok[k]);
                } else FAIL("unknown source field %s", tok[k]);
            }
        } else if (!strcmp(tok[0], "file") && (n == 3 || n == 4)) {
            if (cur == NULL) { FAIL("file before any source"); break; }
            if (n == 3 && tok[2][0] == '@') {
                char sha[MP_HEX];
                mp_sha256(tok[2] + 1, strlen(tok[2] + 1), sha);
                (void)mp_add_file(cur, tok[1], strlen(tok[2] + 1), sha);
            } else if (n == 4) {
                (void)mp_add_file(cur, tok[1], strtoull(tok[2], NULL, 10), tok[3]);
            } else FAIL("file KEY SIZE SHA256 or file KEY @TEXT");
        } else if (!strcmp(tok[0], "scenario") && n == 2) {
            copy(in->scenario, sizeof in->scenario, tok[1]);
        } else if (!strcmp(tok[0], "schema") && n == 2) {
            if (!is_hex64(tok[1])) FAIL("schema SHA256");
            else copy(in->data_schema, sizeof in->data_schema, tok[1]);
        } else if (!strcmp(tok[0], "pristine") && n >= 3) {
            for (int k = 2; k < n && rc == 0; k++) {
                char *eq = strchr(tok[k], '=');
                int64_t v;
                if (eq == NULL) { FAIL("pristine ROW FIELD=VALUE..."); break; }
                *eq++ = '\0';
                if (parse_i64(eq, &v) != 0 || mp_add_pristine(in, tok[1], tok[k], v) != 0) FAIL("bad pristine %s %s", tok[1], tok[k]);
            }
        } else if (!strcmp(tok[0], "patch") && n >= 6) {
            MpPatch p;
            int64_t serial;
            memset(&p, 0, sizeof p);
            if (cur == NULL || cur->kind != MP_KIND_DATA) { FAIL("patch outside a data source"); break; }
            if (parse_i64(tok[1], &serial) != 0 || serial < 0 || serial > 0xffffffffLL) { FAIL("bad serial %s", tok[1]); break; }
            p.serial = (uint32_t)serial;
            copy(p.row, sizeof p.row, tok[2]);
            copy(p.field, sizeof p.field, tok[3]);
            p.op = mp_op_parse(tok[4]);
            if (p.op == MP_OP_SCALE) {
                if (parse_scale(tok[5], &p.num, &p.den) != 0) { FAIL("bad scale %s (N/D, |N| and |D| at most %d)", tok[5], MP_SCALE_MAX); break; }
            } else if (p.op == 0) {
                FAIL("unknown operation %s (set add scale atLeast atMost)", tok[4]);
                break;
            } else if (parse_i64(tok[5], &p.value) != 0) {
                FAIL("bad value %s (an exact integer)", tok[5]);
                break;
            }
            for (int k = 6; k < n && rc == 0; k++) {
                if (!strncmp(tok[k], "at=", 3)) {
                    if (strlen(tok[k] + 3) >= sizeof p.at) FAIL("at= too long");
                    else copy(p.at, sizeof p.at, tok[k] + 3);
                } else if (!strncmp(tok[k], "expect=", 7)) {
                    p.has_expect = 1;
                    if (parse_i64(tok[k] + 7, &p.expect) != 0) FAIL("bad expect=");
                } else if (!strcmp(tok[k], "exclusive")) p.exclusive = 1;
                else FAIL("unknown patch field %s", tok[k]);
            }
            if (rc == 0) (void)mp_add_patch(cur, &p); /* malformed: the source is refused INPUT */
        } else if (!strcmp(tok[0], "choice") && n == 5) {
            if (mp_add_choice(in, tok[1], tok[2], tok[3], tok[4]) != 0) FAIL("choice ROW FIELD DIGEST OWNER");
        } else if (!strcmp(tok[0], "expect") && n >= 2) {
            if (expect) {
                size_t used = 0;
                expect[0] = '\0';
                for (int k = 1; k < n; k++) {
                    int w = snprintf(expect + used, expect_cap - used, "%s%s", k > 1 ? " " : "", tok[k]);
                    if (w > 0 && used + (size_t)w < expect_cap) used += (size_t)w;
                }
            }
        } else {
            FAIL("unknown line '%s'", tok[0]);
        }
#undef FAIL
    }
    if (rc == 0 && !header) { snprintf(why, why_cap, "empty input"); rc = -1; }
    free(buf);
    return rc;
}
