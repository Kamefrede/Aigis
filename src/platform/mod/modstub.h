/* Stage-0b STUBS of the three contracts (docs/p3/MODAPI-CONTRACTS.md Agreements A/B/C v1; REVIEW §5-7; docs/p3/MODPROOF.md
 * "Stubs"). They are NOT linked into the game: tools/p3/tests/modstub_client.c links them and prints the golden cross-interface
 * transcripts (tools/p3/tests/modproof/golden/). Each stub keeps the contract's ownership, ordering, refusal and epoch rules with
 * in-memory state only, so a later lane replaces one stub by the native owner and the same transcript must still come out.
 * Bounded, allocation-free, single owner thread, no callbacks under a held fence. */
#ifndef P3MOD_MODSTUB_H
#define P3MOD_MODSTUB_H
#include "modcodec.h"

/* ------------------------------------------------------------------ transcript */
typedef struct P3Tx {
    char *buf;
    size_t cap, len;
    unsigned lines;
    int overflow;
} P3Tx;
void p3tx_init(P3Tx *t, char *buf, size_t cap);
void p3tx_line(P3Tx *t, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
void p3tx_refusal(P3Tx *t, const char *what, const P3Refusal *r);

/* ------------------------------------------------------------------ Agreement A v1: broker */
#define AB_ROOTS_MAX 32u
#define AB_FACTS_MAX 128u
#define AB_TICKETS_MAX 16u
/* the byte bound of one sealed batch: AB_FACTS_MAX facts of at most 79 bytes + AB_TICKETS_MAX receipts of at most 62 bytes + the
 * frame (MODAPI-CONTRACTS.md "Stub bounds"); a barrier encodes into scratch first and commits nothing when it does not fit */
#define AB_BATCH_BYTES 16384u
/* A checked drain receipt (MODAPI-CONTRACTS.md "Cross-owner handoff"): what a frozen attempt holds at the fence. The coordinator reads
 * it to decide: release (resume the SAME attempt unchanged: a non-destructive save, a refused or cancelled load) or invalidate
 * (commit a new epoch). `state` digests every ordinal, so a release is refused if anything moved while frozen. */
typedef struct AbDrain {
    uint64_t attempt, fence, publicSeq, worldRevision, lastTick, serial;
    unsigned openRoots, tickets, held, queued;
    uint8_t state[32];
} AbDrain;
typedef struct AbToken { uint64_t attempt; uint32_t slot, nonce; } AbToken;     /* opaque to clients; never a Luau double */
typedef struct AbRoot {
    int used;
    uint32_t nonce;
    uint64_t serial;
    char kind[16];           /* regular | interrupt | child */
    int parent;              /* slot of the parent root, -1 */
    int state;               /* 1 reserved, 2 accepted, 3 cancelled, 4 closed */
    int suspended;           /* an interrupt is running on top of it */
    int paid;                /* a root that debits; an interrupt is linked, never a second paid root */
    unsigned children;       /* registered child work not yet retired */
    unsigned captured;
} AbRoot;
typedef struct AbBroker {
    P3Epoch epoch;
    P3Tx *tx;
    uint64_t serial, nonce, publicSeq, lastTick, tick;
    int ticked, frozen, ended;
    int broken;              /* fail-stop: an invariant broke (a reserved mandatory fact found no slot); every call is refused */
    uint64_t fence, fenceSerial;
    unsigned reservedFacts;  /* mandatory facts promised and not yet queued: header+finish per root, retire per child, Ended once */
    size_t batchCap;         /* test hook: the scratch size of the next barriers (0 = AB_BATCH_BYTES) */
    AbRoot root[AB_ROOTS_MAX];
    struct { int root; char kind[24]; } held[AB_FACTS_MAX];      /* captured under a reservation, unpublished */
    unsigned nheld;
    struct { char kind[24]; uint64_t serial; char detail[24]; } fifo[AB_FACTS_MAX];   /* accepted, waiting for the barrier */
    unsigned nfifo;
    struct { int used; uint64_t id; char owner[24]; char action[24]; int64_t arg; uint64_t expectedWorld; } ticket[AB_TICKETS_MAX];
    uint64_t nextTicket;
} AbBroker;
void ab_init(AbBroker *b, const P3Epoch *e, P3Tx *tx);
int ab_reserve(AbBroker *b, const char *kind, const AbToken *parent, AbToken *out, P3Refusal *why);
int ab_capture(AbBroker *b, const AbToken *t, const char *kind, P3Refusal *why);
int ab_accept(AbBroker *b, const AbToken *t, P3Refusal *why);
int ab_cancel(AbBroker *b, const AbToken *t, const char *reason, P3Refusal *why);
int ab_child_retire(AbBroker *b, const AbToken *child, const char *disposition, P3Refusal *why);   /* applied | cancelled */
int ab_close(AbBroker *b, const AbToken *t, const char *outcome, P3Refusal *why);
int ab_terminal(AbBroker *b, const char *reason, P3Refusal *why);
int ab_request(AbBroker *b, const char *owner, const char *action, int64_t arg, uint64_t expectedWorld, uint64_t *ticket, P3Refusal *why);
int ab_barrier(AbBroker *b, const char *kind, uint64_t tick, P3Refusal *why);
int ab_freeze(AbBroker *b, uint64_t *fence, P3Refusal *why);
int ab_drain(AbBroker *b, uint64_t fence, AbDrain *out, P3Refusal *why);
/* the non-invalidating release: single use, the fence and an unchanged drain receipt; the attempt, its tokens and tickets go on */
int ab_release(AbBroker *b, uint64_t fence, const AbDrain *d, P3Refusal *why);
int ab_invalidate(AbBroker *b, uint64_t fence, const char *reason, P3Refusal *why);

/* ------------------------------------------------------------------ Agreement B v1: publisher */
#define BP_KEYS_MAX 16u
#define BP_PATCH_MAX 16u
#define BP_GENS 4u
#define BP_LEASES_MAX 16u
typedef struct BpPatch {
    char owner[24];
    char product[24];        /* e.g. btl/battle/skill.tbl#1 */
    char key[32];            /* row.field, e.g. agi.power */
    int64_t expected;        /* the pristine value the author saw */
    int64_t value;
    int64_t lo, hi;          /* the semantic range of the field */
} BpPatch;
typedef struct BpGen {
    int state;               /* 0 free, 1 staged, 2 loading, 3 live, 4 retiring, 5 retired */
    uint64_t gen, loadEpoch;
    unsigned pins;
    unsigned nkeys;
    char product[BP_KEYS_MAX][24];
    char key[BP_KEYS_MAX][32];
    int64_t value[BP_KEYS_MAX];
    unsigned loaded;         /* bit per distinct product index witnessed */
    unsigned nproducts;
    char products[4][24];
} BpGen;
typedef struct BpLease { uint64_t gen, loadEpoch; uint32_t slot, serial; } BpLease;
typedef struct BpPublisher {
    P3Tx *tx;
    unsigned npristine;
    char pproduct[BP_KEYS_MAX][24];
    char pkey[BP_KEYS_MAX][32];
    int64_t pvalue[BP_KEYS_MAX];
    BpGen g[BP_GENS];
    int live, loading;       /* slot indices, -1 */
    uint64_t nextGen, loadEpoch;
    uint32_t leaseSerial;
    struct { int used; uint32_t serial; int slot; char reader[24]; } lease[BP_LEASES_MAX];
} BpPublisher;
void bp_init(BpPublisher *p, P3Tx *tx);
int bp_pristine(BpPublisher *p, const char *product, const char *key, int64_t value);
int bp_prepare(BpPublisher *p, const BpPatch *patches, unsigned n, int *frozenSlot, P3Refusal *why);
int bp_begin_load(BpPublisher *p, int frozenSlot, const char *reason, P3Refusal *why);
int bp_source(BpPublisher *p, const char *product, P3Refusal *why);
int bp_loaded(BpPublisher *p, const char *product, P3Refusal *why);
int bp_publish(BpPublisher *p, P3Refusal *why);
int bp_abort(BpPublisher *p, const char *reason);
int bp_pin(BpPublisher *p, const char *reader, BpLease *out, P3Refusal *why);
int bp_read(BpPublisher *p, const BpLease *l, const char *key, int64_t *value, P3Refusal *why);
int bp_release(BpPublisher *p, const BpLease *l, P3Refusal *why);
int bp_retire(BpPublisher *p, uint64_t gen, P3Refusal *why);
int bp_reuse(BpPublisher *p, uint64_t gen, P3Refusal *why);     /* storage reuse: only after the last reader drained */

/* ------------------------------------------------------------------ Agreement C v1: state participants and transport */
#define CS_PART_MAX 8u
#define CS_PART_BYTES 64u        /* the physical bound of one part in the stub; the declared per-use budget is checked as well */
typedef struct CsOps {
    /* capture(use) -> canonical bytes; validate(use, bytes) -> 0 or refusal code; commit(bytes) infallible */
    int (*capture)(void *self, const char *use, uint8_t *out, size_t cap, size_t *len);
    const char *(*validate)(void *self, const char *use, const uint8_t *in, size_t n);
    void (*commit)(void *self, const uint8_t *in, size_t n);
    void *self;
} CsOps;
typedef struct CsPair {
    int present;
    uint64_t generation;
    uint8_t manifest[32];
    unsigned nparts;
    char owner[CS_PART_MAX][MW_KEY_MAX + 1];   /* full ids: never a truncated identity */
    uint8_t bytes[CS_PART_MAX][CS_PART_BYTES];
    size_t len[CS_PART_MAX];
} CsPair;
typedef struct CsState {
    P3Tx *tx;
    int sealed;
    unsigned nreg;
    PcParticipant reg[CS_PART_MAX];
    CsOps ops[CS_PART_MAX];
    unsigned order[CS_PART_MAX];
    /* the in-memory "card": the installed pair and the durable journal */
    CsPair installed, candidate, prepared;
    int journal;             /* 0 none, 1 pending (old,new) before the decision, 2 durable commit decision */
    int phase;               /* CS_IDLE, CS_SAVE (begin..publish), CS_LOAD_READY (prepare..apply|cancel): one exclusive operation */
    uint64_t op, opSerial;   /* the token of the open operation; a call with another token is STALE_OP */
    int txnEdge;             /* the last edge reached by the open transaction */
    uint64_t txnExpected;
    char txnUse[MW_KEY_MAX + 1];
} CsState;
enum { CS_IDLE = 0, CS_SAVE = 1, CS_LOAD_READY = 2 };
void cs_init(CsState *s, P3Tx *tx);
int cs_register(CsState *s, const PcParticipant *p, const CsOps *ops, P3Refusal *why);
int cs_seal(CsState *s, P3Refusal *why);
/* every operation has a phase and a use token: begin -> publish (SAVE), prepare_load -> apply | cancel_load (LOAD_READY) */
int cs_begin(CsState *s, const char *use, uint64_t expectedGeneration, uint64_t *op, P3Refusal *why);
/* runs the publication edges up to `stopAfter` (a crash/kill injected after that edge: the process is gone, only the journal
 * and the card remain); "" runs to the end. A capture failure aborts the whole transaction (nothing partial is kept). */
int cs_publish(CsState *s, uint64_t op, const char *stopAfter, P3Refusal *why);
const char *cs_abort(CsState *s);               /* aborted | already-committed | recovery-required | none */
const char *cs_recover(CsState *s);             /* clean | restored-old | finished-new | quarantined (a decided pair that fails its manifest) */
/* validates the COMPLETE directory (unknown, duplicate, missing required, over-budget parts, then every part) before anything is
 * committed, and keeps an immutable prepared copy that apply commits */
int cs_prepare_load(CsState *s, uint64_t *op, P3Refusal *why);
int cs_cancel_load(CsState *s, uint64_t op, const char *reason, P3Refusal *why);
int cs_apply(CsState *s, uint64_t op, P3Refusal *why);
#endif
