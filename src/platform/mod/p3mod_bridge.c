/* Orpheus mod API: the host side of the site bridge (include/p3mod/site_bridge.h, docs/p3/MODAPI.md "Sites").
 *
 * The generated sites call these functions only after p3m_on(bit) is true, so with no package none of them runs.
 * They take 32-bit scalars, never touch game memory, and turn the scalars into the typed ABI 0 contexts of abi0.h. */
#include <stdio.h>
#include <string.h>
#include "p3mod_host.h"
#include "p3mod/site_bridge.h"

/* purpose frames: enter pushes, leave restores the outer frame. A RESOLVE inside a RESOLVE is illegal (one result row at a time):
 * the inner frame is marked UNKNOWN, so no decision in it sees RESOLVE, and it is logged. */
#define PURPOSE_FRAMES 4
static struct { int purpose, hit; } gFrame[PURPOSE_FRAMES];
static int gPurpose = P3M_PURPOSE_UNKNOWN;
static int gPurposeHit;
static int gPurposeDepth;
static int gInBattle;
uint32_t g_p3mod_battles;

int p3m_on(unsigned bit)
{
    return (g_p3mod_on & bit) != 0;
}

void p3m_battle_begin(int hasStartInfo)
{
    P3MValue v[1] = {{P3M_T_BOOL, 1, hasStartInfo != 0}};

    if (gInBattle) p3mod_log("battle.begin while a battle is open (b=%u): the previous one had no battle.end", (unsigned)g_p3mod_epoch.battle);
    p3mod_reach(50, 0);
    gInBattle = 1;
    g_p3mod_epoch.battle = ++g_p3mod_battles;
    g_p3mod_epoch.serial = 0;
    p3mod_trace_battle();
    p3mod_emit(P3M_EV_BATTLE_BEGIN, v, 1);
    if (g_p3mod_tracelog) p3mod_reach_log("begin");
    if (g_p3mod_on & P3M_ON_FACTS) p3mod_facts_battle_begin(hasStartInfo);
}

void p3m_battle_end(int endMode)
{
    P3MValue v[1] = {{P3M_T_S32, 1, endMode}};

    p3mod_reach(51, 0);
    if (g_p3mod_tracelog) p3mod_reach_log("end");
    if (g_p3mod_on & P3M_ON_FACTS) p3mod_facts_battle_end(endMode);
    p3mod_emit(P3M_EV_BATTLE_END, v, 1);
    gInBattle = 0;
    g_p3mod_epoch.battle = 0;      /* outside a battle (the counter g_p3mod_battles keeps counting) */
    g_p3mod_epoch.serial = 0;
}

void p3m_purpose_enter(int purpose, int hitIndex)
{
    p3mod_reach(52, 0);
    if (gPurposeDepth < PURPOSE_FRAMES) {
        gFrame[gPurposeDepth].purpose = gPurpose;
        gFrame[gPurposeDepth].hit = gPurposeHit;
    }
    if (gPurposeDepth > 0 && purpose == P3M_PURPOSE_RESOLVE && gPurpose == P3M_PURPOSE_RESOLVE) {
        p3mod_log("illegal nesting: a RESOLVE scope inside a RESOLVE scope (hit %d inside hit %d): the inner one is UNKNOWN", hitIndex, gPurposeHit);
        purpose = P3M_PURPOSE_UNKNOWN;
    }
    if (gPurposeDepth >= PURPOSE_FRAMES) {
        p3mod_log("purpose frames exhausted: UNKNOWN until the stack unwinds");
        purpose = P3M_PURPOSE_UNKNOWN;
    }
    gPurposeDepth++;
    gPurpose = purpose;
    gPurposeHit = hitIndex;
}

void p3m_purpose_leave(void)
{
    p3mod_reach(53, 0);
    if (gPurposeDepth == 0) {
        p3mod_log("purpose left without an enter");
        return;
    }
    gPurposeDepth--;
    if (gPurposeDepth < PURPOSE_FRAMES) {
        gPurpose = gFrame[gPurposeDepth].purpose;
        gPurposeHit = gFrame[gPurposeDepth].hit;
    } else {
        gPurpose = P3M_PURPOSE_UNKNOWN;
    }
}

