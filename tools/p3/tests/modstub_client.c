/* The linked test client of the stage-0b stubs (docs/p3/MODPROOF.md): codec units, capability manifests, cross-language vectors and
 * the golden cross-interface transcripts of Agreements A/B/C v1 (tools/p3/tests/modproof/golden/<name>.txt).
 *
 *   modstub_client units                       codec / manifest / refusal unit checks; last line "units: N checks, F failed"
 *   modstub_client golden NAME                 print one transcript (plan-refusal child-interrupt-terminal save-load-cancel
 *                                              generation-retire retry-stale-token capabilities stub-bounds joint-handshake)
 *   modstub_client vectors                     name<TAB>hex<TAB>canonical text of fixed documents (tools/p3/modwire.py --check-vectors)
 *   modstub_client validate FILE...            pc_validate every wire file (receipts written by tools/p3/modproof.py): OK / REFUSED
 *   modstub_client need TARGET PROFILE FILE    mc_check_doc of a `p3.need` document: GRANTED ... / REFUSED ...
 *   modstub_client corpus FILE                 the P3MW strictness corpus (tools/p3/modwire.py --write-corpus): every document must get
 *                                              the SAME code at the SAME offset as Python; prints the mismatches and a count
 * Run by tools/p3/tests/modproof_host.sh on lx, l64, w32 and w64: every output must be byte-identical across targets. */
#include "modcaps.h"
#include "modcodec.h"
#include "modstub.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char gTxBuf[65536];
static P3Tx gTx;
static unsigned gChecks, gFailed;

#define CHECK(cond, what)                                                                                                       \
    do {                                                                                                                        \
        gChecks++;                                                                                                              \
        if (!(cond)) { gFailed++; printf("FAIL %s (line %d)\n", what, __LINE__); }                                              \
    } while (0)

static void fill_hash(uint8_t h[32], uint8_t seed)
{
    for (unsigned i = 0; i < 32; i++) h[i] = (uint8_t)(seed + i * 7u);
}

static void demo_bind(P3Bind *b)
{
    memset(b, 0, sizeof *b);
    b->session = 7;
    fill_hash(b->plan, 1);
    fill_hash(b->content, 2);
    snprintf(b->scenario, sizeof b->scenario, "journey");
    b->generation = 1;
}

static void dump_doc(const char *label, const uint8_t *buf, size_t n)
{
    static char text[8192];
    char hex[65];

    mw_dump(buf, n, text, sizeof text);
    mw_digest_hex(buf, n, hex);
    hex[16] = '\0';
    p3tx_line(&gTx, "%s %s sha=%s", label, text, hex);
}

/* ------------------------------------------------------------------ plans */
static void plan_two(PcPlan *p, int conflict)
{
    memset(p, 0, sizeof *p);
    demo_bind(&p->bind);
    snprintf(p->profile, sizeof p->profile, "player");
    p->contributors = 2;
    snprintf(p->contributor[0].id, sizeof p->contributor[0].id, "stronger-agi");
    snprintf(p->contributor[0].kind, sizeof p->contributor[0].kind, "data");
    p->contributor[0].order = 10;
    p->contributor[0].version = 1;
    fill_hash(p->contributor[0].digest, 3);
    snprintf(p->contributor[1].id, sizeof p->contributor[1].id, "skill-names");
    snprintf(p->contributor[1].kind, sizeof p->contributor[1].kind, "data");
    p->contributor[1].order = 20;
    p->contributor[1].version = 2;
    fill_hash(p->contributor[1].digest, 4);
    p->decisions = 1;
    snprintf(p->decision[0].site, sizeof p->decision[0].site, "damage.before_clamp");
    snprintf(p->decision[0].mode, sizeof p->decision[0].mode, "exclusive");
    p->decision[0].owners = conflict ? 2 : 1;
    snprintf(p->decision[0].owner[0], sizeof p->decision[0].owner[0], "stronger-agi");
    snprintf(p->decision[0].owner[1], sizeof p->decision[0].owner[1], "skill-names");
}

static void need_req(McRequest *r, const char *client, unsigned major, unsigned minor, unsigned wire)
{
    memset(r, 0, sizeof *r);
    snprintf(r->client, sizeof r->client, "%s", client);
    r->major = (uint16_t)major;
    r->minor = (uint16_t)minor;
    r->wire = (uint8_t)wire;
}

static void add_need(McRequest *r, const char *id, unsigned min, int optional)
{
    snprintf(r->needs[r->count].id, sizeof r->needs[0].id, "%s", id);
    r->needs[r->count].minRevision = (uint16_t)min;
    r->needs[r->count].optional = (uint8_t)optional;
    r->count++;
}

static void tx_check(const char *label, const McRequest *r, unsigned t, unsigned p)
{
    McResolved res;
    P3Refusal why;
    char text[320];

    if (mc_check(r, t, p, &res, &why)) {
        p3_refusal_text(&why, text, sizeof text);
        p3tx_line(&gTx, "%s %s/%s -> %s", label, mc_target_name(t), mc_profile_name(p), text);
    } else {
        char line[512];
        size_t n = 0;
        line[0] = '\0';
        for (unsigned i = 0; i < res.granted; i++) n += (size_t)snprintf(line + n, sizeof line - n, "%s%s", i ? "," : "", res.grantedMembers[i]->id);
        if (res.absent) n += (size_t)snprintf(line + n, sizeof line - n, " absent=");
        for (unsigned i = 0; i < res.absent; i++) n += (size_t)snprintf(line + n, sizeof line - n, "%s%s", i ? "," : "", res.absentIds[i]);
        p3tx_line(&gTx, "%s %s/%s -> GRANTED %s", label, mc_target_name(t), mc_profile_name(p), line);
    }
}

/* ------------------------------------------------------------------ golden 1: staged plan refusal */
static void golden_plan_refusal(void)
{
    static uint8_t buf[4096];
    static PcPlan plan, back;
    P3Refusal why;
    BpPublisher pub;
    BpLease l;
    int64_t v;
    int slot = -1;
    size_t n;
    McRequest r;
    BpPatch both[2] = {
        {"stronger-agi", "skill.tbl#1", "agi.power", 40, 60, -32768, 32767},
        {"skill-names", "msg.tbl#1", "agi.name", 0x41676900LL, 0x41676901LL, 0, 0x7fffffffLL},
    };

    p3tx_line(&gTx, "== staged plan refusal: one invalid half refuses the whole plan; the other half is never exposed");
    /* the plan: two contributors claiming one exclusive decision */
    plan_two(&plan, 1);
    n = pc_plan_encode(&plan, buf, sizeof buf);
    if (pc_plan_decode(buf, n, &back, &why)) p3tx_refusal(&gTx, "plan check", &why);
    plan_two(&plan, 0);
    n = pc_plan_encode(&plan, buf, sizeof buf);
    if (pc_plan_decode(buf, n, &back, &why) == 0) dump_doc("plan ok", buf, n);
    /* check and boot ask the same function: the same refusal for a member this profile lacks */
    need_req(&r, "stronger-agi", 1, 0, 1);
    add_need(&r, "data.skills.power", 1, 0);
    tx_check("need check", &r, MC_T_L64, MC_P_PLAYER);
    tx_check("need boot ", &r, MC_T_L64, MC_P_PLAYER);
    /* the publisher: pristine first (generation 1 = the disc values), then a recipe with one stale half */
    bp_init(&pub, &gTx);
    bp_pristine(&pub, "skill.tbl#1", "agi.power", 40);
    bp_pristine(&pub, "skill.tbl#1", "agi.cost", 3);
    bp_pristine(&pub, "msg.tbl#1", "agi.name", 0x41676900LL);
    bp_prepare(&pub, NULL, 0, &slot, &why);
    bp_begin_load(&pub, slot, "boot", &why);
    bp_loaded(&pub, "skill.tbl#1", &why);
    bp_publish(&pub, &why);                          /* refused: msg.tbl#1 has no witness yet */
    bp_loaded(&pub, "msg.tbl#1", &why);
    bp_publish(&pub, &why);
    both[1].expected = 0x41676902LL;                 /* the names half was authored against other bytes */
    if (bp_prepare(&pub, both, 2, &slot, &why) == 0) p3tx_line(&gTx, "UNEXPECTED: stale recipe prepared");
    bp_pin(&pub, "battle", &l, &why);
    bp_read(&pub, &l, "agi.power", &v, &why);        /* still the pristine 40: the valid half was not exposed */
    bp_release(&pub, &l, &why);
    /* the same recipe with the names half removed is a NEW plan, prepared from pristine again */
    if (bp_prepare(&pub, both, 1, &slot, &why) == 0) {
        bp_begin_load(&pub, slot, "restart", &why);
        bp_loaded(&pub, "skill.tbl#1", &why);
        bp_loaded(&pub, "msg.tbl#1", &why);
        bp_publish(&pub, &why);
        bp_pin(&pub, "battle", &l, &why);
        bp_read(&pub, &l, "agi.power", &v, &why);
        bp_read(&pub, &l, "agi.name", &v, &why);
        bp_release(&pub, &l, &why);
    }
}

