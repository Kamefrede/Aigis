/* Profile capability manifests and old-client refusal (docs/p3/MODPROOF.md "Capability manifests"; REVIEW §3 "Join blocker",
 * §3.2 "a generated ceiling over a closed set of member IDs/revisions", §8 "Refuse any unavailable member at check/boot").
 *
 * The catalog is config/modapi/capabilities.tsv, generated into modcaps_table.inc. A client (a package, a script's ceiling, the
 * CLI, a test client) states the contract version it was built against and the members it needs; the same function answers at
 * check (CLI) and at boot (host), so check and arm cannot disagree. Refusal order is canonical: the version first, then the needs
 * sorted by member id, so a shuffled request gives the same first refusal. */
#ifndef P3MOD_MODCAPS_H
#define P3MOD_MODCAPS_H
#include "modwire.h"

/* The contract version of Agreements A/B/C v1 (docs/p3/MODAPI-CONTRACTS.md). A client of another major, or of a newer minor,
 * is refused; so is a client whose wire format is older than MW_FORMAT_MIN. Distinct from the private formats (site ABI,
 * provider ABI, plan format 1, persistence formats), which are never negotiated by a client. */
#define MC_CONTRACT_MAJOR 1u      /* the client-negotiated bundle "contracts 1.1" (parent decisions 12/13, 12/14): a client declares the bundle; */
#define MC_CONTRACT_MINOR 1u      /* another major is refused, a newer minor than the host is refused, an older minor is accepted.          */
                                  /* 1.1 = A v1.1 + B v1 + C v1.1: K12.3 freeze / checked drain receipt / release / new epoch and K12.4 save
                                   * and load phases with operation tokens (MODAPI-CONTRACTS.md §12); 1.0 clients are accepted for 1.0 */
#define MC_AGREEMENT_A 1u         /* the per-agreement MAJOR versions inside the bundle (docs/p3/MODAPI-CONTRACTS.md §2); minors: the bundle's */
#define MC_AGREEMENT_B 1u
#define MC_AGREEMENT_C 1u

enum { MC_T_LX = 1, MC_T_L64 = 2, MC_T_W32 = 4, MC_T_W64 = 8, MC_T_ANDROID = 16 };
enum { MC_P_PLAYER = 1, MC_P_DEV = 2, MC_P_PROOF = 4, MC_P_STUB = 8 };

typedef struct McMember {
    const char *id;
    const char *kind;
    const char *tier;
    uint16_t revision;
    uint8_t targets;
    uint8_t profiles;
    const char *owner;
} McMember;

#define MC_NEEDS_MAX 64u
typedef struct McNeed {
    char id[MW_KEY_MAX + 1];
    uint16_t minRevision;
    uint8_t optional;
} McNeed;
typedef struct McRequest {
    char client[MW_KEY_MAX + 1];
    uint16_t major, minor;
    uint8_t wire;                    /* the client's wire format */
    unsigned count;
    McNeed needs[MC_NEEDS_MAX];
} McRequest;
typedef struct McResolved {
    unsigned granted, absent;        /* absent = optional needs that are unavailable here (the client must guard them) */
    const McMember *grantedMembers[MC_NEEDS_MAX];
    char absentIds[MC_NEEDS_MAX][MW_KEY_MAX + 1];
} McResolved;

const McMember *mc_catalog(unsigned *count);
const McMember *mc_find(const char *id);
int mc_available(const McMember *m, unsigned target, unsigned profile);
int mc_target_bit(const char *name);           /* "lx" -> MC_T_LX, 0 unknown */
int mc_profile_bit(const char *name);
const char *mc_target_name(unsigned bit);
const char *mc_profile_name(unsigned bit);

/* 0 = every required need granted (*out filled); else a refusal: OLD_CLIENT / NEWER_CLIENT (version or wire), DUPLICATE_NEED,
 * UNKNOWN_MEMBER, UNAVAILABLE (key = member, expected = target/profile), REVISION (expected/actual revisions), BAD_REQUEST. */
int mc_check(const McRequest *req, unsigned target, unsigned profile, McResolved *out, P3Refusal *why);
/* the same from a wire document `p3.need` v1 {client='k', major=u64, minor=u64, needs=[{id='k', min=u64, optional=bool}]}:
 * an undecodable document, or one in an older wire format, is refused before its needs are read */
int mc_check_doc(const void *bytes, size_t n, unsigned target, unsigned profile, McResolved *out, P3Refusal *why);
size_t mc_request_encode(const McRequest *req, void *buf, size_t cap);
/* the manifest of one (target, profile): `p3.caps` v1 {contract={major,minor}, profile='k', target='k', wire={max,min},
 * members=[{id, kind, owner, rev, tier}] of the AVAILABLE members, sorted}. Returns the length, 0 on overflow. */
size_t mc_manifest(unsigned target, unsigned profile, void *buf, size_t cap);
#endif
