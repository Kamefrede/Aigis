/* Canonical codecs of the contract records (docs/p3/MODPROOF.md "Codecs"): the launch plan v2 (multiple contributors, one
 * owner per composite decision: REVIEW §3 "Plan v2 needs multiple contributors"), the proof receipt of the harness, the action
 * receipt of Agreement A v1, the participant record of Agreement C v1, and Bind/Epoch. Every record is a modwire document with a
 * closed schema; pc_validate adds the semantic rules a schema cannot say (order, uniqueness, ownership). */
#ifndef P3MOD_MODCODEC_H
#define P3MOD_MODCODEC_H
#include "modwire.h"

/* Agreement A v1 Bind / Epoch, as values (wire: records `bind`, `epoch`) */
typedef struct P3Bind {
    uint64_t session;
    uint8_t plan[32];
    uint8_t content[32];
    char scenario[MW_KEY_MAX + 1];
    uint64_t generation;
} P3Bind;
typedef struct P3Epoch {
    P3Bind bind;
    uint64_t run, attempt, battle, worldRevision;
} P3Epoch;
void pc_write_bind(MwWriter *w, const P3Bind *b);           /* a REC value */
void pc_write_epoch(MwWriter *w, const P3Epoch *e);
int pc_read_bind(MwSpan rec, P3Bind *b);
int pc_read_epoch(MwSpan rec, P3Epoch *e);

/* launch plan v2 */
#define PC_CONTRIB_MAX 32u
#define PC_DECISION_MAX 32u
#define PC_OWNERS_MAX 8u
typedef struct PcContributor {
    char id[MW_KEY_MAX + 1];
    char kind[MW_KEY_MAX + 1];      /* rules | data | files | textures | script */
    uint64_t order;                 /* the frozen bounded order (D4: order then id) */
    uint64_t version;
    uint8_t digest[32];
} PcContributor;
typedef struct PcDecision {
    char site[MW_KEY_MAX + 1];
    char mode[16];                  /* exclusive | reducer */
    unsigned owners;
    char owner[PC_OWNERS_MAX][MW_KEY_MAX + 1];
} PcDecision;
typedef struct PcPlan {
    P3Bind bind;
    char profile[MW_KEY_MAX + 1];
    unsigned contributors, decisions;
    PcContributor contributor[PC_CONTRIB_MAX];
    PcDecision decision[PC_DECISION_MAX];
} PcPlan;
size_t pc_plan_encode(const PcPlan *p, void *buf, size_t cap);     /* 0 on overflow or a non-canonical input */
int pc_plan_decode(const void *bytes, size_t n, PcPlan *p, P3Refusal *why);

/* the proof receipt (tools/p3/modproof.py writes it, this validates it) */
/* the action receipt (Agreement A v1 Receipt) */
#define PC_STATUS_APPLIED "applied"
#define PC_STATUS_REJECTED "rejected"
#define PC_STATUS_CANCELLED "cancelled"
size_t pc_action_receipt_encode(uint64_t ticket, const char *status, const int64_t *actual, const char *reason, void *buf, size_t cap);

/* the participant record (Agreement C v1 Participant, without the callbacks) */
#define PC_USES_MAX 8u
#define PC_AFTER_MAX 8u
typedef struct PcParticipant {
    char owner[MW_KEY_MAX + 1];
    uint64_t version;
    int required;
    unsigned uses;
    char use[PC_USES_MAX][MW_KEY_MAX + 1];      /* managed_save exact_load adopt migrate export rematch_b operation_o */
    uint64_t maxBytes[PC_USES_MAX];
    unsigned after;
    char afterOwner[PC_AFTER_MAX][MW_KEY_MAX + 1];
} PcParticipant;
size_t pc_participant_encode(const PcParticipant *p, void *buf, size_t cap);
int pc_participant_decode(const void *bytes, size_t n, PcParticipant *p, P3Refusal *why);

/* any contract document: parse + schema by (domain, version) + the semantic rules; 0 or a refusal (UNKNOWN_DOMAIN, the
 * SCHEMA_* codes, and per domain: plan ORDER / DUPLICATE_ID / UNKNOWN_OWNER / CONFLICT_DECISION / MODE; receipt STATUS /
 * WITNESS_ORDER; participant USE / LIMIT / SELF_EDGE) */
int pc_validate(const void *bytes, size_t n, P3Refusal *why);
const MwSchema *pc_schema(const char *domain, unsigned version);
#endif