/* ------------------------------------------------------------------ golden 2: child / interrupt / terminal */
static void golden_child_interrupt_terminal(void)
{
    AbBroker b;
    P3Epoch e;
    P3Refusal why;
    AbToken r1, pkt, intr, r2, r3, pkt3;

    p3tx_line(&gTx, "== child / interrupt / terminal (Agreement A v1 items 1-2, 4)");
    memset(&e, 0, sizeof e);
    demo_bind(&e.bind);
    e.run = 1;
    e.attempt = 1;
    e.battle = 1;
    e.worldRevision = 100;
    ab_init(&b, &e, &gTx);
    ab_reserve(&b, "regular", NULL, &r1, &why);          /* before the synchronous init */
    ab_capture(&b, &r1, "init.fact", &why);              /* held behind the unresolved header */
    ab_accept(&b, &r1, &why);                            /* after the branch, turn and READY publication */
    ab_reserve(&b, "child", &r1, &pkt, &why);            /* packet work registered before enqueue */
    ab_accept(&b, &pkt, &why);
    ab_capture(&b, &pkt, "hit", &why);
    ab_reserve(&b, "interrupt", &r1, &intr, &why);       /* All-Out: linked, suspends the parent, not a second paid root */
    ab_accept(&b, &intr, &why);
    ab_close(&b, &r1, "settled", &why);                  /* refused: suspended */
    ab_close(&b, &intr, "settled", &why);
    ab_close(&b, &r1, "settled", &why);                  /* refused: the packet is still pending */
    ab_child_retire(&b, &pkt, "applied", &why);
    ab_child_retire(&b, &pkt, "applied", &why);          /* refused: once */
    ab_close(&b, &r1, "settled", &why);
    ab_close(&b, &r1, "settled", &why);                  /* refused: one close per root */
    ab_barrier(&b, "post-packets", 10, &why);
    ab_barrier(&b, "post-packets", 10, &why);            /* refused: one pump per tick */
    ab_reserve(&b, "regular", NULL, &r2, &why);
    ab_capture(&b, &r2, "init.fact", &why);
    ab_cancel(&b, &r2, "abandoned-admission", &why);     /* no phantom TurnStarted */
    ab_reserve(&b, "regular", NULL, &r3, &why);
    ab_accept(&b, &r3, &why);
    ab_reserve(&b, "child", &r3, &pkt3, &why);
    ab_accept(&b, &pkt3, &why);
    ab_terminal(&b, "escape", &why);                     /* children cancelled explicitly, root closed once, Ended once */
    ab_terminal(&b, "escape", &why);                     /* refused */
    ab_close(&b, &r3, "settled", &why);                  /* refused: closed by the terminal flush */
    ab_barrier(&b, "pre-teardown", 11, &why);
}

/* ------------------------------------------------------------------ golden 3: save / load cancellation */
typedef struct { const char *name; uint64_t world; int corrupt; } Part;

static int part_capture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    Part *p = self;
    MwWriter w;
    (void)use;
    mw_begin(&w, out, cap, "p3.part", 1);
    mw_fu64(&w, "v", p->world);
    return mw_end(&w, len);
}

static const char *part_validate(void *self, const char *use, const uint8_t *in, size_t n)
{
    Part *p = self;
    MwDoc d;
    (void)use;
    if (p->corrupt) return "PART_INVALID";
    return mw_parse(in, n, &d, NULL) || strcmp(d.domain, "p3.part") ? "PART_INVALID" : NULL;
}

static void part_commit(void *self, const uint8_t *in, size_t n)
{
    Part *p = self;
    MwDoc d;
    MwSpan v;
    if (mw_parse(in, n, &d, NULL) == 0 && mw_find(d.root, "v", &v) == 1) mw_get_u64(v, &p->world);
}

static void reg_part(CsState *s, Part *p, const char *owner, int required, const char *after, const char *after2)
{
    PcParticipant rec;
    CsOps ops = {part_capture, part_validate, part_commit, p};
    P3Refusal why;

    memset(&rec, 0, sizeof rec);
    snprintf(rec.owner, sizeof rec.owner, "%s", owner);
    rec.version = 1;
    rec.required = required;
    rec.uses = 2;
    snprintf(rec.use[0], sizeof rec.use[0], "exact_load");
    rec.maxBytes[0] = 64;
    snprintf(rec.use[1], sizeof rec.use[1], "managed_save");
    rec.maxBytes[1] = 64;
    if (after) snprintf(rec.afterOwner[rec.after++], sizeof rec.afterOwner[0], "%s", after);
    if (after2) snprintf(rec.afterOwner[rec.after++], sizeof rec.afterOwner[0], "%s", after2);
    cs_register(s, &rec, &ops, &why);
}

static void world_line(Part *ps, unsigned n)
{
    char line[256];
    size_t k = 0;

    line[0] = '\0';
    for (unsigned i = 0; i < n; i++) k += (size_t)snprintf(line + k, sizeof line - k, " %s=%llu", ps[i].name, (unsigned long long)ps[i].world);
    p3tx_line(&gTx, "world%s", line);
}

