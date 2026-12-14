/* The canonical wire of the mod API contracts: see modwire.h. Allocation-free; the same bytes on every target. */
#include "modwire.h"
#include "p4pc/content_digest.h"
#include <stdio.h>
#include <string.h>

static void copyz(char *dst, size_t cap, const char *src)
{
    size_t n = src ? strlen(src) : 0;

    if (n >= cap) n = cap - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

void p3_refuse(P3Refusal *r, const char *code, const char *owner, const char *phase, const char *key, const char *expected,
               const char *actual)
{
    if (!r) return;
    copyz(r->code, sizeof r->code, code);
    copyz(r->owner, sizeof r->owner, owner);
    copyz(r->phase, sizeof r->phase, phase);
    copyz(r->key, sizeof r->key, key);
    copyz(r->expected, sizeof r->expected, expected);
    copyz(r->actual, sizeof r->actual, actual);
}

size_t p3_refusal_text(const P3Refusal *r, char *out, size_t cap)
{
    int n = snprintf(out, cap, "REFUSED %s owner=%s phase=%s%s%s%s%s%s%s", r->code, r->owner, r->phase,
                     r->key[0] ? " key=" : "", r->key, r->expected[0] ? " expected=" : "", r->expected,
                     r->actual[0] ? " actual=" : "", r->actual);
    return n < 0 ? 0 : (size_t)n;
}

const char *mw_error_name(int e)
{
    static const char *const names[] = {"OK", "SPACE", "KEY", "ORDER", "SHAPE", "DEPTH", "COUNT", "TAG", "TRUNC", "TRAIL",
                                        "MAGIC", "FORMAT", "BOOL", "LEN", "DOMAIN", "SIZE", "NODES"};
    return e >= 0 && e < (int)(sizeof names / sizeof names[0]) ? names[e] : "?";
}

int mw_key_ok(const char *k, size_t n)
{
    if (n < 1 || n > MW_KEY_MAX) return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)k[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == ':' || c == '-' || c == '/' ||
              c == '@' || c == '+'))
            return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- writer */
static void fail(MwWriter *w, int e)
{
    if (!w->failed) w->failed = e;
}

static void put(MwWriter *w, const void *p, size_t n)
{
    if (w->failed) return;
    if (n > MW_DOC_MAX - w->len) { fail(w, MW_E_SIZE); return; }      /* the format's limit first, whatever the buffer */
    if (n > w->cap - w->len) { fail(w, MW_E_SPACE); return; }
    memcpy(w->buf + w->len, p, n);
    w->len += n;
}

static void put_le(MwWriter *w, uint64_t v, unsigned bytes)
{
    uint8_t b[8];

    for (unsigned i = 0; i < bytes; i++) b[i] = (uint8_t)(v >> (8u * i));
    put(w, b, bytes);
}

static void put_key(MwWriter *w, const char *k)
{
    size_t n = k ? strlen(k) : 0;

    if (!mw_key_ok(k, n)) { fail(w, MW_E_KEY); return; }
    put_le(w, n, 1);
    put(w, k, n);
}

/* a value is about to be written in the current container */
static void value_slot(MwWriter *w)
{
    if (w->failed) return;
    if (w->depth == 0) { fail(w, MW_E_SHAPE); return; }
    if (++w->nodes > MW_NODES_MAX) { fail(w, MW_E_NODES); return; }
    if (w->st[w->depth].kind == MW_REC) {
        if (!w->st[w->depth].wantValue) { fail(w, MW_E_SHAPE); return; }
        w->st[w->depth].wantValue = 0;
    } else if (w->st[w->depth].n >= MW_COUNT_MAX) {
        fail(w, MW_E_COUNT);
        return;
    } else {
        w->st[w->depth].n++;
    }
}

void mw_begin(MwWriter *w, void *buf, size_t cap, const char *domain, uint16_t version)
{
    memset(w, 0, sizeof *w);
    w->buf = buf;
    w->cap = cap;
    put(w, MW_MAGIC, 4);
    put_le(w, MW_FORMAT, 1);
    put_key(w, domain);
    put_le(w, version, 2);
    /* the root record */
    put_le(w, MW_REC, 1);
    w->depth = 1;
    w->nodes = 1;
    w->st[1].kind = MW_REC;
    w->st[1].countAt = w->len;
    put_le(w, 0, 4);
}

