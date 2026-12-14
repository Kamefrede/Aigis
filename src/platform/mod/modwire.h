/* The canonical wire of the mod API contracts (docs/p3/MODAPI-CONTRACTS.md Agreements A/B/C v1 "wire meanings";
 * docs/p3/MODPROOF.md "Codecs"). One encoding for plans, receipts, participant records, capability manifests and
 * transcripts, shared by the host, the CLI, the stubs and (tools/p3/modwire.py) the proof harness.
 *
 * A document is
 *     "P3MW" u8 format(=1) K domain u16 version  ROOT-RECORD
 * and every value is a tag byte followed by its payload, little endian, no padding, no pointer or platform-size field:
 *     U64  0x01 u64            I64  0x02 i64 (two's complement)        BOOL 0x03 u8 0|1
 *     KEY  0x04 K              HASH 0x05 32 bytes                      BYTES 0x06 u32 n, n bytes
 *     REC  0x07 u32 n, n x (K key, value)   keys strictly increasing (bytewise), so unique and sorted
 *     SEQ  0x08 u32 n, n x value
 * K = u8 length 1..63, bytes of [a-z0-9._:-/@+] (a canonical key: no upper case, no space, no NUL).
 * An absent value is an absent key ("if data isn't available, mark absent, not zero"). The decoder accepts only canonical
 * bytes: an unknown tag, a bool other than 0/1, unsorted or duplicate keys, a bad key byte, a count or length past the
 * limits, nesting past MW_DEPTH_MAX, a document over MW_DOC_MAX bytes or MW_NODES_MAX values, or a trailing byte is a refusal,
 * so equal values have equal bytes and equal SHA-256. tools/p3/modwire.py gives the SAME code at the SAME offset for every
 * document (the strictness corpus of the host test: every key byte, prefix order, NUL/LF, 63/64, signed bounds, every
 * truncation, the depth/count/length/size/node boundaries).
 * No allocation: the writer fills a caller buffer, the reader walks borrowed bytes. */
#ifndef P3MOD_MODWIRE_H
#define P3MOD_MODWIRE_H
#include <stddef.h>
#include <stdint.h>

#define MW_MAGIC "P3MW"
#define MW_FORMAT 1u            /* the wire format this build writes */
#define MW_FORMAT_MIN 1u        /* the oldest wire format this build reads (older: OLD_CLIENT) */
#define MW_KEY_MAX 63u
#define MW_DEPTH_MAX 8u
#define MW_COUNT_MAX 4096u      /* elements of one REC or SEQ */
#define MW_BYTES_MAX 65536u     /* one BYTES value (the Mod.Saved per-owner budget is 64 KiB) */
#define MW_DOC_MAX (1u << 20)    /* bytes of one document, header included: refused (MW_E_SIZE) before it is scanned or written past */
#define MW_NODES_MAX (1u << 16)  /* values of one document, the root record included: the aggregate work budget (MW_E_NODES) */

enum { MW_U64 = 1, MW_I64 = 2, MW_BOOL = 3, MW_KEY = 4, MW_HASH = 5, MW_BYTES = 6, MW_REC = 7, MW_SEQ = 8 };

/* A typed refusal (Agreement A v1 `Result<T>`): code, owner, phase, key?, expected?, actual?. Player-safe text is made from
 * the code elsewhere; these fields are private evidence. All strings are canonical keys or short decimal values. */
typedef struct P3Refusal {
    char code[32];
    char owner[MW_KEY_MAX + 1];     /* a full id (wire keys are up to 63 bytes): never a truncated identity */
    char phase[24];
    char key[64];
    char expected[64];
    char actual[64];
} P3Refusal;
void p3_refuse(P3Refusal *r, const char *code, const char *owner, const char *phase, const char *key, const char *expected,
               const char *actual);
/* "REFUSED <code> owner=<owner> phase=<phase>[ key=..][ expected=..][ actual=..]" ; returns the length */
size_t p3_refusal_text(const P3Refusal *r, char *out, size_t cap);

/* ---- writer ---- */
typedef struct MwWriter {
    uint8_t *buf;
    size_t cap, len;
    int failed;                 /* sticky: 0 ok, else the first MW_E_* */
    unsigned depth;
    uint32_t nodes;             /* values written, the root included (MW_NODES_MAX) */
    struct {
        size_t countAt;         /* offset of the u32 count to patch */
        uint32_t n;
        uint8_t kind;           /* MW_REC / MW_SEQ */
        uint8_t wantValue;      /* REC: a key was written, its value is due */
        uint8_t lastLen;
        char last[MW_KEY_MAX + 1];
    } st[MW_DEPTH_MAX + 1];
} MwWriter;