static void golden_save_load_cancel(void)
{
    CsState s, cyc;
    P3Refusal why;
    uint64_t op = 0, stale;
    Part ps[3] = {{"core.retail", 1, 0}, {"mod.saved.example", 10, 0}, {"rng.streams", 100, 0}};
    Part cp[3] = {{"a", 0, 0}, {"b", 0, 0}, {"c", 0, 0}};

    p3tx_line(&gTx, "== save / load cancellation (Agreement C v1: registry, publication edges, recovery, load preflight)");
    cs_init(&cyc, &gTx);
    reg_part(&cyc, &cp[0], "a", 1, "c", NULL);
    reg_part(&cyc, &cp[1], "b", 1, "a", NULL);
    reg_part(&cyc, &cp[2], "c", 1, "b", NULL);
    cs_seal(&cyc, &why);                                   /* the actual cycle, not two nodes behind it */

    cs_init(&s, &gTx);
    reg_part(&s, &ps[2], "rng.streams", 1, "core.retail", NULL);
    reg_part(&s, &ps[1], "mod.saved.example", 0, "core.retail", NULL);
    reg_part(&s, &ps[0], "core.retail", 1, NULL, NULL);
    reg_part(&s, &ps[0], "core.retail", 1, NULL, NULL);    /* refused: duplicate owner */
    cs_seal(&s, &why);
    reg_part(&s, &ps[0], "late.owner", 0, NULL, NULL);     /* refused: sealed at preparation */
    world_line(ps, 3);
    cs_begin(&s, "managed_save", 0, &op, &why);
    cs_publish(&s, op, "", &why);                              /* generation 1 */
    ps[0].world = 2; ps[1].world = 20; ps[2].world = 200;
    cs_begin(&s, "managed_save", 0, &op, &why);                 /* refused: expected generation is stale */
    cs_begin(&s, "managed_save", 1, &op, &why);
    cs_publish(&s, op, "staging", &why);                       /* killed before the decision */
    cs_begin(&s, "managed_save", 1, &op, &why);                 /* refused: recovery runs before any managed access */
    cs_abort(&s);                                          /* recovery-required: a dead transaction is not cancelled */
    cs_recover(&s);                                        /* pending only: the verified old pair stays */
    cs_begin(&s, "managed_save", 1, &op, &why);
    cs_abort(&s);                                          /* a live predecision cancel: nothing published */
    cs_abort(&s);                                          /* idempotent */
    cs_begin(&s, "managed_save", 1, &op, &why);
    cs_publish(&s, op, "decision", &why);                      /* killed right after the durable decision */
    cs_abort(&s);                                          /* already-committed: cancellation can't undo it */
    cs_recover(&s);                                        /* finishes the verified new pair */
    /* loads: cancel after preflight, a part that fails validation, then a real apply */
    ps[0].world = 3; ps[1].world = 30; ps[2].world = 300;
    world_line(ps, 3);
    cs_prepare_load(&s, &op, &why);
    cs_cancel_load(&s, op, "player-backed-out", &why);
    world_line(ps, 3);
    ps[1].corrupt = 1;
    cs_prepare_load(&s, &op, &why);
    world_line(ps, 3);
    ps[1].corrupt = 0;
    cs_prepare_load(&s, &op, &why);
    stale = op;
    cs_apply(&s, op, &why);
    world_line(ps, 3);
    cs_apply(&s, stale, &why);                             /* refused: the load is applied once (phase) */
    cs_begin(&s, "managed_save", 2, &op, &why);
    cs_apply(&s, op, &why);                                /* refused: a save transaction cannot commit as a load (phase) */
    cs_publish(&s, stale, "", &why);                       /* refused: another operation's token */
    cs_publish(&s, op, "", &why);
}

/* ------------------------------------------------------------------ golden 4: generation retirement */
static void golden_generation_retire(void)
{
    BpPublisher pub;
    P3Refusal why;
    BpLease hud, task, late, stale;
    int64_t v;
    int slot;
    BpPatch p60 = {"stronger-agi", "skill.tbl#1", "agi.power", 40, 60, -32768, 32767};

    p3tx_line(&gTx, "== generation retirement (Agreement B v1 item 3: pins outlive the caller; no reuse before the drain)");
    bp_init(&pub, &gTx);
    bp_pristine(&pub, "skill.tbl#1", "agi.power", 40);
    bp_prepare(&pub, NULL, 0, &slot, &why);
    bp_begin_load(&pub, slot, "boot", &why);
    bp_loaded(&pub, "skill.tbl#1", &why);
    bp_publish(&pub, &why);
    bp_pin(&pub, "hud", &hud, &why);
    bp_pin(&pub, "battle-task", &task, &why);
    bp_prepare(&pub, &p60, 1, &slot, &why);
    bp_begin_load(&pub, slot, "title-reload", &why);
    bp_pin(&pub, "menu", &late, &why);                     /* refused: the read fence is held */
    bp_source(&pub, "skill.tbl#1", &why);
    bp_loaded(&pub, "skill.tbl#1", &why);
    bp_publish(&pub, &why);                                /* generation 1 retiring with 2 pins */
    bp_reuse(&pub, 1, &why);                               /* refused: readers pinned */
    bp_read(&pub, &hud, "agi.power", &v, &why);            /* the old reader keeps a coherent old view */
    bp_pin(&pub, "menu", &late, &why);                     /* new pins get generation 2 */
    bp_read(&pub, &late, "agi.power", &v, &why);
    bp_release(&pub, &hud, &why);
    stale = task;
    bp_release(&pub, &task, &why);                         /* last reader: generation 1 retired */
    bp_read(&pub, &stale, "agi.power", &v, &why);          /* refused: stale lease */
    bp_release(&pub, &stale, &why);                        /* refused: released once */
    bp_reuse(&pub, 1, &why);
    /* the same content reloaded: a new physical load epoch invalidates views even with equal bytes */
    bp_prepare(&pub, &p60, 1, &slot, &why);
    bp_begin_load(&pub, slot, "same-content-reload", &why);
    bp_loaded(&pub, "skill.tbl#1", &why);
    bp_publish(&pub, &why);
    bp_retire(&pub, 2, &why);                              /* menu still pins 2 */
    bp_read(&pub, &late, "agi.power", &v, &why);
    bp_release(&pub, &late, &why);
}

/* ------------------------------------------------------------------ golden 5: retry with a stale token */
static void golden_retry_stale_token(void)
{
    AbBroker b;
    P3Epoch e;
    P3Refusal why;
    AbToken root, again;
    uint64_t fence, t1, t2, t3;

    p3tx_line(&gTx, "== retry with a stale token (Agreement A v1 item 5 + C v1.2: invalidate fences every token and ticket)");
    memset(&e, 0, sizeof e);
    demo_bind(&e.bind);
    e.run = 1;
    e.attempt = 1;
    e.battle = 4;
    e.worldRevision = 500;
    ab_init(&b, &e, &gTx);
    ab_reserve(&b, "regular", NULL, &root, &why);
    ab_accept(&b, &root, &why);
    ab_request(&b, "bond-walk", "inventory.give", 1, 500, &t1, &why);
    ab_freeze(&b, &fence, &why);                           /* held loss: the B checkpoint is restored */
    ab_request(&b, "bond-walk", "inventory.give", 1, 500, &t2, &why);   /* refused: fenced */
    ab_barrier(&b, "post-packets", 20, &why);              /* refused: fenced */
    ab_invalidate(&b, fence + 1, "retry", &why);           /* refused: wrong fence */
    ab_invalidate(&b, fence, "retry", &why);               /* attempt 2; ticket 1 cancelled internally */
    ab_close(&b, &root, "settled", &why);                  /* refused: stale token of attempt 1 */
    ab_capture(&b, &root, "hit", &why);                    /* refused: stale */
    ab_reserve(&b, "child", &root, &again, &why);          /* refused: a stale parent can't seed attempt 2 */
    ab_reserve(&b, "regular", NULL, &again, &why);
    ab_accept(&b, &again, &why);
    ab_request(&b, "bond-walk", "inventory.give", 1, 500, &t2, &why);
    ab_request(&b, "bond-walk", "inventory.give", 1, 500, &t3, &why);   /* the first one applies; this one is stale then */
    ab_barrier(&b, "post-packets", 20, &why);
    ab_close(&b, &again, "settled", &why);
    ab_barrier(&b, "post-packets", 21, &why);
}