void mw_key(MwWriter *w, const char *key)
{
    size_t n = key ? strlen(key) : 0;

    if (w->failed) return;
    if (w->depth == 0 || w->st[w->depth].kind != MW_REC || w->st[w->depth].wantValue) { fail(w, MW_E_SHAPE); return; }
    if (!mw_key_ok(key, n)) { fail(w, MW_E_KEY); return; }
    if (w->st[w->depth].n) {
        size_t ln = w->st[w->depth].lastLen, m = ln < n ? ln : n;
        int c = memcmp(w->st[w->depth].last, key, m);
        if (c > 0 || (c == 0 && ln >= n)) { fail(w, MW_E_ORDER); return; }
    }
    if (w->st[w->depth].n >= MW_COUNT_MAX) { fail(w, MW_E_COUNT); return; }
    memcpy(w->st[w->depth].last, key, n);
    w->st[w->depth].lastLen = (uint8_t)n;
    w->st[w->depth].n++;
    w->st[w->depth].wantValue = 1;
    put_key(w, key);
}

void mw_u64(MwWriter *w, uint64_t v) { value_slot(w); put_le(w, MW_U64, 1); put_le(w, v, 8); }
void mw_i64(MwWriter *w, int64_t v) { value_slot(w); put_le(w, MW_I64, 1); put_le(w, (uint64_t)v, 8); }
void mw_bool(MwWriter *w, int v) { value_slot(w); put_le(w, MW_BOOL, 1); put_le(w, v ? 1u : 0u, 1); }
void mw_k(MwWriter *w, const char *k) { value_slot(w); put_le(w, MW_KEY, 1); put_key(w, k); }
void mw_hash(MwWriter *w, const uint8_t h[32]) { value_slot(w); put_le(w, MW_HASH, 1); put(w, h, 32); }

void mw_bytes(MwWriter *w, const void *p, size_t n)
{
    value_slot(w);
    if (n > MW_BYTES_MAX) { fail(w, MW_E_LEN); return; }
    put_le(w, MW_BYTES, 1);
    put_le(w, n, 4);
    put(w, p, n);
}

static void open_container(MwWriter *w, uint8_t kind)
{
    value_slot(w);
    if (w->failed) return;
    if (w->depth + 1u >= MW_DEPTH_MAX) { fail(w, MW_E_DEPTH); return; }   /* the root is depth 1; the reader's limit */
    put_le(w, kind, 1);
    w->depth++;
    memset(&w->st[w->depth], 0, sizeof w->st[w->depth]);
    w->st[w->depth].kind = kind;
    w->st[w->depth].countAt = w->len;
    put_le(w, 0, 4);
}

static void close_container(MwWriter *w, uint8_t kind)
{
    if (w->failed) return;
    if (w->depth < 2 || w->st[w->depth].kind != kind || w->st[w->depth].wantValue) { fail(w, MW_E_SHAPE); return; }
    for (unsigned i = 0; i < 4; i++) w->buf[w->st[w->depth].countAt + i] = (uint8_t)(w->st[w->depth].n >> (8u * i));
    w->depth--;
}

void mw_rec_begin(MwWriter *w) { open_container(w, MW_REC); }
void mw_rec_end(MwWriter *w) { close_container(w, MW_REC); }
void mw_seq_begin(MwWriter *w) { open_container(w, MW_SEQ); }
void mw_seq_end(MwWriter *w) { close_container(w, MW_SEQ); }
void mw_fu64(MwWriter *w, const char *key, uint64_t v) { mw_key(w, key); mw_u64(w, v); }
void mw_fi64(MwWriter *w, const char *key, int64_t v) { mw_key(w, key); mw_i64(w, v); }
void mw_fbool(MwWriter *w, const char *key, int v) { mw_key(w, key); mw_bool(w, v); }
void mw_fk(MwWriter *w, const char *key, const char *k) { mw_key(w, key); mw_k(w, k); }
void mw_fhash(MwWriter *w, const char *key, const uint8_t h[32]) { mw_key(w, key); mw_hash(w, h); }

