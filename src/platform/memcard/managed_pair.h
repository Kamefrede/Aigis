/* The managed save pair: Agreement C v1 durable transport, native (order 1 lane C1a; docs/p3/MODAPI-CONTRACTS.md §7,
 * docs/p3/MANAGED-SAVES.md). BEHIND AN INTERNAL FLAG: compiled only with -DP3_MODSAVE_INTERNAL=ON (off in every player build).
 *
 * A pair = the ordinary PS2 save image (the game's own files: data, icon.ico, icon.sys, byte for byte what the game wrote) + the
 * mod sidecar (participant parts) + a manifest binding both, published as ONE generation of a managed slot. Managed slots live in
 * their own namespace, never in an ordinary card directory:
 *
 *     <save root>/orpheus-managed/v1/<profile>/<card>/journey-<NN>/
 *         current                  P3MW p3.pair.current v1: {dir, generation, manifest}   (the one atomic switch)
 *         journal                  P3MW p3.pair.journal v1: the open transaction (pending | decided)
 *         g<gen>-<nonce>/          a generation: the game files + orpheus.parts (p3.pair.parts v1) + orpheus.manifest (p3.pair v1)
 *
 * Publication (REVIEW §7.1 item 3): locked -> pending (journal written BEFORE the staging folder exists) -> staging (the game's
 * create/write ops routed into the private generation folder) -> verified (every file re-read and hashed against the owned bytes,
 * files and folder flushed) -> decision (journal `decided` with the manifest hash, durable) -> installed (`current` replaced
 * atomically and durably) -> acknowledged (only now does the game's final poll see success) -> cleanup (old generation, journal).
 * Recovery runs before ANY managed access: pending -> the old pair (or its absence) stays, the owned staging folder goes;
 * decided -> the verified new pair is finished. Anything else (torn journal, unverifiable generation, unknown folder) is preserved
 * and refused (RECOVERY_REQUIRED / INTEGRITY), never "latest timestamp", never a synthesized mix.
 *
 * Loads verify the whole pair (manifest = current's hash, every file's size and hash, every part's hash) and validate every
 * participant part in scratch before any mutation; refusals (missing required, unknown required, corrupt, failed validation)
 * preserve everything, refuse the armed resume and name the safe retail path. Ordinary slots are never read to "recover" a
 * sidecar: no attachment by matching bytes.
 *
 * All durable operations go through MprFs: the native one (managed_pair_fs.c) or a test wrapper that injects a kill, a full disk
 * or an I/O error at any operation (tools/p3/tests/managed_pair_test.c). Single owner thread; no callbacks under the slot lock
 * other than the participants' bounded capture/validate/commit. */
#ifndef P4PC_MANAGED_PAIR_H
#define P4PC_MANAGED_PAIR_H
#include <stddef.h>
#include <stdint.h>
#include "../mod/modcodec.h"

#define MPR_FORMAT 1u
#define MPR_PATH_CAP 1024u
#define MPR_PROFILE_MAX 32u
#define MPR_SLOTS 16u
#define MPR_PARTS_MAX 8u                    /* registered participants (+ carried unknown optional parts) */
#define MPR_PART_BYTES 65536u               /* Mod.Saved budget: 64 KiB serialized per owner */
#define MPR_FILE_BYTES (256u * 1024u)       /* one game file (US image 36,182 bytes; icon.ico/icon.sys from the disc) */
#define MPR_FILES 3u                        /* the exact completed-file set: image, icon.ico, icon.sys */
#define MPR_DOC_BYTES (MPR_PARTS_MAX * (MPR_PART_BYTES + 128u) + 1024u)