/* ------------------------------------------------------------------ golden 7: stub bounds (limit, +1, encoding failure, long ids) */
static Part gBig = {"x", 0, 0};
static int big_capture(void *self, const char *use, uint8_t *out, size_t cap, size_t *len)
{
    (void)self; (void)use;
    if (gBig.world > cap) return 1;                        /* the part does not fit its budget */
    memset(out, 0x5a, (size_t)gBig.world);
    *len = (size_t)gBig.world;
    return 0;
}

static void golden_stub_bounds(void)
{
    AbBroker b;
    P3Epoch e;
    P3Refusal why;
    AbToken root, t, kids[64];
    unsigned n = 0;
    CsState s;
    PcParticipant rec;
    CsOps ops = {big_capture, part_validate, part_commit, &gBig};
    uint64_t op = 0;
    static const char *const ids[] = {
        "a123456789.123456789.123456789.123456789.123456789.123456789.12",
        "b123456789.123456789.123456789.123456789.123456789.123456789.12",
        "c123456789.123456789.123456789.123456789.123456789.123456789.12",
        "d123456789.123456789.123456789.123456789.123456789.123456789.12",
        "e123456789.123456789.123456789.123456789.123456789.123456789.12",
        "f123456789.123456789.123456789.123456789.123456789.123456789.12",
        "g123456789.123456789.123456789.123456789.123456789.123456789.12",
        "h123456789.123456789.123456789.123456789.123456789.123456789.12"};

    p3tx_line(&gTx, "== stub bounds (MODAPI-CONTRACTS.md \"Stub bounds and transaction phases\": reserve before visible, refuse +1, seal then commit)");
    memset(&e, 0, sizeof e);
    demo_bind(&e.bind);
    e.attempt = 1;
    e.battle = 9;
    e.worldRevision = 1;
    ab_init(&b, &e, &gTx);
    /* fill the fact budget exactly: Ended (1) + a root (2) + children (1 each) + held captures (1 each) = 128 */
    ab_reserve(&b, "regular", NULL, &root, &why);
    ab_accept(&b, &root, &why);
    b.tx = NULL;                                           /* (the 120 lines of the fill are not printed) */
    while (n < 31 && ab_reserve(&b, "child", &root, &kids[n], &why) == 0) n++;
    for (unsigned i = 0; i < n; i++) ab_accept(&b, &kids[i], &why);
    while (ab_capture(&b, &kids[0], "hit", &why) == 0) {}
    b.tx = &gTx;
    p3tx_line(&gTx, "A filled: children=%u queued=%u reserved=%u (limit %u)", n, b.nfifo, b.reservedFacts, AB_FACTS_MAX);
    ab_capture(&b, &kids[0], "hit", &why);                 /* +1: refused, never dropped */
    ab_reserve(&b, "child", &root, &t, &why);              /* +1 mandatory: refused before anything is visible */
    b.batchCap = 512;                                      /* an encoding failure: nothing may move */
    ab_barrier(&b, "post-packets", 1, &why);
    p3tx_line(&gTx, "A after the failed seal: queued=%u seq=%llu world=%llu tick-taken=%d", b.nfifo, (unsigned long long)b.publicSeq,
              (unsigned long long)b.epoch.worldRevision, b.ticked);
    b.batchCap = 0;
    b.tx = NULL;
    ab_barrier(&b, "post-packets", 1, &why);
    b.tx = &gTx;
    p3tx_line(&gTx, "A sealed: queued=%u seq=%llu (the whole batch fits AB_BATCH_BYTES)", b.nfifo, (unsigned long long)b.publicSeq);
    for (unsigned i = 0; i < n; i++) ab_child_retire(&b, &kids[i], "applied", &why);
    ab_close(&b, &root, "settled", &why);
    b.tx = NULL;
    ab_barrier(&b, "post-packets", 2, &why);
    b.tx = &gTx;
    ab_terminal(&b, "victory", &why);                      /* the reserved Ended always has its slot */
    ab_barrier(&b, "pre-teardown", 3, &why);
    /* the state stub: eight full 63-byte ids, a part over its declared budget, the retry */
    cs_init(&s, &gTx);
    for (unsigned i = 0; i < 8; i++) {
        memset(&rec, 0, sizeof rec);
        snprintf(rec.owner, sizeof rec.owner, "%s", ids[i]);
        rec.version = 1;
        rec.uses = 2;
        snprintf(rec.use[0], sizeof rec.use[0], "exact_load");
        rec.maxBytes[0] = 64;
        snprintf(rec.use[1], sizeof rec.use[1], "managed_save");
        rec.maxBytes[1] = i == 7 ? 32 : 64;                /* the last owner declares 32 bytes */
        if (i) snprintf(rec.afterOwner[rec.after++], sizeof rec.afterOwner[0], "%s", ids[i - 1]);
        cs_register(&s, &rec, &ops, &why);
    }
    cs_seal(&s, &why);
    gBig.world = 40;                                       /* over the last owner's declared 32 (within the physical 64) */
    cs_begin(&s, "managed_save", 0, &op, &why);
    cs_publish(&s, op, "", &why);
    cs_publish(&s, op, "", &why);                          /* refused: the transaction was aborted whole */
    gBig.world = 30;
    cs_begin(&s, "managed_save", 0, &op, &why);
    cs_publish(&s, op, "", &why);
    p3tx_line(&gTx, "C installed parts=%u last-owner=%s", s.installed.nparts, s.installed.owner[s.installed.nparts - 1]);
}