int mw_end(MwWriter *w, size_t *len)
{
    if (!w->failed && (w->depth != 1 || w->st[1].wantValue)) fail(w, MW_E_SHAPE);
    if (w->failed) return w->failed;
    for (unsigned i = 0; i < 4; i++) w->buf[w->st[1].countAt + i] = (uint8_t)(w->st[1].n >> (8u * i));
    w->depth = 0;
    if (len) *len = w->len;
    return MW_OK;
}

/* ---------------------------------------------------------------- reader */
static uint64_t get_le(const uint8_t *p, unsigned bytes)
{
    uint64_t v = 0;

    for (unsigned i = 0; i < bytes; i++) v |= (uint64_t)p[i] << (8u * i);
    return v;
}

/* validates the value at p[0..n) and returns its size in *size; 0 or MW_E_* with *at */
static int walk(const uint8_t *base, const uint8_t *p, size_t n, unsigned depth, size_t *size, size_t *at, uint32_t *nodes)
{
    size_t off = 1;
    uint32_t count;

#define NEED(k) do { if ((size_t)(k) > n - off) { *at = (size_t)(p - base) + off; return MW_E_TRUNC; } } while (0)
    if (n < 1) { *at = (size_t)(p - base); return MW_E_TRUNC; }
    if (++*nodes > MW_NODES_MAX) { *at = (size_t)(p - base); return MW_E_NODES; }
    switch (p[0]) {
    case MW_U64: case MW_I64: NEED(8); off += 8; break;
    case MW_BOOL:
        NEED(1);
        if (p[1] > 1) { *at = (size_t)(p - base) + 1; return MW_E_BOOL; }
        off += 1;
        break;
    case MW_KEY:
        NEED(1);
        NEED(1 + p[1]);
        if (!mw_key_ok((const char *)p + 2, p[1])) { *at = (size_t)(p - base) + 1; return MW_E_KEY; }
        off += 1u + p[1];
        break;
    case MW_HASH: NEED(32); off += 32; break;
    case MW_BYTES:
        NEED(4);
        count = (uint32_t)get_le(p + 1, 4);
        if (count > MW_BYTES_MAX) { *at = (size_t)(p - base) + 1; return MW_E_LEN; }
        off += 4;
        NEED(count);
        off += count;
        break;
    case MW_REC: case MW_SEQ: {
        const uint8_t *lastKey = NULL;
        size_t lastLen = 0;
        if (depth >= MW_DEPTH_MAX) { *at = (size_t)(p - base); return MW_E_DEPTH; }
        NEED(4);
        count = (uint32_t)get_le(p + 1, 4);
        if (count > MW_COUNT_MAX) { *at = (size_t)(p - base) + 1; return MW_E_COUNT; }
        off += 4;
        for (uint32_t i = 0; i < count; i++) {
            size_t sz;
            int e;
            if (p[0] == MW_REC) {
                const uint8_t *k;
                size_t kn, m;
                NEED(1);
                kn = p[off];
                NEED(1 + kn);
                k = p + off + 1;
                if (!mw_key_ok((const char *)k, kn)) { *at = (size_t)(p - base) + off; return MW_E_KEY; }
                if (lastKey) {
                    int c;
                    m = lastLen < kn ? lastLen : kn;
                    c = memcmp(lastKey, k, m);
                    if (c > 0 || (c == 0 && lastLen >= kn)) { *at = (size_t)(p - base) + off; return MW_E_ORDER; }
                }
                lastKey = k;
                lastLen = kn;
                off += 1 + kn;
            }
            e = walk(base, p + off, n - off, depth + 1, &sz, at, nodes);
            if (e) return e;
            off += sz;
        }
        break;
    }
    default: *at = (size_t)(p - base); return MW_E_TAG;
    }
#undef NEED
    *size = off;
    return MW_OK;
}