/* ------------------------------------------------------------------ durable primitives */
enum { MPR_ABSENT = 0, MPR_FILE = 1, MPR_DIR = 2 };
typedef struct MprFs {
    void *self;
    int (*kind)(void *self, const char *path);                              /* MPR_ABSENT/FILE/DIR, -1 other (link) or error */
    int (*mkdir)(void *self, const char *path);                             /* one folder; 0 or -1 (errno) */
    int (*create)(void *self, const char *path);                            /* exclusive create of an empty file */
    int (*write_at)(void *self, const char *path, uint64_t off, const void *p, size_t n);   /* existing file */
    int (*read)(void *self, const char *path, void *buf, size_t cap, size_t *n);           /* whole file (> cap: EFBIG) */
    int (*sync_file)(void *self, const char *path);                         /* the file's bytes on the device */
    int (*sync_dir)(void *self, const char *path);                          /* the folder's entries on the device */
    int (*replace)(void *self, const char *from, const char *to);           /* atomic, durable file replace (same folder) */
    int (*remove)(void *self, const char *path);                            /* a file */
    int (*rmdir)(void *self, const char *path);                             /* an empty folder */
    int (*list)(void *self, const char *path, void (*visit)(const char *name, void *user), void *user);
    int (*lock)(void *self, const char *path, uintptr_t token[2]);          /* other processes: EBUSY */
    void (*unlock)(void *self, uintptr_t token[2]);
} MprFs;
const MprFs *mpr_fs_native(void);

/* ------------------------------------------------------------------ participants (Agreement C v1 Participant) */
typedef struct MprOps {
    /* capture(use) -> canonical bytes (<= the declared budget); validate(use, bytes) -> NULL or a refusal code; commit infallible */
    int (*capture)(void *self, const char *use, uint8_t *out, size_t cap, size_t *len);
    const char *(*validate)(void *self, const char *use, const uint8_t *in, size_t n);
    void (*commit)(void *self, const uint8_t *in, size_t n);
    void *self;
} MprOps;

/* ------------------------------------------------------------------ the coordinator */
typedef struct MprFileBuf {
    char name[40];                      /* the game's basename (BASLUS-21621Save3, icon.ico, icon.sys) */
    const char *role;                   /* image | icon.ico | icon.sys */
    int created, written;
    uint8_t *bytes;                     /* owned shadow of the staged file (MPR_FILE_BYTES) */
    size_t len;
} MprFileBuf;
typedef struct MprPart {
    char owner[MW_KEY_MAX + 1];
    uint64_t schema;
    int required;
    size_t len;
    uint8_t *bytes;                     /* MPR_PART_BYTES */
} MprPart;
typedef struct MprPairInfo {            /* a verified generation (listing = this summary only) */
    int present;
    uint64_t generation;
    char dir[48];
    uint8_t manifest[32], lineage[32];
    int hasParent;
    uint8_t parent[32];
    size_t fileLen[MPR_FILES];
    uint8_t fileHash[MPR_FILES][32];
} MprPairInfo;

typedef struct Mpr {
    const MprFs *fs;
    char root[MPR_PATH_CAP];            /* <save root>/orpheus-managed/v1/<profile> */
    char profile[MPR_PROFILE_MAX + 1];
    uint64_t (*nonce)(void *user);      /* unique transaction nonces (native: clock + counter; tests: a counter) */
    void *nonceUser;
    /* registry */
    int sealed;
    unsigned nreg;
    PcParticipant reg[MPR_PARTS_MAX];
    MprOps ops[MPR_PARTS_MAX];
    unsigned order[MPR_PARTS_MAX];
    /* unknown optional parts of the last applied load, carried into the next generation of that slot (never dropped) */
    char carrySlot[64];
    unsigned ncarry;
    MprPart carry[MPR_PARTS_MAX];
    /* the open transaction (one exclusive state operation at a time) */
    int busy;
    int edge;                           /* last publication edge reached, -1 */
    char card[8];
    unsigned index;
    char slotDir[MPR_PATH_CAP];
    uintptr_t lockToken[2];
    int locked;
    uint64_t txnNonce, oldGeneration, newGeneration;
    MprPairInfo old;
    char genName[48];
    MprFileBuf file[MPR_FILES];
    uint8_t *scratch;                   /* MPR_DOC_BYTES: documents */
    uint8_t *scratch2;                  /* MPR_FILE_BYTES: re-reads */
    MprPart part[MPR_PARTS_MAX];
    unsigned nparts;
    /* evidence for tests and the log: the last refusal */
    P3Refusal last;
    unsigned recoveries, publishes;
} Mpr;