/* ------------------------------------------------------------------ golden 8: the joint cross-owner handshake (A + B + C) */
static void golden_joint_handshake(void)
{
    AbBroker b;
    BpPublisher pub;
    CsState s;
    P3Epoch e;
    P3Refusal why;
    AbToken root, root2;
    AbDrain d, d3;
    BpLease task;
    uint64_t f, f3, f4, t1, t2, op = 0, opLoad = 0;
    int64_t v;
    int slot = -1;
    Part ps[2] = {{"core.retail", 1, 0}, {"rng.streams", 100, 0}};
    BpPatch p60 = {"stronger-agi", "skill.tbl#1", "agi.power", 40, 60, -32768, 32767};

    p3tx_line(&gTx, "== joint handshake (MODAPI-CONTRACTS.md \"Cross-owner handoff\": freeze, checked drain, release without invalidation, new epoch)");
    memset(&e, 0, sizeof e);
    demo_bind(&e.bind);
    e.run = 1;
    e.attempt = 1;
    e.battle = 2;
    e.worldRevision = 10;
    ab_init(&b, &e, &gTx);
    bp_init(&pub, &gTx);
    bp_pristine(&pub, "skill.tbl#1", "agi.power", 40);
    bp_prepare(&pub, NULL, 0, &slot, &why);
    bp_begin_load(&pub, slot, "boot", &why);
    bp_loaded(&pub, "skill.tbl#1", &why);
    bp_publish(&pub, &why);
    cs_init(&s, &gTx);
    reg_part(&s, &ps[0], "core.retail", 1, NULL, NULL);
    reg_part(&s, &ps[1], "rng.streams", 1, "core.retail", NULL);
    cs_seal(&s, &why);
    /* B pinned, an active root and a pending ticket */
    bp_pin(&pub, "battle-task", &task, &why);
    ab_reserve(&b, "regular", NULL, &root, &why);
    ab_accept(&b, &root, &why);
    ab_request(&b, "bond-walk", "inventory.give", 1, 10, &t1, &why);
    /* 1. a save while work is outstanding: the drain receipt says so, the coordinator refuses, the SAME attempt resumes unchanged */
    ab_freeze(&b, &f, &why);
    ab_drain(&b, f, &d, &why);
    p3tx_line(&gTx, "coordinator: save refused (drain outstanding: roots=%u tickets=%u)", d.openRoots, d.tickets);
    ab_release(&b, f, &d, &why);
    ab_release(&b, f, &d, &why);                           /* refused: single use */
    ab_invalidate(&b, f, "late", &why);                    /* refused: a released fence invalidates nothing */
    ab_close(&b, &root, "settled", &why);                  /* the old token still works: nothing was invalidated */
    ab_barrier(&b, "post-packets", 1, &why);               /* ticket 1 applies in attempt 1 */
    /* 2. a clean drain: a non-destructive save, then the same attempt goes on */
    ab_freeze(&b, &f, &why);
    ab_drain(&b, f, &d, &why);
    cs_begin(&s, "managed_save", 0, &op, &why);
    cs_publish(&s, op, "", &why);
    ab_release(&b, f, &d, &why);
    ab_request(&b, "bond-walk", "inventory.give", 1, 11, &t2, &why);     /* pending in attempt 1 */
    /* 3. a load prepared on B + C, then cancelled: the prior world is unchanged, attempt 1 resumes */
    ps[0].world = 2; ps[1].world = 200;
    ab_freeze(&b, &f3, &why);
    ab_drain(&b, f3, &d3, &why);
    bp_prepare(&pub, &p60, 1, &slot, &why);
    bp_begin_load(&pub, slot, "load", &why);
    cs_prepare_load(&s, &opLoad, &why);
    bp_abort(&pub, "player-backed-out");
    cs_cancel_load(&s, opLoad, "player-backed-out", &why);
    ab_release(&b, f3, &d3, &why);
    bp_read(&pub, &task, "agi.power", &v, &why);
    world_line(ps, 2);
    /* 4. the load again, succeeding: B + C prepared, then ONE visible swap and a new epoch for A */
    ab_freeze(&b, &f4, &why);
    ab_drain(&b, f4, &d, &why);
    bp_prepare(&pub, &p60, 1, &slot, &why);
    bp_begin_load(&pub, slot, "load", &why);
    cs_prepare_load(&s, &op, &why);
    bp_loaded(&pub, "skill.tbl#1", &why);
    bp_publish(&pub, &why);
    cs_apply(&s, op, &why);
    ab_invalidate(&b, f4, "load", &why);
    world_line(ps, 2);
    /* 5. replay every stale completion of the dead attempt and of the cancelled load: all refused, nothing delivered */
    bp_loaded(&pub, "skill.tbl#1", &why);                  /* refused: no load is in flight */
    cs_apply(&s, opLoad, &why);                            /* refused: the cancelled load's token */
    cs_apply(&s, op, &why);                                /* refused: applied once */
    ab_release(&b, f3, &d3, &why);                         /* refused: an old fence */
    ab_close(&b, &root, "settled", &why);                  /* refused: attempt 1's token */
    ab_reserve(&b, "regular", NULL, &root2, &why);
    ab_accept(&b, &root2, &why);
    ab_barrier(&b, "post-packets", 2, &why);               /* attempt 2 publishes only its own facts; ticket 2 is never delivered */
    bp_read(&pub, &task, "agi.power", &v, &why);           /* the pinned reader keeps generation 1 until it releases */
    bp_release(&pub, &task, &why);
}

/* ------------------------------------------------------------------ golden 6: capability manifests + old clients */
static void golden_capabilities(void)
{
    static uint8_t buf[8192];
    static const unsigned tp[][2] = {{MC_T_L64, MC_P_PLAYER}, {MC_T_W32, MC_P_PROOF}, {MC_T_ANDROID, MC_P_PLAYER}, {MC_T_LX, MC_P_STUB}};
    McRequest r, shuffled;
    size_t n;

    p3tx_line(&gTx, "== capability manifests per target/profile, and refusals at check/boot");
    for (unsigned i = 0; i < sizeof tp / sizeof tp[0]; i++) {
        char label[40];
        n = mc_manifest(tp[i][0], tp[i][1], buf, sizeof buf);
        snprintf(label, sizeof label, "manifest %s/%s", mc_target_name(tp[i][0]), mc_profile_name(tp[i][1]));
        dump_doc(label, buf, n);
    }
    need_req(&r, "noop-proof", 1, 0, 1);
    add_need(&r, "damage.before_clamp", 1, 0);
    add_need(&r, "battle.begin", 1, 0);
    add_need(&r, "trace", 1, 1);
    tx_check("noop", &r, MC_T_W64, MC_P_PROOF);
    tx_check("noop", &r, MC_T_W64, MC_P_PLAYER);            /* trace is optional: absent, guarded */
    tx_check("noop", &r, MC_T_ANDROID, MC_P_PLAYER);        /* no selection on Android yet */
    need_req(&r, "stall", 1, 0, 1);
    add_need(&r, "fixture.order_hold", 1, 0);
    tx_check("stall", &r, MC_T_LX, MC_P_PROOF);
    tx_check("stall", &r, MC_T_LX, MC_P_PLAYER);            /* proof-only member refused in a player profile */
    tx_check("stall", &r, MC_T_LX, MC_P_DEV);
    /* providers are members: the demo is dev/proof only, the stall fixture proof only (a player run never arms them) */
    need_req(&r, "proof.c", 1, 0, 1);
    add_need(&r, "orpheus.demo-damage", 1, 0);
    tx_check("provider", &r, MC_T_W64, MC_P_PLAYER);
    tx_check("provider", &r, MC_T_W64, MC_P_DEV);
    need_req(&r, "stall", 1, 0, 1);
    add_need(&r, "orpheus.fixture-stall", 1, 0);
    tx_check("provider", &r, MC_T_L64, MC_P_PLAYER);
    tx_check("provider", &r, MC_T_L64, MC_P_DEV);
    tx_check("provider", &r, MC_T_L64, MC_P_PROOF);
    need_req(&r, "proof.b", 1, 0, 1);
    add_need(&r, "orpheus.noop", 1, 0);
    tx_check("provider", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "faulty", 1, 0, 1);
    add_need(&r, "orpheus.test-faulty", 1, 0);
    tx_check("provider", &r, MC_T_L64, MC_P_PROOF);
    need_req(&r, "old-mod", 0, 9, 1);
    tx_check("old", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "old-wire", 1, 0, 0);
    tx_check("old", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "v10-mod", 1, 0, 1);                       /* contracts 1.1: a 1.0 client (an older minor) is accepted for what it declares */
    add_need(&r, "battle.begin", 1, 0);
    tx_check("older-minor", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "future-mod", 1, 2, 1);
    tx_check("new", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "future-mod", 2, 0, 1);
    tx_check("new", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "typo", 1, 0, 1);
    add_need(&r, "battle.begn", 1, 0);
    tx_check("typo", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "rev", 1, 0, 1);
    add_need(&r, "battle.begin", 2, 0);
    tx_check("rev", &r, MC_T_L64, MC_P_PLAYER);
    need_req(&r, "dup", 1, 0, 1);
    add_need(&r, "battle.end", 1, 0);
    add_need(&r, "battle.end", 1, 0);
    tx_check("dup", &r, MC_T_L64, MC_P_PLAYER);
    /* canonical refusal order: the same first refusal whatever the request order */
    need_req(&r, "agi-01", 1, 0, 1);
    add_need(&r, "ui.notify", 1, 0);
    add_need(&r, "battle.damage_rule", 1, 0);
    add_need(&r, "data.skills.power", 1, 0);
    shuffled = r;
    shuffled.needs[0] = r.needs[2];
    shuffled.needs[2] = r.needs[0];
    tx_check("agi-01", &r, MC_T_L64, MC_P_PLAYER);
    tx_check("agi-01 shuffled", &shuffled, MC_T_L64, MC_P_PLAYER);
    /* through the wire: an old wire byte is refused before its needs are read */
    {
        P3Refusal why;
        McResolved res;
        char text[320];
        need_req(&r, "wire-0", 1, 0, 0);
        add_need(&r, "battle.begin", 1, 0);
        n = mc_request_encode(&r, buf, sizeof buf);
        mc_check_doc(buf, n, MC_T_L64, MC_P_PLAYER, &res, &why);
        p3_refusal_text(&why, text, sizeof text);
        p3tx_line(&gTx, "need-doc wire-0 -> %s", text);
        r.wire = 1;
        n = mc_request_encode(&r, buf, sizeof buf);
        p3tx_line(&gTx, "need-doc wire-1 -> %s", mc_check_doc(buf, n, MC_T_L64, MC_P_PLAYER, &res, &why) ? "REFUSED" : "GRANTED");
    }
}