int mw_parse(const void *bytes, size_t n, MwDoc *doc, size_t *at)
{
    const uint8_t *b = bytes;
    size_t off = 0, sz, dummy;
    uint32_t nodes = 0;
    int e;

    if (!at) at = &dummy;
    *at = 0;
    if (n > MW_DOC_MAX) return MW_E_SIZE;               /* before a single byte is scanned */
    if (n < 5 || memcmp(b, MW_MAGIC, 4) != 0) return MW_E_MAGIC;
    if (b[4] < MW_FORMAT_MIN || b[4] > MW_FORMAT) { *at = 4; return MW_E_FORMAT; }
    off = 5;
    if (n - off < 1 || n - off - 1 < b[off] || !mw_key_ok((const char *)b + off + 1, b[off])) { *at = off; return MW_E_DOMAIN; }
    if (doc) {
        memcpy(doc->domain, b + off + 1, b[off]);
        doc->domain[b[off]] = '\0';
        doc->format = b[4];
    }
    off += 1u + b[off];
    if (n - off < 2) { *at = off; return MW_E_TRUNC; }
    if (doc) doc->version = (uint16_t)get_le(b + off, 2);
    off += 2;
    if (n - off < 1 || b[off] != MW_REC) { *at = off; return MW_E_SHAPE; }
    e = walk(b, b + off, n - off, 1, &sz, at, &nodes);
    if (e) return e;
    if (off + sz != n) { *at = off + sz; return MW_E_TRAIL; }
    if (doc) { doc->root.p = b + off; doc->root.n = sz; }
    return MW_OK;
}

int mw_type(MwSpan v) { return v.n ? v.p[0] : 0; }

static size_t value_size(const uint8_t *p, size_t n)
{
    size_t sz = 0, at;
    uint32_t nodes = 0;

    return walk(p, p, n, 0, &sz, &at, &nodes) ? 0 : sz;
}

int mw_iter(MwSpan c, MwIter *it)
{
    memset(it, 0, sizeof *it);
    if (mw_type(c) != MW_REC && mw_type(c) != MW_SEQ) return -1;
    it->c = c;
    it->off = 5;
    it->n = (uint32_t)get_le(c.p + 1, 4);
    return 0;
}

int mw_next(MwIter *it, char key[MW_KEY_MAX + 1], MwSpan *val)
{
    size_t sz;

    if (!it->c.p || it->i >= it->n) return 0;
    if (it->c.p[0] == MW_REC) {
        size_t kn = it->c.p[it->off];
        if (key) { memcpy(key, it->c.p + it->off + 1, kn); key[kn] = '\0'; }
        it->off += 1 + kn;
    }
    sz = value_size(it->c.p + it->off, it->c.n - it->off);
    if (val) { val->p = it->c.p + it->off; val->n = sz; }
    it->off += sz;
    it->i++;
    return 1;
}

int mw_rec_at(MwSpan rec, uint32_t i, char key[MW_KEY_MAX + 1], MwSpan *val)
{
    size_t off = 5;
    uint32_t count;

    if (mw_type(rec) != MW_REC) return -1;
    count = (uint32_t)get_le(rec.p + 1, 4);
    if (i >= count) return 0;
    for (uint32_t j = 0;; j++) {
        size_t kn = rec.p[off], sz;
        const uint8_t *k = rec.p + off + 1;
        off += 1 + kn;
        sz = value_size(rec.p + off, rec.n - off);
        if (j == i) {
            if (key) { memcpy(key, k, kn); key[kn] = '\0'; }
            if (val) { val->p = rec.p + off; val->n = sz; }
            return 1;
        }
        off += sz;
    }
}

int mw_find(MwSpan rec, const char *key, MwSpan *val)
{
    size_t off = 5, want = strlen(key);
    uint32_t count;

    if (mw_type(rec) != MW_REC) return -1;
    count = (uint32_t)get_le(rec.p + 1, 4);
    for (uint32_t j = 0; j < count; j++) {
        size_t kn = rec.p[off], sz;
        const uint8_t *k = rec.p + off + 1;
        off += 1 + kn;
        sz = value_size(rec.p + off, rec.n - off);
        if (kn == want && memcmp(k, key, kn) == 0) {
            if (val) { val->p = rec.p + off; val->n = sz; }
            return 1;
        }
        off += sz;
    }
    return 0;
}

int mw_seq_at(MwSpan seq, uint32_t i, MwSpan *val)
{
    size_t off = 5;
    uint32_t count;

    if (mw_type(seq) != MW_SEQ) return -1;
    count = (uint32_t)get_le(seq.p + 1, 4);
    if (i >= count) return 0;
    for (uint32_t j = 0;; j++) {
        size_t sz = value_size(seq.p + off, seq.n - off);
        if (j == i) { val->p = seq.p + off; val->n = sz; return 1; }
        off += sz;
    }
}