enum { MW_OK = 0, MW_E_SPACE = 1, MW_E_KEY = 2, MW_E_ORDER = 3, MW_E_SHAPE = 4, MW_E_DEPTH = 5, MW_E_COUNT = 6, MW_E_TAG = 7,
       MW_E_TRUNC = 8, MW_E_TRAIL = 9, MW_E_MAGIC = 10, MW_E_FORMAT = 11, MW_E_BOOL = 12, MW_E_LEN = 13, MW_E_DOMAIN = 14,
       MW_E_SIZE = 15, MW_E_NODES = 16 };
const char *mw_error_name(int e);

int mw_key_ok(const char *k, size_t n);
void mw_begin(MwWriter *w, void *buf, size_t cap, const char *domain, uint16_t version);
void mw_key(MwWriter *w, const char *key);
void mw_u64(MwWriter *w, uint64_t v);
void mw_i64(MwWriter *w, int64_t v);
void mw_bool(MwWriter *w, int v);
void mw_k(MwWriter *w, const char *k);
void mw_hash(MwWriter *w, const uint8_t h[32]);
void mw_bytes(MwWriter *w, const void *p, size_t n);
void mw_rec_begin(MwWriter *w);
void mw_rec_end(MwWriter *w);
void mw_seq_begin(MwWriter *w);
void mw_seq_end(MwWriter *w);
/* key + value shorthands for records */
void mw_fu64(MwWriter *w, const char *key, uint64_t v);
void mw_fi64(MwWriter *w, const char *key, int64_t v);
void mw_fbool(MwWriter *w, const char *key, int v);
void mw_fk(MwWriter *w, const char *key, const char *k);
void mw_fhash(MwWriter *w, const char *key, const uint8_t h[32]);
/* closes the root record; 0 and *len, or the sticky MW_E_* (an unbalanced begin/end is MW_E_SHAPE) */
int mw_end(MwWriter *w, size_t *len);

/* ---- reader ---- */
typedef struct MwSpan { const uint8_t *p; size_t n; } MwSpan;     /* one value: tag + payload */
typedef struct MwDoc {
    char domain[MW_KEY_MAX + 1];
    uint16_t version;
    uint8_t format;
    MwSpan root;
} MwDoc;
/* full validation of a document (every rule above); 0 or MW_E_*; *at = byte offset of the first problem */
int mw_parse(const void *bytes, size_t n, MwDoc *doc, size_t *at);
/* field lookup in a REC value: 1 found, 0 absent, <0 not a record */
int mw_find(MwSpan rec, const char *key, MwSpan *val);
int mw_type(MwSpan v);
int mw_get_u64(MwSpan v, uint64_t *out);
int mw_get_i64(MwSpan v, int64_t *out);
int mw_get_bool(MwSpan v, int *out);
int mw_get_k(MwSpan v, char out[MW_KEY_MAX + 1]);
int mw_get_hash(MwSpan v, uint8_t out[32]);
uint32_t mw_count(MwSpan v);                /* elements of a REC or SEQ */
int mw_seq_at(MwSpan seq, uint32_t i, MwSpan *val);
int mw_rec_at(MwSpan rec, uint32_t i, char key[MW_KEY_MAX + 1], MwSpan *val);

/* a linear walk over the elements of a REC or SEQ (each element is sized once: no re-walk from the start per index) */
typedef struct MwIter { MwSpan c; size_t off; uint32_t i, n; } MwIter;
int mw_iter(MwSpan container, MwIter *it);              /* 0, or -1 when not a REC/SEQ */
/* the next element: 1 (key filled for a REC, may be NULL), 0 at the end */
int mw_next(MwIter *it, char key[MW_KEY_MAX + 1], MwSpan *val);

/* the canonical text of a document: domain@version{key=value,...}; u64 decimal, i64 decimal WITH its sign (+5, -5, +0: never
 * the text of a u64), true/false, 'key',
 * #<64 hex>, x"<hex>", [a,b], {k=v}. Deterministic: the golden transcripts compare it. Returns the length needed. */
size_t mw_dump(const void *bytes, size_t n, char *out, size_t cap);
/* SHA-256 of the document bytes, lowercase hex */
void mw_digest_hex(const void *bytes, size_t n, char hex[65]);
void mw_digest(const void *bytes, size_t n, uint8_t out[32]);

/* ---- schemas: closed records with typed required/optional fields ---- */
typedef struct MwSchema MwSchema;
typedef struct MwField {
    const char *key;
    uint8_t type;
    uint8_t required;
    const MwSchema *sub;        /* REC: its schema; SEQ: the schema of REC elements (NULL: any) */
    uint8_t elemType;           /* SEQ: the element type (0: any) */
} MwField;
struct MwSchema {
    const char *name;
    const MwField *fields;      /* sorted by key */
    unsigned count;
};
/* 0, or a refusal: SCHEMA_UNKNOWN_KEY, SCHEMA_MISSING, SCHEMA_TYPE (key = the dotted path) */
int mw_check(MwSpan rec, const MwSchema *s, P3Refusal *why);
#endif