/* ------------------------------------------------------------------ units */
static void units(void)
{
    static uint8_t buf[4096], buf2[4096];
    static char text[8192];
    MwWriter w;
    MwDoc d;
    size_t n = 0, at;
    P3Refusal why;
    static PcPlan plan, back;
    PcParticipant pp, pq;

    /* the writer enforces canonical order */
    mw_begin(&w, buf, sizeof buf, "t.x", 1); mw_fu64(&w, "b", 1); mw_fu64(&w, "a", 2);
    CHECK(mw_end(&w, &n) == MW_E_ORDER, "writer: unsorted keys refused");
    mw_begin(&w, buf, sizeof buf, "t.x", 1); mw_fu64(&w, "a", 1); mw_fu64(&w, "a", 2);
    CHECK(mw_end(&w, &n) == MW_E_ORDER, "writer: duplicate key refused");
    mw_begin(&w, buf, sizeof buf, "t.x", 1); mw_fu64(&w, "ab", 1); mw_fu64(&w, "a", 2);
    CHECK(mw_end(&w, &n) == MW_E_ORDER, "writer: prefix key after longer refused");
    mw_begin(&w, buf, sizeof buf, "t.x", 1); mw_fu64(&w, "A", 1);
    CHECK(mw_end(&w, &n) == MW_E_KEY, "writer: upper-case key refused");
    mw_begin(&w, buf, sizeof buf, "t.x", 1); mw_key(&w, "a");
    CHECK(mw_end(&w, &n) == MW_E_SHAPE, "writer: key without value refused");
    mw_begin(&w, buf, 12, "t.x", 1); mw_fu64(&w, "a", 1);
    CHECK(mw_end(&w, &n) == MW_E_SPACE, "writer: overflow refused (no truncation)");
    {
        unsigned depth = 0;
        mw_begin(&w, buf, sizeof buf, "t.x", 1);
        for (; depth < MW_DEPTH_MAX; depth++) { mw_key(&w, "a"); mw_rec_begin(&w); }
        CHECK(w.failed == MW_E_DEPTH, "writer: nesting past the limit refused");
    }
    {
        /* the format's limits hold in the writer too: 16 blobs of 64 KiB do not fit MW_DOC_MAX, whatever the buffer */
        static uint8_t big[MW_DOC_MAX + 4096], blob[MW_BYTES_MAX];
        size_t bn = 0;
        mw_begin(&w, big, sizeof big, "t.x", 1);
        mw_key(&w, "v");
        mw_seq_begin(&w);
        for (unsigned i = 0; i < 16; i++) mw_bytes(&w, blob, sizeof blob);
        mw_seq_end(&w);
        CHECK(mw_end(&w, &bn) == MW_E_SIZE, "writer: a document over MW_DOC_MAX refused (SIZE)");
        CHECK(mw_parse(big, MW_DOC_MAX + 1, NULL, &at) == MW_E_SIZE && at == 0, "parse: over MW_DOC_MAX refused before the scan");
        mw_begin(&w, big, sizeof big, "t.x", 1);
        mw_key(&w, "v");
        mw_seq_begin(&w);
        for (unsigned i = 0; i < 17 && !w.failed; i++) {
            mw_seq_begin(&w);
            for (unsigned j = 0; j < 4000; j++) mw_bool(&w, 1);
            mw_seq_end(&w);
        }
        mw_seq_end(&w);
        CHECK(mw_end(&w, &bn) == MW_E_NODES, "writer: past MW_NODES_MAX values refused (NODES)");
        /* the linear iterator visits every element once, in order */
        mw_begin(&w, big, sizeof big, "t.x", 1);
        mw_key(&w, "s"); mw_seq_begin(&w);
        for (unsigned i = 0; i < 300; i++) mw_u64(&w, i);
        mw_seq_end(&w);
        CHECK(mw_end(&w, &bn) == 0 && mw_parse(big, bn, &d, &at) == 0, "iterator: document");
        {
            MwSpan sv, ev;
            MwIter it;
            uint64_t want = 0, got;
            int ok = mw_find(d.root, "s", &sv) == 1 && mw_iter(sv, &it) == 0;
            while (ok && mw_next(&it, NULL, &ev)) ok = mw_get_u64(ev, &got) == 0 && got == want++;
            CHECK(ok && want == 300, "iterator: 300 elements in order");
        }
    }
    /* a reference document and its canonical text */
    mw_begin(&w, buf, sizeof buf, "t.doc", 3);
    mw_fbool(&w, "b", 1);
    mw_fi64(&w, "i", -5);
    mw_fk(&w, "k", "agi");
    mw_key(&w, "s"); mw_seq_begin(&w); mw_u64(&w, 1); mw_u64(&w, 2); mw_seq_end(&w);
    mw_fu64(&w, "u", 18446744073709551615ull);
    CHECK(mw_end(&w, &n) == 0, "writer: reference document");
    mw_dump(buf, n, text, sizeof text);
    CHECK(strcmp(text, "t.doc@3{b=true,i=-5,k='agi',s=[1,2],u=18446744073709551615}") == 0, "dump: canonical text");
    mw_begin(&w, buf2, sizeof buf2, "t.x", 1); mw_fi64(&w, "a", 5); mw_fu64(&w, "b", 5);
    mw_end(&w, &at);
    mw_dump(buf2, at, text, sizeof text);
    CHECK(strcmp(text, "t.x@1{a=+5,b=5}") == 0, "dump: an i64 carries its sign, a u64 does not");
    CHECK(mw_parse(buf, n, &d, &at) == 0 && d.version == 3 && strcmp(d.domain, "t.doc") == 0, "parse: reference document");
    /* the reader refuses every non-canonical variant */
    memcpy(buf2, buf, n);
    buf2[n] = 0;
    CHECK(mw_parse(buf2, n + 1, &d, &at) == MW_E_TRAIL, "parse: trailing byte");
    CHECK(mw_parse(buf2, n - 1, &d, &at) == MW_E_TRUNC, "parse: truncated");
    memcpy(buf2, buf, n);
    buf2[4] = 2;
    CHECK(mw_parse(buf2, n, &d, &at) == MW_E_FORMAT, "parse: newer wire format");
    buf2[4] = 0;
    CHECK(mw_parse(buf2, n, &d, &at) == MW_E_FORMAT, "parse: older wire format");
    memcpy(buf2, buf, n);
    {
        /* the bool payload: find "b" (first key) value */
        size_t off = 4 + 1 + 1 + 5 + 2 + 1 + 4 + 1 + 1;      /* magic fmt klen "t.doc" ver tag count klen 'b' */
        CHECK(buf2[off] == MW_BOOL, "layout: bool tag where expected");
        buf2[off + 1] = 2;
        CHECK(mw_parse(buf2, n, &d, &at) == MW_E_BOOL, "parse: bool 2 refused");
        memcpy(buf2, buf, n);
        buf2[off - 1] = 'c';                                  /* key 'c' before key 'i'? 'c'<'i' fine; make it 'z' */
        buf2[off - 1] = 'z';
        CHECK(mw_parse(buf2, n, &d, &at) == MW_E_ORDER, "parse: unsorted keys refused");
        memcpy(buf2, buf, n);
        buf2[off] = 0x09;
        CHECK(mw_parse(buf2, n, &d, &at) == MW_E_TAG, "parse: unknown tag refused");
    }
    /* plan v2 round trip and its semantic refusals */
    plan_two(&plan, 0);
    n = pc_plan_encode(&plan, buf, sizeof buf);
    CHECK(n && pc_plan_decode(buf, n, &back, &why) == 0, "plan: round trip");
    CHECK(pc_plan_encode(&back, buf2, sizeof buf2) == n && memcmp(buf, buf2, n) == 0, "plan: re-encode identical bytes");
    CHECK(pc_validate(buf, n, &why) == 0, "plan: pc_validate");
    plan_two(&plan, 1);
    n = pc_plan_encode(&plan, buf, sizeof buf);
    CHECK(pc_plan_decode(buf, n, &back, &why) != 0 && strcmp(why.code, "CONFLICT_DECISION") == 0 && strcmp(why.expected, "stronger-agi") == 0 &&
              strcmp(why.actual, "skill-names") == 0, "plan: exclusive decision with two owners names both");
    plan_two(&plan, 0);
    plan.contributor[1].order = 5;
    n = pc_plan_encode(&plan, buf, sizeof buf);
    CHECK(pc_plan_decode(buf, n, &back, &why) != 0 && strcmp(why.code, "ORDER") == 0, "plan: contributors out of frozen order");
    plan_two(&plan, 0);
    snprintf(plan.contributor[1].id, sizeof plan.contributor[1].id, "stronger-agi");
    plan.contributor[1].order = 10;
    n = pc_plan_encode(&plan, buf, sizeof buf);
    CHECK(pc_plan_decode(buf, n, &back, &why) != 0 && strcmp(why.code, "DUPLICATE_ID") == 0, "plan: duplicate contributor");
    plan_two(&plan, 0);
    snprintf(plan.decision[0].owner[0], sizeof plan.decision[0].owner[0], "ghost");
    n = pc_plan_encode(&plan, buf, sizeof buf);
    CHECK(pc_plan_decode(buf, n, &back, &why) != 0 && strcmp(why.code, "UNKNOWN_OWNER") == 0, "plan: unknown owner");
    plan_two(&plan, 0);
    snprintf(plan.decision[0].mode, sizeof plan.decision[0].mode, "reducer");
    plan.decision[0].owners = 2;
    snprintf(plan.decision[0].owner[0], sizeof plan.decision[0].owner[0], "skill-names");
    snprintf(plan.decision[0].owner[1], sizeof plan.decision[0].owner[1], "stronger-agi");
    n = pc_plan_encode(&plan, buf, sizeof buf);
    CHECK(pc_plan_decode(buf, n, &back, &why) != 0 && strcmp(why.code, "ORDER") == 0, "plan: reducer owners follow the frozen order");
    plan_two(&plan, 0);
    mw_begin(&w, buf, sizeof buf, "p3.plan", 1);
    mw_fk(&w, "profile", "player");
    mw_end(&w, &n);
    CHECK(pc_plan_decode(buf, n, &back, &why) != 0 && strcmp(why.code, "OLD_CLIENT") == 0, "plan: format-1 document refused as an old client");
    /* participant record */
    memset(&pp, 0, sizeof pp);
    snprintf(pp.owner, sizeof pp.owner, "mod.saved.x");
    pp.version = 1;
    pp.required = 1;
    pp.uses = 1;
    snprintf(pp.use[0], sizeof pp.use[0], "managed_save");
    pp.maxBytes[0] = 65536;
    n = pc_participant_encode(&pp, buf, sizeof buf);
    CHECK(n && pc_participant_decode(buf, n, &pq, &why) == 0 && pq.maxBytes[0] == 65536, "participant: round trip");
    pp.maxBytes[0] = 65537;
    n = pc_participant_encode(&pp, buf, sizeof buf);
    CHECK(pc_participant_decode(buf, n, &pq, &why) != 0 && strcmp(why.code, "LIMIT") == 0, "participant: 64 KiB + 1 refused");
    pp.maxBytes[0] = 16;
    snprintf(pp.use[0], sizeof pp.use[0], "autosave");
    n = pc_participant_encode(&pp, buf, sizeof buf);
    CHECK(pc_participant_decode(buf, n, &pq, &why) != 0 && strcmp(why.code, "USE") == 0, "participant: unknown use refused");
    snprintf(pp.use[0], sizeof pp.use[0], "managed_save");
    pp.after = 1;
    snprintf(pp.afterOwner[0], sizeof pp.afterOwner[0], "mod.saved.x");
    n = pc_participant_encode(&pp, buf, sizeof buf);
    CHECK(pc_participant_decode(buf, n, &pq, &why) != 0 && strcmp(why.code, "SELF_EDGE") == 0, "participant: self edge refused");
    /* action receipts */
    {
        int64_t a = 3;
        n = pc_action_receipt_encode(4, PC_STATUS_APPLIED, &a, NULL, buf, sizeof buf);
        CHECK(pc_validate(buf, n, &why) == 0, "action receipt: applied with actual");
        n = pc_action_receipt_encode(4, PC_STATUS_APPLIED, NULL, NULL, buf, sizeof buf);
        CHECK(pc_validate(buf, n, &why) != 0, "action receipt: applied without actual refused");
        n = pc_action_receipt_encode(4, PC_STATUS_REJECTED, NULL, NULL, buf, sizeof buf);
        CHECK(pc_validate(buf, n, &why) != 0, "action receipt: rejected without reason refused");
        n = pc_action_receipt_encode(4, "added", &a, NULL, buf, sizeof buf);
        CHECK(pc_validate(buf, n, &why) != 0 && strcmp(why.code, "STATUS") == 0, "action receipt: unknown status refused");
    }
    /* the catalog */
    {
        unsigned count;
        const McMember *c = mc_catalog(&count);
        int sorted = 1;
        for (unsigned i = 1; i < count; i++) sorted &= strcmp(c[i - 1].id, c[i].id) < 0;
        CHECK(sorted && count > 0, "caps: catalog sorted and unique");
        CHECK(mc_find("fixture.order_hold") && !mc_available(mc_find("fixture.order_hold"), MC_T_LX, MC_P_PLAYER), "caps: stall fixture not in player");
        CHECK(!mc_find("Battle.DamageRule"), "caps: public names are not member ids");
        for (unsigned i = 0; i < count; i++) CHECK(strcmp(c[i].tier, "stable") != 0, "caps: nothing stable at 0b");
    }
}