uint32_t mw_count(MwSpan v)
{
    return (mw_type(v) == MW_REC || mw_type(v) == MW_SEQ) ? (uint32_t)get_le(v.p + 1, 4) : 0;
}

int mw_get_u64(MwSpan v, uint64_t *out) { if (mw_type(v) != MW_U64) return -1; *out = get_le(v.p + 1, 8); return 0; }
int mw_get_i64(MwSpan v, int64_t *out) { if (mw_type(v) != MW_I64) return -1; *out = (int64_t)get_le(v.p + 1, 8); return 0; }
int mw_get_bool(MwSpan v, int *out) { if (mw_type(v) != MW_BOOL) return -1; *out = v.p[1]; return 0; }
int mw_get_hash(MwSpan v, uint8_t out[32]) { if (mw_type(v) != MW_HASH) return -1; memcpy(out, v.p + 1, 32); return 0; }
int mw_get_k(MwSpan v, char out[MW_KEY_MAX + 1])
{
    if (mw_type(v) != MW_KEY) return -1;
    memcpy(out, v.p + 2, v.p[1]);
    out[v.p[1]] = '\0';
    return 0;
}

/* ---------------------------------------------------------------- canonical text */
typedef struct { char *out; size_t cap, len; } Txt;

static void tput(Txt *t, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++, t->len++)
        if (t->len + 1 < t->cap) t->out[t->len] = s[i];
    if (t->cap) t->out[t->len < t->cap ? t->len : t->cap - 1] = '\0';
}
static void tputs(Txt *t, const char *s) { tput(t, s, strlen(s)); }

static void thex(Txt *t, const uint8_t *p, size_t n)
{
    static const char hx[] = "0123456789abcdef";
    char b[2];

    for (size_t i = 0; i < n; i++) { b[0] = hx[p[i] >> 4]; b[1] = hx[p[i] & 15]; tput(t, b, 2); }
}

static void dump_value(Txt *t, MwSpan v)
{
    char num[32];

    switch (mw_type(v)) {
    case MW_U64: snprintf(num, sizeof num, "%llu", (unsigned long long)get_le(v.p + 1, 8)); tputs(t, num); break;
    case MW_I64: snprintf(num, sizeof num, "%+lld", (long long)(int64_t)get_le(v.p + 1, 8)); tputs(t, num); break;
    case MW_BOOL: tputs(t, v.p[1] ? "true" : "false"); break;
    case MW_KEY: tputs(t, "'"); tput(t, (const char *)v.p + 2, v.p[1]); tputs(t, "'"); break;
    case MW_HASH: tputs(t, "#"); thex(t, v.p + 1, 32); break;
    case MW_BYTES: tputs(t, "x\""); thex(t, v.p + 5, (size_t)get_le(v.p + 1, 4)); tputs(t, "\""); break;
    case MW_REC: {
        MwIter it;
        char k[MW_KEY_MAX + 1];
        MwSpan e;
        tputs(t, "{");
        mw_iter(v, &it);
        for (uint32_t i = 0; mw_next(&it, k, &e); i++) {
            if (i) tputs(t, ",");
            tputs(t, k);
            tputs(t, "=");
            dump_value(t, e);
        }
        tputs(t, "}");
        break;
    }
    case MW_SEQ: {
        MwIter it;
        MwSpan e;
        tputs(t, "[");
        mw_iter(v, &it);
        for (uint32_t i = 0; mw_next(&it, NULL, &e); i++) {
            if (i) tputs(t, ",");
            dump_value(t, e);
        }
        tputs(t, "]");
        break;
    }
    default: tputs(t, "?"); break;
    }
}