/* root: <save root>/orpheus-managed/v1/<profile> is created below `save_root`. 0 or -1 (why). */
int mpr_init(Mpr *m, const MprFs *fs, const char *save_root, const char *profile, uint64_t (*nonce)(void *), void *nonceUser,
             P3Refusal *why);
void mpr_free(Mpr *m);
int mpr_register(Mpr *m, const PcParticipant *p, const MprOps *ops, P3Refusal *why);
int mpr_seal(Mpr *m, P3Refusal *why);
const char *mpr_order(const Mpr *m, unsigned i);

/* the slot of a game folder name: Journey `BASLUS-21621Save<N>` only; SaveG (Answer), the alternate ids and other games are refused */
int mpr_slot_of(const char *gameFolder, unsigned *index);

/* Recovery before any managed access. Result: "clean" | "restored-old" | "finished-new"; NULL = refused (why: RECOVERY_REQUIRED,
 * everything preserved). mpr_recover_card runs every slot of a card. */
const char *mpr_recover(Mpr *m, const char *card, unsigned index, P3Refusal *why);
int mpr_recover_card(Mpr *m, const char *card, P3Refusal *why);
/* the verified installed generation (recovers first); 0 with info->present 0 when the slot has none; -1 refused */
int mpr_status(Mpr *m, const char *card, unsigned index, MprPairInfo *info, P3Refusal *why);

/* ---- a save (Use managed_save): the game's own op sequence, routed ---- */
/* expectedGeneration: MPR_ANY_GENERATION, or the generation the caller saw (0 = absent) */
#define MPR_ANY_GENERATION UINT64_MAX
int mpr_begin(Mpr *m, const char *card, unsigned index, uint64_t expectedGeneration, P3Refusal *why);
int mpr_in_txn(const Mpr *m);
/* the game's create: 0 created, 1 existed in the old generation (EEXIST for the game; its bytes are the seed), -1 refused */
int mpr_route_create(Mpr *m, const char *file, P3Refusal *why);
/* the game's write at an offset; 0, or -1 (why: ROUTE_MISS, BOUNDS, IO, NOSPACE). Bounded: offset + size <= MPR_FILE_BYTES */
int mpr_route_write(Mpr *m, const char *file, uint64_t offset, const void *data, size_t size, P3Refusal *why);
/* 1 when the exact completed-file set is staged (the game's last write) */
int mpr_complete(const Mpr *m);
/* seal + publish. stopAfter: "" or an edge name (tests: a kill after that edge). 0 = acknowledged (the game may report success);
 * -1 = failed before the decision (cancelled, the old pair stays); -2 = failed after the decision (recovery finishes the new
 * pair; new writes are blocked until it ran) */
int mpr_publish(Mpr *m, const char *stopAfter, P3Refusal *why);
/* aborted | already-committed | recovery-required | none */
const char *mpr_abort(Mpr *m);
/* the process died: drop the in-memory transaction without touching the card (tests) */
void mpr_forget(Mpr *m);

/* ---- a load (Use exact_load) ---- */
typedef struct MprLoad {
    int ready;
    char card[8];
    unsigned index;
    MprPairInfo info;
    uint8_t *file[MPR_FILES];           /* owned verified copies */
    size_t len[MPR_FILES];
    unsigned nparts;
    MprPart part[MPR_PARTS_MAX];
    int partReg[MPR_PARTS_MAX];         /* registry index, -1 = an unknown optional part (carried) */
} MprLoad;
/* verify + validate everything in scratch; 0 ready, -1 refused (the prior world unchanged; why names the case) */
int mpr_prepare_load(Mpr *m, const char *card, unsigned index, MprLoad *out, P3Refusal *why);
/* commit every participant in sealed order (infallible); unknown optional parts are carried into the slot's next generation */
void mpr_apply(Mpr *m, MprLoad *l);
void mpr_load_free(MprLoad *l);
/* the refusal's player text: what happened, what was kept, the safe retail path */
size_t mpr_refusal_advice(const P3Refusal *r, char *out, size_t cap);

/* the generation folder of a verified pair, for a game read of one of its files (0 / -1) */
int mpr_file_path(const Mpr *m, const char *card, unsigned index, const MprPairInfo *info, const char *file, char *out, size_t cap);
#endif