/* ------------------------------------------------------------------ vectors (cross-language) */
static void vectors(void)
{
    static uint8_t buf[8192];
    static char text[8192];
    static PcPlan plan;
    MwWriter w;
    size_t n = 0;
    struct { const char *name; } dummy;
    (void)dummy;

#define EMIT(name)                                                                                                             \
    do {                                                                                                                       \
        printf("%s\t", name);                                                                                                  \
        for (size_t i_ = 0; i_ < n; i_++) printf("%02x", buf[i_]);                                                             \
        mw_dump(buf, n, text, sizeof text);                                                                                    \
        printf("\t%s\n", text);                                                                                                \
    } while (0)
    mw_begin(&w, buf, sizeof buf, "t.doc", 3);
    mw_fbool(&w, "b", 1);
    mw_key(&w, "h"); { uint8_t h[32]; fill_hash(h, 9); mw_hash(&w, h); }
    mw_fi64(&w, "i", -5);
    mw_fk(&w, "k", "agi");
    mw_key(&w, "r"); mw_rec_begin(&w); mw_fu64(&w, "x", 0); mw_rec_end(&w);
    mw_key(&w, "s"); mw_seq_begin(&w); mw_u64(&w, 1); mw_bytes(&w, "\x00\xff", 2); mw_seq_end(&w);
    mw_fu64(&w, "u", 18446744073709551615ull);
    mw_end(&w, &n);
    EMIT("reference");
    plan_two(&plan, 0);
    n = pc_plan_encode(&plan, buf, sizeof buf);
    EMIT("plan-v2");
    n = mc_manifest(MC_T_L64, MC_P_PLAYER, buf, sizeof buf);
    EMIT("caps-l64-player");
    {
        int64_t a = 3;
        n = pc_action_receipt_encode(4, PC_STATUS_APPLIED, &a, NULL, buf, sizeof buf);
        EMIT("action-receipt");
    }
#undef EMIT
}