size_t mw_dump(const void *bytes, size_t n, char *out, size_t cap)
{
    Txt t = {out, cap, 0};
    MwDoc d;
    size_t at;
    char ver[16];
    int e = mw_parse(bytes, n, &d, &at);

    if (cap) out[0] = '\0';
    if (e) {
        char b[64];
        snprintf(b, sizeof b, "!%s@%u", mw_error_name(e), (unsigned)at);
        tputs(&t, b);
        return t.len;
    }
    tputs(&t, d.domain);
    snprintf(ver, sizeof ver, "@%u", (unsigned)d.version);
    tputs(&t, ver);
    dump_value(&t, d.root);
    return t.len;
}

void mw_digest_hex(const void *bytes, size_t n, char hex[65]) { p4_content_digest(bytes, n, hex); }

void mw_digest(const void *bytes, size_t n, uint8_t out[32])
{
    char hex[65];

    p4_content_digest(bytes, n, hex);
    for (unsigned i = 0; i < 32; i++) {
        unsigned hi = (unsigned)(hex[2 * i] <= '9' ? hex[2 * i] - '0' : hex[2 * i] - 'a' + 10);
        unsigned lo = (unsigned)(hex[2 * i + 1] <= '9' ? hex[2 * i + 1] - '0' : hex[2 * i + 1] - 'a' + 10);
        out[i] = (uint8_t)(hi << 4 | lo);
    }
}

/* ---------------------------------------------------------------- schemas */
static int check_rec(MwSpan rec, const MwSchema *s, P3Refusal *why, char *path, size_t plen);

static int check_value(MwSpan v, const MwField *f, P3Refusal *why, char *path, size_t plen)
{
    char tn[8];

    if (mw_type(v) != f->type) {
        snprintf(tn, sizeof tn, "%d", mw_type(v));
        char ex[8];
        snprintf(ex, sizeof ex, "%d", f->type);
        p3_refuse(why, "SCHEMA_TYPE", "wire", "decode", path, ex, tn);
        return -1;
    }
    if (f->type == MW_REC && f->sub) return check_rec(v, f->sub, why, path, plen);
    if (f->type == MW_SEQ) {
        MwIter it;
        MwSpan e;
        mw_iter(v, &it);
        while (mw_next(&it, NULL, &e)) {
            if (f->elemType && mw_type(e) != f->elemType) {
                snprintf(tn, sizeof tn, "%d", mw_type(e));
                char ex[8];
                snprintf(ex, sizeof ex, "%d", f->elemType);
                p3_refuse(why, "SCHEMA_TYPE", "wire", "decode", path, ex, tn);
                return -1;
            }
            if (f->elemType == MW_REC && f->sub && check_rec(e, f->sub, why, path, plen)) return -1;
        }
    }
    return 0;
}

static int check_rec(MwSpan rec, const MwSchema *s, P3Refusal *why, char *path, size_t plen)
{
    uint32_t c = mw_count(rec), i = 0;
    unsigned j = 0;
    size_t base = strlen(path);
    MwIter it;
    char k[MW_KEY_MAX + 1];
    MwSpan v = {NULL, 0};

    if (mw_type(rec) != MW_REC) { p3_refuse(why, "SCHEMA_TYPE", "wire", "decode", path, "7", "?"); return -1; }
    mw_iter(rec, &it);
    if (!mw_next(&it, k, &v)) k[0] = '\0';
    /* both lists are sorted: merge (one linear pass over the record) */
    while (i < c || j < s->count) {
        int cmp;
        cmp = i >= c ? 1 : j >= s->count ? -1 : strcmp(k, s->fields[j].key);
        snprintf(path + base, plen - base, "%s%s", base ? "." : "", cmp < 0 ? k : s->fields[j].key);
        if (cmp < 0) { p3_refuse(why, "SCHEMA_UNKNOWN_KEY", "wire", "decode", path, s->name, ""); return -1; }
        if (cmp > 0) {
            if (s->fields[j].required) { p3_refuse(why, "SCHEMA_MISSING", "wire", "decode", path, s->name, ""); return -1; }
            j++;
            path[base] = '\0';
            continue;
        }
        if (check_value(v, &s->fields[j], why, path, plen)) return -1;
        path[base] = '\0';
        i++;
        j++;
        if (i < c) (void)mw_next(&it, k, &v);
    }
    return 0;
}

int mw_check(MwSpan rec, const MwSchema *s, P3Refusal *why)
{
    char path[64] = "";

    return check_rec(rec, s, why, path, sizeof path);
}
