/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* The 60 Hz update mode (include/p4pc/dt.h, docs/p3/FRAMERATE.md). EXPERIMENTAL; off unless P4PC_FRAMERATE=60 (video.framerate).
 *
 * One kwlnUpdate is one update. With the mode on the updates come in pairs: a TICK update (the game's own update: its services, the pad read, every task, the flip) and a
 * SUB-TICK update (the roster's tasks only, the live pad, the flip). Both advance continuous state by p4_dt = 0.5 tick, so the pair advances it by exactly one tick; everything
 * discrete (counters, waits, random draws, triggers) runs on the tick update only, so the game's events, its random stream and its timers are those of the 30 Hz game.
 *
 * The pair is fixed (tick, sub-tick, tick, ...), not measured from a clock: every update is paced by one VBLANK (the flip's wait), which is 1/60 s on the scheduler's clock in
 * every kind of run, so the sequence of updates is the same on the virtual clock and in real time. The mode turns on or off only at a tick update, and only while every task alive
 * is known (the roster): one unknown task (a menu, a battle, an event) and the tick update is the plain 30 Hz one, with the plain handshake with the sound server, exactly
 * as without the mode.
 *
 * Diagnostics: P4PC_DT_LOG=1 prints when the mode turns on and off and the first task of each name that kept it off; P4PC_DT_CENSUS=1 prints every task name (with its priority)
 * the first time it is alive at a tick update; P4PC_DT_CONT / P4PC_DT_OK (';'-separated task names) add roster entries for an experiment, P4PC_DT_ANY=1 admits every unknown
 * task as tick-only. */
#include "p4pc/dt.h"

#define SDL_BeginThreadFunction NULL
#define SDL_EndThreadFunction NULL
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/gmem.h"
#include "p4pc/guest.h"
#include "p4pc/os.h"
#include "p4pc/platform.h"
#include "config/p4cfg.h"

float p4_dt = 1.0f;
int32_t p4_dt_ticks = 1;
int32_t p4_dt_active = 0;
int p4_dt_nolag = 1; /* P4PC_DT_NOLAG=0: the hero's step is applied by the next update, as at 30 Hz (read at the first update) */

static uint64_t sGameTicks, sPairs, sPlainTicks;
static uint64_t sUpdateSerial, sPacketSerial;
static uint64_t sBeginNs, sTickWorkNs, sSubWorkNs, sTickWorkN, sSubWorkN; /* host time from the start of an update to its flip, by kind (P4PC_DT_LOG) */
static uint8_t sPacket[32];
static int sPacketOk;

extern int32_t func_005119e0(int32_t port, int32_t slot, uint8_t *out); /* scePadRead */

/* ---- configuration ---- */

uint32_t p4dt_rate(void)
{
    static uint32_t rate;
    static int init;

    if (!init) {
        const char *v = p4cfg_get("video.framerate"); /* video.framerate in the INI, P4PC_FRAMERATE in the environment */
        long n = v != NULL && v[0] != '\0' ? strtol(v, NULL, 10) : 30;

        init = 1;
        if (getenv("P4PC_DT_NOLAG") != NULL && atoi(getenv("P4PC_DT_NOLAG")) == 0)
            p4_dt_nolag = 0;
        rate = n >= 60 ? 60u : 30u;
        if (n > 60)
            fprintf(stderr, "p4pc dt: P4PC_FRAMERATE=%ld is limited to 60\n", n);
        if (rate > 30u)
            fprintf(stderr, "p4pc dt: EXPERIMENTAL 60 Hz update mode where the roster allows (P4PC_FRAMERATE), 30 Hz elsewhere\n");
    }
    return rate;
}

/* ---- the roster ----
 * CONT: runs on every update of the mode: converted (its continuous state advances by p4_dt, its counters by p4_dt_ticks) or with no per-update state at all. Everything that draws is
 *       here, because the ordering of the draw tasks is rebuilt by the tasks every update.
 * OK:   runs on the tick update only (state machines, loaders, services): known not to draw anything that must be on a sub-tick update's picture.
 * Any other task alive turns the mode off for that tick. The names are compared on their first 23 characters. */
static const char *const kCont[] = {
    /* the hero: the pad task (live stick, step by p4_dt), the collision controllers (they apply what a step set), the camera that follows */
    "player pad proc", "rotate pc", "collision controler", "collis mover", "field camera controler", "field camera cylinder", "field camera rotation", "collis sphere",
    /* the 3D draw: the scene draw tasks, the 3D brackets, the shadow passes (a model's draw advances its animation by p4_dt) */
    "3D Draw Begin", "3D Draw End", "shadow node(camera all ", "shadow map camera", "renderTex for shadow", "draw opac field", "draw opac field object", "draw character model",
    "draw trans field obj pr", "draw persona model", "draw trans field object", "draw trans field", "draw trans field(sort)", "draw trans NPC(sort)",
    /* the root's draw brackets and the flip */
    "2D Draw Begin", "2D Draw Pre End", "2D Draw End", "3D on 2D Zclear", "3D on 2D Draw Begin", "3D on 2D Draw End", "etc Draw Begin", "etc Draw", "etc Draw End", "drawBustupProc",
    "<<< show raster >>>",
    /* the model effect system: the model draws queue their effects into per-layer pools every update and these render tasks drain them (each is a pure render of one layer): they must run every
     * update or the pools of the sub-tick updates pile up (a hang in a Tartarus floor); the effects' own stepping (effect_program, the sequencer; the motion data) is on the tick */
    "effect_back", "effect_attach", "effect_3d", "effect_front", "effect_custom", "effect_2d", "effect_bustup", "effect_fade",
    /* the field's HUD: it draws every update (AUDIT PENDING: assumed to hold no per-update counter in a steady free roam) */
    "h_area_panel_draw_proc", "CalenderDraw", "H_DayPartsDraw", "H_DayPartsPos", "field icon draw", "draw command", "field filter", "SceneManager Draw",
    /* a Tartarus floor's HUD: the party panel, the map (AUDIT PENDING, as above) */
    "epl(kosaka)", "h_party_panel_draw_proc", "h_party_pnl_sub_draw", "smap_symbol_dirp", "y_smap draw proc", "y_smap mask draw ", "y_staire_disp_proc", "y_StratumParts_proc", "y_boxfill proc",
    "y_tmx_disp_ex_proc", "y_tmx_disp_proc",
    NULL,
};

static const char *const kOk[] = {
    "rootProc", "admini", "koma_Manager", "3D Draw", "scene draw CTL", "game root", "field root", "epl delay(kosaka)", "badstat CTL", "enemy pop scheduler",
    "field event", "atomic fade CTL", "trans wall CTL", "SceneManager Task", "mcWNDProc", "mcWNDProcDraw", "mcProc", "mcProcDraw", "BootupCheckMemcard", "H_SfdPlay",
    "RMD fade CTL", "HonpenFileSetup", "HonpenItemTblDataRead", "btlTableReload", "read startup data", "NOW LOADING", "rmd fade(kosaka)", "after effect render",
    /* idle in a free roam (no window, no effect plays): not on a sub-tick update's picture */
    "fontMan", "CalcMsgMng", "DrawMsgMng", "MsgAssist", "H_AfsSetProc", "fclBank", "effect_program", "effect_crossfade",
    /* a Tartarus floor: the floor loader, the enemies' and followers' thinking (they queue the walk points on the tick; the movers, on the roster above, walk them at 60 Hz) */
    "automatic dungeon ", "ene think proc", "npc think proc", "supporter proc", "delay model free",
    NULL,
};

/* Tasks known by their update function: the script tasks (every *_init and event script is named by its procedure) run on the tick. The word at +0x34 of a task is the guest
 * address of its update function (p4_fn_h2g of the decomp's scrScriptProcess). */
#define TASK_UPDATE_FN 0x34u
extern void *scrScriptProcess(void *task);
static uint32_t scriptUpdateAddress(void)
{
    static uint32_t a;

    if (a == 0)
        a = P4_FN_H2G(scrScriptProcess);
    return a;
}

static int nameIn(const char *const *table, const char *name)
{
    int i;

    for (i = 0; table[i] != NULL; i++)
        if (strncmp(table[i], name, 23) == 0)
            return 1;
    return 0;
}

static int envList(const char *env, const char *name)
{
    const char *p = getenv(env);
    size_t n = strnlen(name, 23);

    while (p != NULL && *p != '\0') {
        const char *e = strchr(p, ';');
        size_t len = e != NULL ? (size_t)(e - p) : strlen(p);

        if (len == n && strncmp(p, name, n) == 0)
            return 1;
        p = e != NULL ? e + 1 : p + len;
    }
    return 0;
}

static int taskCont(const char *name)
{
    return nameIn(kCont, name) || envList("P4PC_DT_CONT", name);
}

static int taskOk(const char *name)
{
    static int any = -1;

    if (any < 0)
        any = getenv("P4PC_DT_ANY") != NULL && getenv("P4PC_DT_ANY")[0] == '1';
    return any || nameIn(kOk, name) || envList("P4PC_DT_OK", name);
}

/* kwlnTaskUpdate: whether the task runs in this update, and the p4_dt it runs with: 0.5 for a roster (CONT) task, 1.0 for a tick-only one, so the code an unconverted task
 * calls (shared helpers that read p4_dt) does what it does at 30 Hz. With the mode off every task gets 1.0 and runs. */
/* P4PC_DT_WATCHDOG=1: a thread that says, once a second, which task an update is stuck in when the update counter has not moved for 3 s (a diagnostic for a mode that hangs) */
static volatile char sCurTask[24];
static int sWatch = -1;

static int SDLCALL watchdog(void *unused)
{
    uint64_t last = 0;
    int quiet = 0;

    (void)unused;
    for (;;) {
        char name[24];

        SDL_Delay(1000);
        if (sUpdateSerial != last) {
            last = sUpdateSerial;
            quiet = 0;
            continue;
        }
        if (++quiet >= 3) {
            memcpy(name, (const void *)sCurTask, 23);
            name[23] = 0;
            fprintf(stderr, "p4pc dt watchdog: update %llu (tick %llu, ticks flag %d, active %d) has not finished for %d s, in the task \"%s\"\n", (unsigned long long)sUpdateSerial,
                    (unsigned long long)sGameTicks, (int)p4_dt_ticks, (int)p4_dt_active, quiet, name);
            fflush(stderr);
        }
    }
    return 0;
}

int p4dt_task_begin(const char *name)
{
    if (sWatch < 0) {
        sWatch = getenv("P4PC_DT_WATCHDOG") != NULL;
        if (sWatch)
            SDL_CreateThread(watchdog, "dtwatch", NULL);
    }
    if (sWatch) {
        strncpy((char *)sCurTask, name, 23);
        sCurTask[23] = 0;
    }
    if (!p4_dt_active) {
        p4_dt = 1.0f;
        return 1;
    }
    if (taskCont(name)) {
        p4_dt = 0.5f;
        return 1;
    }
    p4_dt = 1.0f;
    return p4_dt_ticks != 0;
}

/* ---- the task lists (kwlnTask.c: the statics sit at their retail addresses) ---- */

#define LIST_RUNNING 0x007ce07cu
#define LIST_STAGED 0x007ce064u
#define TASK_PRIORITY 0x20u
#define TASK_NEXT 0x40u

static uint32_t g32(uint32_t guest, uint32_t off)
{
    return P4_G32(guest + off);
}

#define ITFMES_USED 0x00959ed0u /* gItfMesManager.pool.usedHead: a live message window is an entry with its object at +0xc */

/* The hero is free: the field event task's work (event type 1, input not locked, no object script, no battle) and the pad task's work (state 1, not in a controlled mode) say so, and no
 * message window is alive. The mode runs only then: an event, a menu or a battle is the 30 Hz game. */
static int heroFree(uint32_t fevent, uint32_t ppad)
{
    uint32_t w, e, pw, rot;
    int i, turning = 0;

    if (fevent == 0 || ppad == 0)
        return 0;
    pw = g32(ppad, 0x3c);
    rot = pw != 0 ? P4_G32(pw + 0x50) : 0; /* VPadWork.rotateTask: the hero's turn on the spot, which locks the input while it runs (K_VPad_StartRotate) and is converted */
    if (rot != 0) {
        const uint32_t rw = g32(rot, 0x3c);

        turning = rw != 0 && P4_G32(rw + 0x40) == 1; /* PcRotateWork.state: PCROTATE_STATE_ROTATING */
    }
    w = g32(fevent, 0x3c);
    if (w == 0 || P4_G32(w) != 1 || P4_G32(w + 4) != 0 || P4_G32(w + 8) != 0 || (P4_G32(w + 0x60) != 0 && !(turning && P4_G32(w + 0x60) == 1)) || P4_G32(w + 0x64) != 0)
        return 0;
    w = pw;
    if (w == 0 || P4_G32(w) != 1 || P4_G32(w + 0x5c) == 1 || P4_G32(w + 0x60) == 1)
        return 0;
    (void)i;
    (void)e;
    return 1;
}

/* 1 when every task alive is on the roster, the field is running and the hero is free. */
static int rosterAllows(void)
{
    uint32_t fevent = 0, ppad = 0;
    static int logOn = -1, censusOn = -1;
    static char seen[256][24];
    static int nseen;
    const uint32_t heads[2] = {LIST_RUNNING, LIST_STAGED};
    int field = 0, ok = 1, l;
    char blockers[8][24];
    int nblock = 0;

    if (logOn < 0) {
        logOn = getenv("P4PC_DT_LOG") != NULL;
        censusOn = getenv("P4PC_DT_CENSUS") != NULL;
    }
    for (l = 0; l < 2; l++) {
        uint32_t node = g32(heads[l], 0);
        int guard = 0;

        while (node != 0 && guard++ < 4096) {
            const char *name = (const char *)P4_G2H(node);
            const int known = taskCont(name) || taskOk(name) || g32(node, TASK_UPDATE_FN) == scriptUpdateAddress();

            if (strncmp(name, "field root", 23) == 0)
                field = 1;
            else if (strncmp(name, "field event", 23) == 0)
                fevent = node;
            else if (strncmp(name, "player pad proc", 23) == 0)
                ppad = node;
            if ((logOn || censusOn) && nseen < 256) {
                int i;

                for (i = 0; i < nseen; i++)
                    if (strncmp(seen[i], name, 23) == 0)
                        break;
                if (i == nseen) {
                    memcpy(seen[nseen], name, 23);
                    seen[nseen][23] = 0;
                    nseen++;
                    fprintf(stderr, "p4pc dt: task \"%.23s\" priority %u update %08x %s (flip %u)\n", name, (unsigned)g32(node, TASK_PRIORITY),
                            (unsigned)g32(node, TASK_UPDATE_FN), known ? (taskCont(name) ? "CONT" : "OK") : "not on the roster", (unsigned)p4pc_flip_count());
                }
            }
            if (!known) {
                ok = 0;
                if (nblock < 8) {
                    memcpy(blockers[nblock], name, 23);
                    blockers[nblock][23] = 0;
                    nblock++;
                }
            }
            node = g32(node, TASK_NEXT);
        }
    }
    if (logOn && field && !ok && nblock > 0 && heroFree(fevent, ppad)) {
        /* the hero is free in a field and only unknown tasks keep the mode off: the ones to put on the roster (once per name) */
        static char said[64][24];
        static int nsaid;
        int b, i;

        for (b = 0; b < nblock; b++) {
            for (i = 0; i < nsaid; i++)
                if (strncmp(said[i], blockers[b], 23) == 0)
                    break;
            if (i == nsaid && nsaid < 64) {
                memcpy(said[nsaid++], blockers[b], 24);
                fprintf(stderr, "p4pc dt: BLOCKS a free roam: task \"%.23s\" (flip %u)\n", blockers[b], (unsigned)p4pc_flip_count());
            }
        }
    }
    {
        const int free = field && ok ? heroFree(fevent, ppad) : 0;
        static int lastWhy = -1;
        const int why = !field ? 1 : !ok ? 2 : !free ? 3 : 0;

        if (logOn && why != lastWhy) {
            lastWhy = why;
            fprintf(stderr, "p4pc dt: at flip %u the mode is %s\n", (unsigned)p4pc_flip_count(),
                    why == 0 ? "allowed" : why == 1 ? "off: no field" : why == 2 ? "off: a task is not on the roster" : "off: the hero is not free (event, input lock, pad task state)");
        }
        return why == 0;
    }
}

/* P4PC_DT_LOG=1: every 600 ticks, how many updates the loop made in the host time since the last line (the update rate in a real-time run) */
static void statsLine(void)
{
    static uint64_t lastNs, lastUpdates, lastTicks;
    static unsigned long updates;
    const uint64_t now = p4_os_now_ns();

    if (lastNs != 0 && sGameTicks - lastTicks >= 600u) {
        fprintf(stderr, "p4pc dt: %llu ticks and %llu updates in %.2f s of host time: %.1f ticks/s, %.1f updates/s; %llu pairs so far, %llu plain ticks\n", (unsigned long long)(sGameTicks - lastTicks),
                (unsigned long long)(sUpdateSerial - lastUpdates), (double)(now - lastNs) * 1e-9, (double)(sGameTicks - lastTicks) * 1e9 / (double)(now - lastNs),
                (double)(sUpdateSerial - lastUpdates) * 1e9 / (double)(now - lastNs), (unsigned long long)sPairs, (unsigned long long)sPlainTicks);
        if (sTickWorkN != 0 && sSubWorkN != 0)
            fprintf(stderr, "p4pc dt: work per update in the mode (start to flip): tick update %.3f ms (%llu), sub-tick update %.3f ms (%llu)\n", (double)sTickWorkNs * 1e-6 / (double)sTickWorkN,
                    (unsigned long long)sTickWorkN, (double)sSubWorkNs * 1e-6 / (double)sSubWorkN, (unsigned long long)sSubWorkN);
        sTickWorkNs = sSubWorkNs = sTickWorkN = sSubWorkN = 0;
        lastNs = now;
        lastUpdates = sUpdateSerial;
        lastTicks = sGameTicks;
    } else if (lastNs == 0) {
        lastNs = now;
        lastUpdates = sUpdateSerial;
        lastTicks = sGameTicks;
    }
    (void)updates;
}

/* ---- the update loop ---- */

static int sPhase; /* 1: the next update is the sub-tick update of a pair */
static int sWasOn;
static int sAllowedRun, sHold; /* the roster has allowed the mode for this many ticks in a row; the decision of this tick */

/* the update's own work, from its start to its flip's wait (the game thread's CPU and the time it waited for the render thread; not the VBLANK wait): called by the two flips */
void p4dt_work_note(void)
{
    const uint64_t now = p4_os_now_ns();

    if (sBeginNs != 0 && p4_dt_active) {
        if (p4_dt_ticks != 0) {
            sTickWorkNs += now - sBeginNs;
            sTickWorkN++;
        } else {
            sSubWorkNs += now - sBeginNs;
            sSubWorkN++;
        }
    }
    sBeginNs = 0;
}

void p4dt_begin_update(void)
{
    sUpdateSerial++;
    sBeginNs = p4_os_now_ns();
    p4_dt = 1.0f; /* between tasks (the services, the flip's tail) the update is plain */
    if (p4dt_rate() <= 30u) {
        return; /* p4_dt, p4_dt_ticks, p4_dt_active keep their initial values: the game's own update */
    }
    if (sPhase == 1) {
        sPhase = 0;
        p4_dt = 0.5f;
        p4_dt_ticks = 0;
        p4_dt_active = 1;
        return;
    }
    sGameTicks++;
    if (getenv("P4PC_DT_LOG") != NULL)
        statsLine();
    {
        /* P4PC_DT_ON_DELAY=<ticks> (default 1: at once): the mode turns on only after the roster has allowed it that many ticks in a row. The roster does flicker for a tick (an input lock of one tick
         * when the hero crosses a hit box: a 33 ms frame between 16.7 ms ones); measured with 4: the flicker becomes 133 ms of 30 Hz frames, which is worse, so the default is no delay. It turns off at once. */
        static int delay = -1;
        const int allowed = rosterAllows();

        if (delay < 0) {
            const char *v = getenv("P4PC_DT_ON_DELAY");

            delay = v != NULL && atoi(v) > 0 ? atoi(v) : 1;
        }
        sAllowedRun = allowed ? sAllowedRun + 1 : 0;
        sHold = allowed && (sWasOn || sAllowedRun >= delay);
    }
    if (sHold) {
        if (!sWasOn && getenv("P4PC_DT_LOG") != NULL)
            fprintf(stderr, "p4pc dt: on at flip %u (host %llu ns, update %llu)\n", (unsigned)p4pc_flip_count(), (unsigned long long)p4_os_now_ns(), (unsigned long long)sUpdateSerial);
        sWasOn = 1;
        sPhase = 1;
        sPairs++;
        p4_dt = 0.5f;
        p4_dt_ticks = 1;
        p4_dt_active = 1;
    } else {
        if (sWasOn && getenv("P4PC_DT_LOG") != NULL)
            fprintf(stderr, "p4pc dt: off at flip %u after %llu pairs (host %llu ns, update %llu)\n", (unsigned)p4pc_flip_count(), (unsigned long long)sPairs, (unsigned long long)p4_os_now_ns(), (unsigned long long)sUpdateSerial);
        sWasOn = 0;
        sPlainTicks++;
        p4_dt = 1.0f;
        p4_dt_ticks = 1;
        p4_dt_active = 0;
    }
}

uint32_t p4dt_input_clock(void)
{
    return p4pc_flip_count() - (p4_dt_ticks == 0 ? 1u : 0u);
}

int p4dt_sub_update(void)
{
    return p4_dt_ticks == 0;
}

uint64_t p4dt_game_ticks(void)
{
    return sGameTicks;
}

/* ---- the live pad of a sub-tick update ----
 * kwlnTaskUpdate copies the game's cooked pad records (gWorkPads, made at the tick) into the record every task reads (gPads). On a sub-tick update this puts the live sticks and held
 * buttons of port 0 over that copy and clears the edges, so a press is seen once, by the tick, and a stick is as new as the update. gWorkPads itself is not touched: the next tick's
 * edge detection compares against its own previous read, as at 30 Hz. */
#define GPADS 0x007e0940u
/* offsets of HPad.btn (decomp include/h_pad.h, HPadButtons): pressed, justPressed, previousPressed (the decomp's name since gate 568 for what was `released`), justPressedRepeat
 * (was `justReleased`: the press edge plus the auto-repeat of the directions and face / shoulder buttons) */
#define HPAD_BTN_PRESSED 0x0cu
#define HPAD_BTN_JUST_PRESSED 0x0eu
#define HPAD_BTN_PREVIOUS_PRESSED 0x10u
#define HPAD_BTN_JUST_PRESSED_REPEAT 0x12u
#define HPAD_LSTICK_X 0x1eu
#define HPAD_RSTICK_X 0x20u

void p4dt_pad_overlay(void)
{
    const uint8_t *packet = sPacket;

    if (sPacketSerial != sUpdateSerial) { /* one read of the live pad per update, whatever the number of tasks */
        sPacketSerial = sUpdateSerial;
        sPacketOk = func_005119e0(0, 0, sPacket) == 32 && sPacket[0] == 0;
    }
    if (!sPacketOk)
        return;
    if (packet[1] == 0x79 || packet[1] == 0x73) { /* analog packets: the sticks */
        P4_G8(GPADS + HPAD_RSTICK_X + 0) = packet[4];
        P4_G8(GPADS + HPAD_RSTICK_X + 1) = packet[5];
        P4_G8(GPADS + HPAD_LSTICK_X + 0) = packet[6];
        P4_G8(GPADS + HPAD_LSTICK_X + 1) = packet[7];
    }
    P4_G16(GPADS + HPAD_BTN_PRESSED) = (uint16_t)(((uint16_t)(uint8_t)~packet[2] << 8) | (uint8_t)~packet[3]);
    P4_G16(GPADS + HPAD_BTN_JUST_PRESSED) = 0;
    P4_G16(GPADS + HPAD_BTN_PREVIOUS_PRESSED) = 0;
    P4_G16(GPADS + HPAD_BTN_JUST_PRESSED_REPEAT) = 0;
}