int p3m_damage_before_clamp(int work, int skillId, int channel, int hitKind, int outcome, int options,
                            int sourceEnemy, int sourceId, int targetEnemy, int targetId)
{
    const P3MProviderV0 *p = g_p3mod.provider;
    P3MDamageCtx ctx;
    P3MDamageOut out;
    int32_t status;
    int result = work;

    p3mod_reach(54, 0);
    if (!p || !(g_p3mod.owns & P3M_DEC_BIT(P3M_DEC_DAMAGE_BEFORE_CLAMP))) return work;
    memset(&ctx, 0, sizeof ctx);
    ctx.size = sizeof ctx;
    ctx.version = 1;
    ctx.epoch = g_p3mod_epoch;
    ctx.epoch.serial = ++g_p3mod_epoch.serial;
    ctx.purpose = (uint32_t)gPurpose;
    ctx.hit_index = gPurpose == P3M_PURPOSE_RESOLVE ? (uint32_t)gPurposeHit : 0;
    ctx.channel = (uint32_t)channel;
    ctx.skill_id = (uint32_t)skillId;
    ctx.hit_kind = (uint32_t)hitKind;
    ctx.outcome = (uint32_t)outcome;
    ctx.options = options;
    ctx.source_enemy = sourceEnemy != 0;
    ctx.source_id = (uint32_t)sourceId;
    ctx.target_enemy = targetEnemy != 0;
    ctx.target_id = (uint32_t)targetId;
    ctx.work = work;
    out.size = sizeof out;
    out.work = work;
    status = p->damage_before_clamp(g_p3mod.state, &ctx, &out);
    if (status == P3M_ACCEPT) {
        if (out.size != sizeof out || out.work < 1 || out.work > 1000000) {
            p3mod_withdraw(P3M_DEC_DAMAGE_BEFORE_CLAMP, "invalid ACCEPT (size or value out of range)");
            status = P3M_ERROR;
        } else {
            result = out.work;
        }
    } else if (status != P3M_DEFER) {
        p3mod_withdraw(P3M_DEC_DAMAGE_BEFORE_CLAMP, "provider ERROR");
        status = P3M_ERROR;
    }
    if (g_p3mod_trace)
        p3mod_log("dec damage.before_clamp b=%u n=%u purpose=%d hit=%u ch=%d skill=%d kind=%d outcome=%d opt=%d src=%c%d tgt=%c%d in=%d out=%d %s",
                  (unsigned)ctx.epoch.battle, (unsigned)ctx.epoch.serial, gPurpose, (unsigned)ctx.hit_index, channel, skillId, hitKind, outcome,
                  options, sourceEnemy ? 'E' : 'P', sourceId, targetEnemy ? 'E' : 'P', targetId, work, result,
                  status == P3M_ACCEPT ? "ACCEPT" : status == P3M_DEFER ? "DEFER" : "ERROR");
    return result;
}

/* TEST FIXTURE ONLY (docs/p3/MODAPI.md "Fixtures"): btlOrderUpdate asks whether to hold an admissible head for this poll, before
 * its own busy test. ACCEPT holds it exactly as a busy head is held (the function returns, READY stays set); the trace records the
 * held poll as a stall. Every other answer admits as the game would. Only a package that owns fixture.order_hold reaches this. */
int p3m_fixture_hold(int branch, int actionId, int state)
{
    const P3MProviderV0 *p = g_p3mod.provider;
    P3MOrderHoldCtx ctx;
    int32_t status;

    p3mod_reach(55, branch);
    if (!p || !p->order_hold || !(g_p3mod.owns & P3M_DEC_BIT(P3M_DEC_FIXTURE_ORDER_HOLD))) return 0;
    memset(&ctx, 0, sizeof ctx);
    ctx.size = sizeof ctx;
    ctx.version = 1;
    ctx.epoch = g_p3mod_epoch;
    ctx.branch = (uint32_t)branch;
    ctx.action_id = (uint32_t)actionId;
    ctx.state = (uint32_t)state;
    status = p->order_hold(g_p3mod.state, &ctx);
    if (status == P3M_ACCEPT) {
        p3mod_trace_held(branch, actionId, state);
        return 1;
    }
    if (status != P3M_DEFER) p3mod_withdraw(P3M_DEC_FIXTURE_ORDER_HOLD, "provider ERROR");
    return 0;
}