/* ------------------------------------------------------------------ files */
/* reads up to cap bytes; a longer file reads as cap bytes + 1 is impossible, so the caller passes cap = limit + 1 and sees n > limit */
static size_t slurp(const char *path, uint8_t *buf, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (!f) return (size_t)-1;
    n = fread(buf, 1, cap, f);
    fclose(f);
    return n;
}

static int hexval(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

/* the strictness corpus: name<TAB>hex<TAB>CODE@offset per line; C must answer exactly what Python wrote */
static int corpus(const char *path)
{
    static char line[2 * (MW_DOC_MAX + 64) + 512];
    static uint8_t doc[MW_DOC_MAX + 64];
    FILE *f = fopen(path, "rb");
    unsigned total = 0, bad = 0;

    if (!f) { printf("corpus: unreadable %s\n", path); return 2; }
    while (fgets(line, sizeof line, f)) {
        char *name = line, *hx = strchr(line, '\t'), *want, got[64];
        size_t n = 0, at = 0;
        int e;
        if (!hx) continue;
        *hx++ = '\0';
        want = strchr(hx, '\t');
        if (!want) continue;
        *want++ = '\0';
        want[strcspn(want, "\r\n")] = '\0';
        for (; hx[0] && hx[1] && hx[0] != '\t'; hx += 2) {
            int hi = hexval((unsigned char)hx[0]), lo = hexval((unsigned char)hx[1]);
            if (hi < 0 || lo < 0 || n >= sizeof doc) break;
            doc[n++] = (uint8_t)(hi << 4 | lo);
        }
        e = mw_parse(doc, n, NULL, &at);
        snprintf(got, sizeof got, "%s@%u", e ? mw_error_name(e) : "OK", e ? (unsigned)at : 0u);
        total++;
        if (strcmp(got, want) != 0) { bad++; if (bad <= 40) printf("corpus %s: Python %s, C %s\n", name, want, got); }
    }
    fclose(f);
    printf("corpus: %u documents, %u differ\n", total, bad);
    return bad || !total ? 1 : 0;
}

int main(int argc, char **argv)
{
    static uint8_t buf[MW_DOC_MAX + 1];

    p3tx_init(&gTx, gTxBuf, sizeof gTxBuf);
    if (argc >= 2 && strcmp(argv[1], "units") == 0) {
        units();
        printf("units: %u checks, %u failed\n", gChecks, gFailed);
        return gFailed ? 1 : 0;
    }
    if (argc >= 3 && strcmp(argv[1], "golden") == 0) {
        const char *g = argv[2];
        if (strcmp(g, "plan-refusal") == 0) golden_plan_refusal();
        else if (strcmp(g, "child-interrupt-terminal") == 0) golden_child_interrupt_terminal();
        else if (strcmp(g, "save-load-cancel") == 0) golden_save_load_cancel();
        else if (strcmp(g, "generation-retire") == 0) golden_generation_retire();
        else if (strcmp(g, "retry-stale-token") == 0) golden_retry_stale_token();
        else if (strcmp(g, "capabilities") == 0) golden_capabilities();
        else if (strcmp(g, "stub-bounds") == 0) golden_stub_bounds();
        else if (strcmp(g, "joint-handshake") == 0) golden_joint_handshake();
        else { fprintf(stderr, "unknown transcript %s\n", g); return 2; }
        if (gTx.overflow) { fprintf(stderr, "transcript overflow\n"); return 3; }
        fputs(gTxBuf, stdout);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "vectors") == 0) { vectors(); return 0; }
    if (argc == 3 && strcmp(argv[1], "corpus") == 0) return corpus(argv[2]);
    if (argc >= 3 && strcmp(argv[1], "validate") == 0) {
        int rc = 0;
        for (int i = 2; i < argc; i++) {
            size_t n = slurp(argv[i], buf, sizeof buf);
            P3Refusal why;
            char text[320];
            if (n == (size_t)-1) { printf("%s: unreadable\n", argv[i]); rc = 1; continue; }
            if (pc_validate(buf, n, &why)) { p3_refusal_text(&why, text, sizeof text); printf("%s: %s\n", argv[i], text); rc = 1; }
            else printf("%s: OK\n", argv[i]);
        }
        return rc;
    }
    if (argc == 5 && strcmp(argv[1], "need") == 0) {
        size_t n = slurp(argv[4], buf, sizeof buf);
        McResolved res;
        P3Refusal why;
        char text[320];
        if (n == (size_t)-1) { printf("unreadable\n"); return 2; }
        if (mc_check_doc(buf, n, (unsigned)mc_target_bit(argv[2]), (unsigned)mc_profile_bit(argv[3]), &res, &why)) {
            p3_refusal_text(&why, text, sizeof text);
            printf("%s\n", text);
            return 1;
        }
        printf("GRANTED %u absent %u\n", res.granted, res.absent);
        return 0;
    }
    fprintf(stderr, "usage: modstub_client units | golden NAME | vectors | validate FILE... | need TARGET PROFILE FILE\n");
    return 2;
}
