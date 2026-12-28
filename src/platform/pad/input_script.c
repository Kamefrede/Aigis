/* State-keyed scripted input: P4PC_INPUT_SCRIPT=<file> (docs/p3/INPUT-SCRIPTS.md, include/p4pc/input_script.h).
 *
 * A step waits on the game's own memory before it presses: the field scene, the hero's control, a message window, a procedure that
 * started, the Town Map cursor, the battle command wheel, a flag. Every flip (the pad poll, game thread) the state is read once into
 * a snapshot; the current step looks at it. A wait that does not come true within its timeout (in flips) fails loudly: the step,
 * the state and the last log lines on stderr, exit code 4. The state is read from the words the game keeps (gMtScene, the kwln task
 * lists, the field event task's work, the message manager's pool, the lmap menu task, gBcmWork, the flags): never from pixels.
 *
 * Script (one step per line, `#` comments):
 *   wait COND... [timeout=N] [stable=N]       until every COND holds on `stable` consecutive flips (default 2; with `control` 4)
 *   press BTN [hold=N] [gap=N]                BTN down for hold flips (3), then gap flips up (2)
 *   hold BTN N                                BTN down for N flips (BTN may be several: up+left)
 *   hold BTN until COND... [timeout=N]        BTN down until the COND holds (the timeout fails)
 *   spam BTN [every=N] [hold=N] until COND... [timeout=N]   press BTN every N flips (40) until the COND holds
 *   talk [idle=N] [hold=BTN] until COND... [timeout=N] Cross whenever a message page waits for a button or a choice window takes input (at most one press per 8 flips),
 *                                             and every idle=N (90) flips when nothing else happens, until the COND holds
 *   sleep N                                   N flips
 *   teleport X Y Z [nudge=BTN] [post=N] [press=BTN]       the party is put there at the next hero update (debug only). The hero's controller updates only while he moves, so BTN
 *                                             (up) is held until it happened and for post (4) flips after: he faces that way (hit boxes with mode 1 want that)
  *   teleport enemy [N] [maxgroup=G] [mingroup=G] [nudge=BTN] [post=N]   onto the nearest living enemy (with at most / at least G in its encounter group) of the field (gFldUnitsEc) or onto enemy N: contact starts the fight (P4PC_INPUT_STATE_LOG=3 lists them)
 *   teleport hit ID [off=X,Z] [nudge=BTN] [post=N] [press=BTN]   onto the middle (off: this far from it) of the scene's hit box ID (hex; a Tartarus floor: 3400 the stairs up, 3401 the Access Point when the floor has one)
 *   assert COND...                            fail now unless the COND holds
 *   rngkeep SEED                              DEV ONLY: at each flip the generators start again from a state that the turn and the units' actions decide (0: no more), see keepRng
 *   rngarm                                    DEV ONLY: the route's `rng` lines load immediately before the next datCalcRand call (a battle's set-up rolls), from inside the game
 *   rnglog 0|1                                DEV ONLY: the RpRandom / effMiscRand draw log on / off (`RngDraw n value flip=f`, `EffRng n value flip=f`; P4PC_LOG_RNG=1 from the start)
 *   rngload [FILE]                            DEV ONLY: a retail RNG snapshot (tools/p3/oracle/rngstate.py) into guest RAM; FILE, else the route's `rng KEY WORDS..` lines, else P4PC_RNG_LOAD (without a step: at the first command wheel). See the rngload section below
 *   flag N V                                  DEV ONLY: flag N of the game becomes V (0 or 1)
 *   poke ADDR[>OFF] VALUE                     DEV ONLY: writes 16 bits of the game's memory (hexadecimal, even; >OFF follows the pointer at ADDR)
 *   partymember SLOT ID                       DEV ONLY: the hero's companion in SLOT (0 to 2) becomes the party member ID in the next fight, 0 none
 *   partyskill SKILL [ID]                     DEV ONLY: in a fight, the last skill of the Persona of every party member, or of member ID, becomes SKILL (0x1d2 repels slash)
 *   foebad MASK | partybad MASK [allies|ID]   DEV ONLY: the ailments of every enemy, or of the living party, in a fight (hexadecimal, UNIT_BADSTATUS_*; 0 cures)
 *   tactic N                                  DEV ONLY: every living companion in a fight gets the tactic N (enum AiTactic)
 *   party ID[,ID[,ID]]                        DEV ONLY: the companions from the next scene on, by their numbers, as the save has them
 *   actlog 0|1                                DEV ONLY: a line for each action of a fight (see logActions)
 *   script FILE PROCEDURE                     DEV ONLY: starts a procedure of a script (FILE: see p4pc/script_run.h) as a hit box would, when the hero has control
 *   talk pick=N until COND...                 each question gets its entry N (the last one when it has fewer), the next one each time it comes back
 *   log TEXT...                               a line "[input_script] log: TEXT" on stderr
 *   shot NAME                                 a screenshot of the next presented frame (shot_NAME.png beside P4PC_CAPTURE_PNG)
 *   measure                                   every frame is drawn from here on (P4PC_TURBO=2 drew none before) and a new perf window starts (P4PC_DIAG): a scenario's scene
 *   exit [CODE]                               leave the process (after a pending shot)
 * COND: field=f007_009 | control | nocontrol | msg_open | msg_closed | msg_ready | choice | nochoice | choice_ready | choice_cursor=N |
 *       proc=NAME | proc_end=NAME | log=TEXT | task=NAME | notask=NAME | menu=townmap | cursor=N | slot=N | battle | battle=command (the player's COMMAND wheel) | battle=target |
 *       battle=allout (the All-Out Attack prompt) | date=M/D | day=N (days since 4/5) | time=N (1 early morning .. 5 after school, 6 evening, 7 late night, 8 dark hour) | floor=N (Tartarus) | access (the floor has its Access Point) | hit=ID / nohit=ID (the scene has that hit box; hex) |
 *       herohp<N | herosp<N | allylow<N (a living ally below N HP) | anydead (the battle's party: HP and SP of the DatUnits) | enemy (a living Shadow on the field) | enemy<N (one whose encounter group has fewer than N members)
 *       COND... or COND...  (alternatives: the step holds when every condition of one group holds) | nobattle | flag=N[:V] | flip=N (at least) | near=X,Z,R | event=N | prompt (the prompt icon is up: Cross acts) | title=N | title_ready (mode 8: the title's parts are done; modes 9 and 17: the menu takes input) | title_cursor=N | word=ADDR[>OFF...]:VALUE (a game word; `>` follows a pointer)
 * `proc=`, `proc_end=` and `log=` see the lines the game printed since the previous `wait` completed.
 *
  * P4PC_INPUT_SCRIPT_EXIT=1 leaves the process (code 0) when the last step is done (a test run). P4PC_INPUT_SCRIPT_LOG=0 silences the per-step lines; P4PC_INPUT_STATE_LOG=1 prints the state whenever it changes (a probe for new scripts: works
 * without a script), 2 adds the task list changes and the message manager's raw words. P4PC_INPUT_SCRIPT_TIMEOUT_SCALE=PERCENT scales every timeout. */
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "p4pc/guest.h"
#include "p4pc/input_script.h"
#include "p4pc/pace.h"
#include "p4pc/script_run.h"
#include "p4pc/settings.h"
#include "p4pc/sound_call.h"
#include "pad_sdl.h"

extern uint32_t datGetFlag(int32_t bit);
extern void datSetFlag(int32_t bit, int32_t on);
extern int16_t datGetDaysSinceApr5(void);   /* the calendar: 0 = 4/5 (g_data.c) */
extern uint8_t datGetTime(void);            /* the time of day: 1 early morning .. 5 after school, 6 evening, 7 late night, 8 dark hour (datCalendar.h) */
extern void *K_Field_Get(void);              /* the Field (decomp/include/Kosaka/Field/k_field.h) */
extern uint32_t K_FldDungeon_GetCurrentFloor(void);   /* the Tartarus floor (0 outside a dungeon) */
extern uint16_t datGetItemCount(int16_t pcId, int16_t index);   /* g_data.c: the equipment / item counts of pc 1 (the bag): index 4000 + n is consumable n of sDatConsumableNames */
extern void p4gl_context_capture_next(const char *path);
extern void p4gl_context_draw_between(unsigned delay, unsigned count);
extern void p4diag_restart_window(void);
extern int p4gl_context_capture_written(void);
extern uint32_t p4pc_flip_count(void);
extern void p4pc_rng_log_set(int on);                  /* kernel_init.c: the RpRandom / effMiscRand draw log (P4PC_LOG_RNG), the `rnglog` step */
extern void p4pc_state_dump_request(unsigned flip);   /* state_dump.c: the RAM dump of that flip (P4PC_DUMP_RAM prefix), the `dump` step */

/* ---- the game's words (guest addresses of the retail image) ---- */
#define A_MTSCENE 0x007cd540u        /* gMtScene: major +0, minor +4, manager +8 */
#define RESRC_MODELCHAR 1u           /* Resrc (decomp/include/Scene/resrcManager.h): the manager's lists by type, and the words of an entry */
#define RESRC_MODELNPC 3u
#define RESRC_FLAGS 0x28u
#define RESRC_VISIBLE 2u
#define RESRC_NEXT 0xf8u
#define A_TASK_RUNNING 0x007ce07cu   /* kwlnTask lists (kwlnTask.c): running head, staged head; next at +0x40 */
#define A_TASK_STAGED 0x007ce064u
#define A_ITFMES_USED 0x00959ed0u    /* gItfMesManager.pool.usedHead (0x959ec0 + 0x10); entry: next +4, object +0xc */
#define A_AFFTBL 0x007ce414u         /* gDatEnemyAffinityRows (decomp datCalc.c): the pointer to the enemy affinity table, DatAffinityRow (16 halfwords) per DatUnit.id2 */
#define A_SWINGS 0x007ce294u         /* gFldWeaponTimings: eight FldEventWeaponTiming of 0x18 bytes, one for each type of weapon */
#define A_BTL 0x007ce3ecu            /* gBtl */
#define A_BCM 0x007ce2e8u            /* gBcmWork: flags +0, state +0x10 (reads 0 in the port: the port's gBcmWork is not at its retail address; the work is found through the panel task below) */
#define A_BTLPANEL 0x007ce2e4u       /* sBtlPanelTask (bp_root.c): the "battle panel" task; workData (+0x3c) is the BpRootWork: flags +0 (4 = the command input runs), the BcmWork at +0x20 */
#define A_OPWAIT 0x007ce3b8u         /* sOpWait (op_wait.c): flags +0 (4, 8) */
#define A_OPMENU 0x007ce3b4u         /* sOpMenu (op_menu.c): flags +0 (8 = busy: the menu modes 9 and 0x11 take no input) */
#define A_OPTITLE 0x007ce3acu        /* sOpTitle (op_title.c): flags +0 (4) */
#define A_ENEMIES 0x0086eda0u        /* gFldUnitsEc: FldUnit[] (0x1c0 each: genusBase +0x48, model +0x50; the model's matrix position is at model +0x30) */
#define A_ENEMY_COUNT 0x007ce28cu    /* gFldUnitsEcCount */
#define A_FLDTELE 0x0086e580u        /* gFldDungeonTeleport: state +0 (0 not chosen, 1 the Access Point is placed, 2 none on this floor) */
#define A_HEROUNIT 0x00836224u       /* gGlobalWork.heroUnit (gGlobalWork 0x00836200 + 0x24): the protagonist's DatUnit */
#define A_HERONEXTEXP 0x00836268u    /* gGlobalWork.heroStatus.exp (gGlobalWork 0x00836200 + 0x60 + 8; the decomp's name said the opposite until gate 552): the protagonist's total EXP, a counter that rises (docs/p3/M3-REPORT.md "Measured EXP"); the Status page's NEXT EXP is the next level's threshold minus it */
#define A_SLBLOCK 0x00836274u        /* gGlobalWork.heroStatus.socialLink (gGlobalWork 0x00836200 + 0x60 + 0x14, DatSocialLinkBlock, 0x508 bytes): activeSocialLink s16 +0, socialLinkStat[30] s8 +2 (the rank), socialLinkExp[30] u32 +0x20 */
#define A_WHEELCMD 0x0083a5a8u       /* gGlobalWork.auxData[0x33]: the command wheel's remembered command (0 none = Attack, 12 / 11 the ids stored for the entries of type 0 and 2, a skill's id otherwise: bcm_main.c) */
#define A_HEROPERSONA 0x00836ba8u     /* gGlobalWork.heroPersona (DatHeroPersona): equippedPersona s16 +0 (0..11), personas[12] of 0x34 bytes at +4 (DatPersonaWork: flags u16 +0, id u16 +2, level u8 +4) */
#define A_PCS 0x00833948u            /* gPcs: DatPc[] of 0x364 bytes, the unit at +4 (party member id N: gPcs[N]) */
#define A_OPROOT 0x007ce388u         /* sOpRoot (op_root.c, the title): mode +4, selected item +0x4520, stage +0x4528 */
#define A_PARTY 0x0083a6e0u          /* gGlobalWork.partyIds: three companions, s16, 0 for none */
#define A_FLAGS 0x0083a21cu          /* the game's flags, one bit each */
#define A_PARTYIDS 0x0083a6e0u       /* gGlobalWork.partyIds: s16[3], the companions, 0 for none */
#define PC_PERSONA 0xdcu             /* DatPc.persona, a DatPersonaWork */
#define PERSONA_LAST_SKILL 0x1au     /* DatPersonaWork.skills[7], u16 */
#define PARTY_IDS 12                 /* party members have the numbers 1 (the protagonist) to 11 */
#define A_DAY 0x0083679cu            /* days since 4/5, s16; the time of day is the byte at +2 */
#define FLAGS 0x1600                 /* scrCommand_SET_FLAG_ON */
#define FLAG_EVENING 2693            /* FLG_TIME_IS_EVENING */
#define FLAG_CALENDAR_BUSY 5136      /* FLG_CLND_ACTION_RUNNING */
#define SCENE_REQUEST_SIZE 0x1cu
#define SEQ_FIELD 2                  /* AdminiSeqId (decomp/include/Main/admini.h) */
#define SEQ_EVENT 3
#define SEQ_DUNGEON 5
#define ROOT_START_FIELD_SCRIPT 11  /* FldRootState (decomp/include/Kosaka/Field/k_field.h) */
#define FIELD_SCRIPT_COPY 0x1048u    /* Field.fieldBuffer */
#define DUNGEON_REQUEST_SIZE 8u    /* SeqDungeon: the floor and the marker he arrives at */
#define EVENT_VIEWER "(ZikkiPlayMode)EventViewer"
#define MOVIES 44                    /* gSfdMovieTable */
/* HSfd (decomp/include/h_sfdply.h), the work of a task "H_SfdPlay" */
#define MOVIE_FRAME 0x64u            /* frame.frameNumber: the player's own count */
#define MOVIE_STATE 0x1e4u           /* s16, 0 idle, 2 waits for the fade, 3 to 5 plays */
#define MOVIE_ID 0x1eau              /* s16 */
#define MOVIE_TIMER 0x1eeu           /* s16 */
#define MOVIE_OWN_TASK 0x1f4u        /* set in the task that an event or the title makes for one movie */
#define MOVIE_REINIT 0x1fcu          /* the renderer comes back in the flip after the movie */
#define MOVIE_FADE_OUT 0x204u
#define MOVIE_FADE_IN 0x208u
#define MOVIE_FLAGS 0x20cu

#ifdef P4_GUEST64
#define IS_TOP (P4_GUEST_SIZE - 4u)
#else
#define IS_TOP 0x01FFFFFCu
#endif

static uint32_t rd32(uint32_t a)
{
    uint32_t v;

    if (a < 0x00100000u || a > IS_TOP) {
        return 0;
    }
    memcpy(&v, P4_G2H(a), 4);
    return v;
}

static int rd16s(uint32_t a)
{
    uint16_t v;

    if (a < 0x00100000u || a > IS_TOP) {
        return 0;
    }
    memcpy(&v, P4_G2H(a), 2);
    return (int16_t)v;
}

static int rd8s(uint32_t a)
{
    if (a < 0x00100000u || a > IS_TOP) {
        return 0;
    }
    return *(volatile int8_t *)P4_G2H(a);
}

/* ---- the script ---- */
enum { C_FIELD = 1, C_CONTROL, C_NOCONTROL, C_MSG, C_NOMSG, C_CHOICE, C_NOCHOICE, C_CCURSOR, C_LOG, C_TASK, C_NOTASK, C_TOWNMAP, C_CURSOR, C_SLOT,
       C_BATTLE, C_BCMD, C_NOBATTLE, C_FLAG, C_FLIP, C_NEAR, C_EVENT, C_MSGREADY, C_CHOICEREADY, C_TITLE, C_TITLECUR, C_WORD, C_TITLEREADY, C_PROMPT, C_BTARGET, C_DATE, C_TIME, C_HIT, C_ACCESS, C_FLOOR, C_BALLOUT, C_NOHIT, C_OR, C_HEROHP, C_HEROSP, C_ALLYLOW, C_ANYDEAD, C_ENEMY, C_HEROBAD, C_FHP, C_FHERO, C_FSP, C_FDEAD, C_FPC, C_FSPC, C_FLV, C_BPC, C_EFOE, C_ENEMYG, C_ENEMYBIG, C_EFAFF, C_ATAC, C_TACCUR, C_EFDOWN,
       C_UIREADY, C_WHEEL, C_BSTATE, C_BSUB, C_SKILLID, C_SKILLCUR, C_ITEMID, C_PERSONAID, C_TURN, C_TARGET, C_EFHP, C_EFSP, C_BSP, C_BDEAD, C_TCOUNT, C_HAVE, C_EQUIPPED, C_SKILLOK, C_CTR, C_TSTRONG, C_TWEAK, C_SLRANK, C_SLACTIVE, C_TW, C_MS, C_EVENTOVER, C_EVENTFRAME, C_ACTING, C_BTLCAM, C_CUT, C_MOVIEFRAME, C_MOVIEOVER, C_SCRIPTOVER, C_SCRIPTSTOPS, C_SCRIPTWAITS };

typedef struct {
    int kind;
    int a, b;
    float x, z, r;
    char text[96];
    uint32_t chain[4];   /* word=: the base address, then the offsets of the pointer chain */
    int nchain, neg;
    int inv;               /* !COND: the condition is negated (any condition) */
} Cond;

enum { S_WAIT = 1, S_PRESS, S_HOLD, S_HOLDUNTIL, S_SPAM, S_SLEEP, S_TELEPORT, S_ASSERT, S_LOG, S_SHOT, S_EXIT, S_TALK, S_LABEL, S_GOTO, S_FOEHP, S_NAV, S_INC, S_DUMP, S_RNGLOAD, S_RNGLOG, S_RNG, S_RNGARM, S_KEY, S_MEASURE, S_SCENE, S_REACH, S_RNGKEEP, S_MOVIE, S_FLAG, S_SCRIPT, S_AILMENT, S_POKE, S_PARTYSKILL, S_PARTYMEMBER, S_TACTIC, S_ACTLOG, S_PARTY, S_TRACE, S_STATE, S_SOUND, S_PEOPLE };
enum { STATE_KEEP = 1, STATE_BACK, STATE_WRITE };

/* `event`, `area` and `floor`: the scene to ask the game for */
typedef struct {
    int seq;               /* AdminiSeqId: SEQ_FIELD (an area), SEQ_EVENT or SEQ_DUNGEON (a floor) */
    int major, minor, sub; /* the event, its variant and sub-variant; the area's two numbers and the marker he arrives at; or the floor, 0 and the marker */
    int link;              /* event: the active social link */
    int day, time;         /* -1: as they are */
    int silent;            /* area: without what its script plays when the hero has arrived */
    int phase;
} SceneRequest;

#define MAX_CONDS 12
typedef struct {
    int kind, line;
    uint16_t button;
    int n4;                /* talk: the button of the last press */
    int n1, n2, n3;        /* press: hold, gap; spam: hold, every; sleep: n1; goto: the step index */
    int units;             /* foehp, partybad ...: whom, see unitsOf */
    int timeout, stable;
    float f[3];
    int maxgrp;            /* teleport enemy maxgroup=N: only a Shadow whose encounter group has at most N members (0: any) */
    int mingrp;            /* teleport enemy mingroup=N: only a Shadow whose encounter group has at least N members (0: any) */
    int hitid;             /* teleport hit ID: the hit box (type 13 id 0x3400 + n) of the scene to stand on */
    int elsepc;            /* wait/spam/talk/hold until ... else=LABEL: where a timeout goes instead of failing (-1: fail) */
    char elsename[48];
    Cond cond[MAX_CONDS];
    int ncond;
    char text[200];
    /* run state */
    int begun;
    unsigned t0, stable_count, last_press;
    int camera;            /* the battle camera's state when the step began: the `cut` condition */
    uint64_t ms0;          /* SDL_GetTicks() when the step began: the `ms=N` condition */
    SceneRequest scene;
    int sound, phase;       /* sound: SOUND_*, and how far it is */
    uint32_t work;          /* sound: the file or the task that it waits for */
    int pick;               /* talk pick=N: N + 1, 0 without it */
    int navsig, navready;   /* nav: the menu's signature at the last press, flips the UI has been ready */
} Step;

#define MAX_STEPS 20000
static Step *sSteps;
static int sNSteps, sPc;
static uint64_t sStepMs;   /* milliseconds since the running step began (`ms=N`) */
static int sStepCamera;    /* the running step's `camera` */
static int sMode = -1;        /* -1 unknown, 0 off, 1 on */
static int sMacro;            /* the running script is a macro of the port (p4pc_input_macro), started over whatever script there was */
static struct { Step *steps; int nsteps, pc, done, mode; unsigned start; } sSaved;   /* the script a macro interrupted */
static void macroEnd(void);
static int sStepLog = 1, sStateLog;
static int sTimeoutScale = 100;
#define N_CTR 8
static int sCtr[N_CTR];     /* `inc K` counts (a retry loop's attempt number), `ctrK>=N` asks: they survive goto and a reloaded save (the process lives on) */

static const struct { const char *name; uint16_t bit; } kButtons[] = {
    { "start", P4PC_PAD_START }, { "select", P4PC_PAD_SELECT }, { "cross", P4PC_PAD_CROSS }, { "circle", P4PC_PAD_CIRCLE },
    { "triangle", P4PC_PAD_TRIANGLE }, { "square", P4PC_PAD_SQUARE }, { "l1", P4PC_PAD_L1 }, { "r1", P4PC_PAD_R1 }, { "l2", P4PC_PAD_L2 },
    { "r2", P4PC_PAD_R2 }, { "l3", P4PC_PAD_L3 }, { "r3", P4PC_PAD_R3 }, { "up", P4PC_PAD_UP }, { "down", P4PC_PAD_DOWN },
    { "left", P4PC_PAD_LEFT }, { "right", P4PC_PAD_RIGHT },
};

/* one button, or several held together: up+left */
static uint16_t buttonBit(const char *s)
{
    uint16_t mask = 0;

    while (*s != '\0') {
        const char *plus = strchr(s, '+');
        const size_t n = plus != NULL ? (size_t)(plus - s) : strlen(s);
        size_t i;
        uint16_t bit = 0;

        for (i = 0; i < sizeof kButtons / sizeof kButtons[0]; i++) {
            if (strlen(kButtons[i].name) == n && strncmp(kButtons[i].name, s, n) == 0) {
                bit = kButtons[i].bit;
            }
        }
        if (bit == 0) {
            return 0;
        }
        mask |= bit;
        s += n;
        if (*s == '+') {
            s++;
        }
    }
    return mask;
}

static void die(const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "p4pc: INPUT_SCRIPT: ");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    fflush(stderr);
    exit(2);
}

/* ---- rngload: a retail RNG snapshot into guest RAM (dev only: tools/p3/oracle/rngstate.py writes the file) ----
 * The generators of the game: RpRandom (src/rw/rprandom.c: an additive lagged-Fibonacci over 31 words behind RpRandomGlobals {state, jptr, kptr, end} at rwGlobals + *iGpffffba88; one draw per
 * game frame even when nothing happens, kwlnRootUpdateShowRasterTask, plus the field's and the result screens' own draws), the Mersenne Twister of RpRandomSeedMT (624 words at 0x0095d410, index
 * at 0x007cdbc4), the effect generator effMiscRand (four words at 0x00957bf0: datCalcRand, i.e. every battle roll, and every particle emitter draw from it) and datCalcRand's previous percent roll
 * (0x007ce510: a roll within 3 of it is rerolled). The state words live in guest RAM in the port too, so a snapshot is a handful of stores. The state array's address is the port's own
 * (a heap block), so the file holds words and the two indices, never pointers. File lines (hex words; `#` comments):
 *   rp W0 .. W30      the 31 state words      rpj J / rpk K   jptr / kptr as word indices into them      mti N / mt W..   the MT index / words (any number per line, in order)
 *   eff X0 X1 X2 X3   effMiscRand             prev V          sPrevPercentRand                           frame N   (informational: the retail game-frame counter of the snapshot, logged)
 * A route can carry the snapshot itself (a remote run ships only the route): `rng KEY WORDS..` lines (at most 30 words each; the MT is left out), applied by an `rngload` with no FILE.
 * Neutral when unused (nothing runs without an `rngload` step or P4PC_RNG_LOAD). A missing part of the file leaves that generator alone. */
#define A_RWGLOBALS 0x00960070u
#define A_RPOFFSET 0x007ce778u       /* iGpffffba88: the offset of RpRandomGlobals inside rwGlobals */
#define A_MTWORDS 0x0095d410u
#define A_MTINDEX 0x007cdbc4u        /* uGpffffaed4 */
#define A_EFFRAND 0x00957bf0u        /* effMisc.c sRandState */
#define A_PREVPCT 0x007ce510u        /* datCalc.c sPrevPercentRand */
#define RP_WORDS 31
#define MT_WORDS 624

static void wr32(uint32_t a, uint32_t v)
{
    if (a >= 0x00100000u && a <= IS_TOP) {
        memcpy(P4_G2H(a), &v, 4);
    }
}

#define MAX_ROLLS 2048
typedef struct {
    uint32_t rp[RP_WORDS], mt[MT_WORDS], eff[4], prev, frame, mti;
    int have_rp, rpj, rpk, have_mt, nmt, have_eff, have_prev, have_mti;
    uint16_t rollMax[MAX_ROLLS], rollVal[MAX_ROLLS];   /* `rolls M V M V ..`: the retail outcomes of the battle's rolls (datCalcRand), in order: injected when the snapshot loads */
    int nrolls;
} RngSnap;
static RngSnap sRngPending = {{0}, {0}, {0}, 0, 0, 0, 0, -1, -1, 0, 0, 0, 0, 0, {0}, {0}, 0};   /* what the `rng` steps of the route (not a file) have collected since the last `rngload` */
static struct { uint16_t max[MAX_ROLLS], val[MAX_ROLLS]; int n, idx, on, mismatch; } sInject;   /* the installed table */
static RngSnap sRngArmed;      /* `rngarm`: the snapshot that p4pc_dcr_pre loads before the next battle roll */
static int sRngIsArmed;
static char *sRngLines[512];   /* the text of the route's `rng` steps */
static int sNRngLines;

static char *rngTok(char **p)
{
    char *t;

    while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n') {
        (*p)++;
    }
    if (**p == '\0') {
        return NULL;
    }
    t = *p;
    while (**p != '\0' && **p != ' ' && **p != '\t' && **p != '\r' && **p != '\n') {
        (*p)++;
    }
    if (**p != '\0') {
        *(*p)++ = '\0';
    }
    return t;
}

/* one line of a snapshot (`rp W0 .. W30`, `rpj J`, `rpk K`, `mti N`, `mt W..`, `eff X0 X1 X2 X3`, `prev V`, `frame N`) into S */
static void rngParseLine(RngSnap *s, char *line, const char *where)
{
    char *tok, *save = line;
    const char *key;
    int n = 0;

    if (line[0] == '#') {
        return;
    }
    key = rngTok(&save);
    if (key == NULL) {
        return;
    }
    if (strcmp(key, "rp") == 0) {
        while (n < RP_WORDS && (tok = rngTok(&save)) != NULL) {
            s->rp[n++] = (uint32_t)strtoul(tok, NULL, 16);
        }
        if (n != RP_WORDS) {
            die("rngload: %s: rp has %d words, not %d", where, n, RP_WORDS);
        }
        s->have_rp = 1;
    } else if (strcmp(key, "rpj") == 0 || strcmp(key, "rpk") == 0) {
        tok = rngTok(&save);
        if (tok != NULL) {
            *(key[2] == 'j' ? &s->rpj : &s->rpk) = (int)strtol(tok, NULL, 0);
        }
    } else if (strcmp(key, "mti") == 0) {
        tok = rngTok(&save);
        if (tok != NULL) {
            s->mti = (uint32_t)strtoul(tok, NULL, 0);
            s->have_mti = 1;
        }
    } else if (strcmp(key, "mt") == 0) {
        while ((tok = rngTok(&save)) != NULL) {
            if (s->nmt >= MT_WORDS) {
                die("rngload: %s: more than %d MT words", where, MT_WORDS);
            }
            s->mt[s->nmt++] = (uint32_t)strtoul(tok, NULL, 16);
        }
        s->have_mt = s->nmt == MT_WORDS;
    } else if (strcmp(key, "eff") == 0) {
        while (n < 4 && (tok = rngTok(&save)) != NULL) {
            s->eff[n++] = (uint32_t)strtoul(tok, NULL, 16);
        }
        s->have_eff = n == 4;
    } else if (strcmp(key, "prev") == 0) {
        tok = rngTok(&save);
        if (tok != NULL) {
            s->prev = (uint32_t)strtoul(tok, NULL, 16);
            s->have_prev = 1;
        }
    } else if (strcmp(key, "rolls") == 0) {
        while ((tok = rngTok(&save)) != NULL) {
            char *tv = rngTok(&save);

            if (tv == NULL || s->nrolls >= MAX_ROLLS) {
                die("rngload: %s: rolls wants MAX VALUE pairs (at most %d)", where, MAX_ROLLS);
            }
            s->rollMax[s->nrolls] = (uint16_t)strtoul(tok, NULL, 10);
            s->rollVal[s->nrolls] = (uint16_t)strtoul(tv, NULL, 10);
            s->nrolls++;
        }
    } else if (strcmp(key, "frame") == 0) {
        tok = rngTok(&save);
        if (tok != NULL) {
            s->frame = (uint32_t)strtoul(tok, NULL, 0);
        }
    } else {
        die("rngload: %s: unknown key '%s'", where, key);
    }
}

static void rngStore(const RngSnap *s)
{
    int i;

    if (s->have_rp) {
        const uint32_t g = A_RWGLOBALS + rd32(A_RPOFFSET), state = rd32(g), end = rd32(g + 12u);

        if (state < 0x00100000u || state + 4u * RP_WORDS > IS_TOP || end != state + 4u * RP_WORDS) {
            die("rngload: RpRandomGlobals at 0x%08x does not look initialised (state 0x%08x end 0x%08x)", g, state, end);
        }
        for (i = 0; i < RP_WORDS; i++) {
            wr32(state + 4u * (uint32_t)i, s->rp[i]);
        }
        if (s->rpj >= 0 && s->rpj < RP_WORDS && s->rpk >= 0 && s->rpk < RP_WORDS) {
            wr32(g + 4u, state + 4u * (uint32_t)s->rpj);
            wr32(g + 8u, state + 4u * (uint32_t)s->rpk);
        }
    }
    if (s->have_mt) {
        for (i = 0; i < MT_WORDS; i++) {
            wr32(A_MTWORDS + 4u * (uint32_t)i, s->mt[i]);
        }
    }
    if (s->have_mti) {
        wr32(A_MTINDEX, s->mti);
    }
    if (s->have_eff) {
        for (i = 0; i < 4; i++) {
            wr32(A_EFFRAND + 4u * (uint32_t)i, s->eff[i]);
        }
    }
    if (s->have_prev) {
        wr32(A_PREVPCT, s->prev);
    }
    if (s->nrolls > 0) {   /* the battle's rolls from here on are retail's, in order, as long as the maxima agree */
        memcpy(sInject.max, s->rollMax, sizeof sInject.max);
        memcpy(sInject.val, s->rollVal, sizeof sInject.val);
        sInject.n = s->nrolls;
        sInject.idx = 0;
        sInject.on = 1;
        sInject.mismatch = 0;
    }
}

static void rngApply(const RngSnap *s, const char *what, unsigned flip)
{
    rngStore(s);
    fprintf(stderr, "[input_script] rngload %s: flip=%u rp=%d(j=%d k=%d) mt=%d eff=%d prev=%d rolls=%d (retail frame %u)\n", what, flip, s->have_rp, s->rpj, s->rpk, s->have_mt, s->have_eff, s->have_prev, s->nrolls, s->frame);
}

static void rngLoadFile(const char *path, unsigned flip)
{
    FILE *f;
    char line[4096];
    RngSnap s;

    if (path == NULL || path[0] == '\0') {   /* no FILE, no P4PC_RNG_LOAD: the `rng` lines of the route */
        if (!sRngPending.have_rp && !sRngPending.have_eff) {
            die("rngload: no FILE, P4PC_RNG_LOAD is not set and the route has no `rng` lines");
        }
        rngApply(&sRngPending, "(the route's rng lines)", flip);
        memset(&sRngPending, 0, sizeof sRngPending);   /* the next `rngload` wants its own `rng` steps */
        sRngPending.rpj = sRngPending.rpk = -1;
        return;
    }
    memset(&s, 0, sizeof s);
    s.rpj = s.rpk = -1;
    f = fopen(path, "r");
    if (f == NULL) {
        die("rngload: cannot open %s", path);
    }
    while (fgets(line, sizeof line, f) != NULL) {
        rngParseLine(&s, line, path);
    }
    fclose(f);
    rngApply(&s, path, flip);
}

/* ---- the actions of a fight ---- */
#define BTL_CAMERA_STATE 0xf0u
#define BTL_ACTIONS_TAIL 0x14cu
#define BTL_ORDER_FLAGS 0x248u   /* 2: roll the order again before an enemy's turn, 4: before one of the party */
#define BTL_TURN 0x24cu
#define BTL_ORDER_NEXT 0x254u
#define BTL_ORDER_SIZE 12
#define ACTION_STANDBY 1
#define ACTION_READY 12
#define ACTION_END 31
#define ACTION_END_HOME 32
#define ACTION_STATE 0x0cu
#define ACTION_IDLE_WEAPON 0x24u   /* s32, counts down to an idle animation */
#define ACTION_UNIT 0x30u
#define ACTION_IDLE_MOVE 0x36u     /* u16, counts down to a side step */
#define ACTION_TARGETS 0x38u       /* BtlTarget: twelve actions, their number, the command, its skill and its item */
#define ACTION_TARGET_COUNT 0x6au
#define ACTION_COMMAND 0x6cu
#define ACTION_TARGET_UID 0xb8u    /* BtlTargetSelection.targetUid, the uid (+0) of another action */
#define ACTION_PREV 0x4a8u
#define MAX_ACTIONS 48
#define IDLE_NEVER 300u

enum { WHO_HERO = 1, WHO_ALLY = 2, WHO_FOE = 4 };
static const struct { const char *name; int mask; } kWho[] = {
    { "hero", WHO_HERO }, { "ally", WHO_ALLY }, { "foe", WHO_FOE }, { "other", WHO_ALLY | WHO_FOE }, { "any", WHO_HERO | WHO_ALLY | WHO_FOE },
};

static int parseActing(Cond *c, const char *v)
{
    const char *colon = strchr(v, ':');
    size_t i;

    for (i = 0; colon != NULL && i < sizeof kWho / sizeof kWho[0]; i++) {
        if (strlen(kWho[i].name) == (size_t)(colon - v) && strncmp(kWho[i].name, v, (size_t)(colon - v)) == 0) {
            c->kind = C_ACTING;
            c->a = kWho[i].mask;
            c->b = atoi(colon + 1);
            return 1;
        }
    }
    return 0;
}

static int fightCamera(void)
{
    const uint32_t battle = rd32(A_BTL);

    return battle != 0 ? rd16s(battle + BTL_CAMERA_STATE) : -1;
}

static int listActions(uint32_t *actions)
{
    const uint32_t battle = rd32(A_BTL);
    uint32_t action = battle != 0 ? rd32(battle + BTL_ACTIONS_TAIL) : 0;
    int n = 0;

    for (; action != 0 && n < MAX_ACTIONS; action = rd32(action + ACTION_PREV)) {
        actions[n++] = action;
    }
    return n;
}

static int whoActs(uint32_t action)
{
    const uint32_t unit = rd32(action + ACTION_UNIT);

    if (unit == 0) {
        return 0;
    }
    return rd8s(unit + 0xa2u) == 1 ? WHO_FOE : rd16s(unit + 0xa4u) == 1 ? WHO_HERO : WHO_ALLY;
}

static int isActing(unsigned who, int state)
{
    uint32_t actions[MAX_ACTIONS];
    const int n = listActions(actions);
    int i;

    for (i = 0; i < n; i++) {
        if (rd16s(actions[i] + ACTION_STATE) == state && ((unsigned)whoActs(actions[i]) & who) != 0) {
            return 1;
        }
    }
    return 0;
}

/* `rngkeep SEED`: at each flip the generators start again from a state that depends only on the turn and on what each unit is doing, never on a count of frames.
 * All rolls of a fight, half of its camera's choices and every particle share effMiscRand, and RpRandom moves on once a frame: a load that takes longer on
 * one machine would change every later roll. The idle movements of a fight count frames too, so they are held back. */
static uint32_t sRngKept;

static uint32_t mixWord(uint32_t hash, uint32_t word)
{
    hash = (hash ^ word) * 0x9e3779b1u;
    return hash ^ (hash >> 15);
}

static uint32_t fightKey(void)
{
    uint32_t actions[MAX_ACTIONS], key = mixWord(sRngKept, rd32(A_BTL) != 0 ? rd32(rd32(A_BTL) + BTL_TURN) + 1u : 0);
    const int n = listActions(actions);
    uint32_t doing = 0;
    int i;

    for (i = 0; i < n; i++) {
        const int state = rd16s(actions[i] + ACTION_STATE);

        if (state > ACTION_STANDBY && state < ACTION_END_HOME) {   /* how long the others walk home or die depends on frames */
            doing += mixWord((uint32_t)rd16s(rd32(actions[i] + ACTION_UNIT) + 0xa4u), (uint32_t)state);
        }
    }
    return mixWord(key, doing);
}

/* The first order of the turns is rolled while the units load, a different number of them in each frame. The game's own flag rolls it again after the first turn. */
static void rerollFirstOrder(void)
{
    const uint32_t battle = rd32(A_BTL), first = rd32(battle + BTL_ORDER_NEXT);

    if (battle != 0 && first != 0 && rd32(battle + BTL_TURN) == 1) {
        uint32_t line[BTL_ORDER_SIZE];
        int i, k;

        /* the new roll starts from the old order, which the load decided: the units behind the first stand by their uid */
        for (i = 0; i < BTL_ORDER_SIZE; i++) {
            line[i] = rd32(battle + BTL_ORDER_NEXT + 4u * (uint32_t)i);
            for (k = i; k > 1 && line[k] != 0 && rd32(line[k]) < rd32(line[k - 1]); k--) {
                const uint32_t later = line[k - 1];

                line[k - 1] = line[k];
                line[k] = later;
            }
        }
        for (i = 1; i < BTL_ORDER_SIZE && rd16s(first + ACTION_STATE) != ACTION_STANDBY; i++) {
            wr32(battle + BTL_ORDER_NEXT + 4u * (uint32_t)i, line[i]);
        }
        /* a turn can end and the next one start within a flip: while the first unit acts, the flag is for the one after it */
        const uint32_t next = rd16s(first + ACTION_STATE) == ACTION_STANDBY ? first : rd32(battle + BTL_ORDER_NEXT + 4u);
        const uint16_t reroll = next != 0 && whoActs(next) == WHO_FOE ? 2u : 4u;
        const uint16_t flags = (uint16_t)((rd16s(battle + BTL_ORDER_FLAGS) & ~6) | reroll);

        memcpy(P4_G2H(battle + BTL_ORDER_FLAGS), &flags, 2);
    }
}

static void keepRng(void)
{
    const uint32_t never = IDLE_NEVER;
    uint32_t actions[MAX_ACTIONS], word = fightKey();
    const int n = listActions(actions);
    RngSnap snap;
    int i;

    memset(&snap, 0, sizeof snap);
    for (i = 0; i < RP_WORDS; i++) {
        snap.rp[i] = word = mixWord(word, (uint32_t)i);
    }
    for (i = 0; i < 4; i++) {
        snap.eff[i] = word = mixWord(word, (uint32_t)i);
    }
    snap.rpj = 3;
    snap.prev = 1000;   /* no percent roll is near it */
    snap.have_rp = snap.have_eff = snap.have_prev = 1;
    rngStore(&snap);
    rerollFirstOrder();
    for (i = 0; i < n; i++) {
        wr32(actions[i] + ACTION_IDLE_WEAPON, never);
        memcpy(P4_G2H(actions[i] + ACTION_IDLE_MOVE), &never, 2);
    }
}

/* decimal numbers by hand: strtod / sscanf round by the thread's float mode (the EE mode is round-toward-zero on Windows) */
static float parseNum(const char **pp)
{
    const char *p = *pp;
    double v = 0.0, scale = 1.0;
    int neg = 0;

    if (*p == '-' || *p == '+') {
        neg = *p == '-';
        p++;
    }
    while (*p >= '0' && *p <= '9') {
        v = v * 10.0 + (*p++ - '0');
    }
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            scale /= 10.0;
            v += (*p++ - '0') * scale;
        }
    }
    *pp = p;
    return (float)(neg ? -v : v);
}

static int parseCond1(const char *tok, Cond *c, int line);

#define UNITS_ALL 0
#define UNITS_ALLIES (-1)   /* the party without the hero */

/* `foehp N`, `partybad MASK` and their like: the units they mean, a character's number or UNITS_*. */
static int unitsOf(char **tok, int nt, int line)
{
    if (nt < 3) {
        return UNITS_ALL;
    }
    if (strcmp(tok[2], "allies") != 0 && atoi(tok[2]) <= 0) {
        die("line %d: %s: '%s' is neither `allies` nor a character's number", line, tok[0], tok[2]);
    }
    return strcmp(tok[2], "allies") == 0 ? UNITS_ALLIES : atoi(tok[2]);
}

static int isCompanion(int id)
{
    return id >= 2 && id <= 10 && id != 6;
}

static int unitMeant(uint32_t unit, int units)
{
    const int id = rd16s(unit + 0xa4u);

    return units == UNITS_ALL || (units == UNITS_ALLIES ? id != 1 : id == units);
}

/* 1 when a parsed step has a `proc=`, `proc_end=` or `log=` condition: only then do the printf callers format a line for the ring (p4pc_input_script_wants_game_lines). */
static int sWantsGameLines;

static int parseCond(const char *tok, Cond *c, int line)
{
    int r;

    if (tok[0] == '!' && tok[1] != '\0') {   /* !COND: true while the condition is false (`wait !battle=target`) */
        parseCond1(tok + 1, c, line);
        c->inv = 1;
        r = 0;
    } else {
        r = parseCond1(tok, c, line);
    }
    if (c->kind == C_LOG) {
        sWantsGameLines = 1;
    }
    return r;
}

/* The game's calendar: days since April 5 (day 0), the year of the story 4/5/2009 .. 3/31/2010 (February 2010 has 28 days). `date=M/D` and the state log's date use it
 * (it stopped at July before: a late-game fixture printed `7/215`). */
static const int kCalMonthDays[12] = { 30, 31, 30, 31, 31, 30, 31, 30, 31, 31, 28, 31 };   /* April .. March */

static int calendar_day_of(int month, int dom)
{
    int idx = month >= 4 ? month - 4 : month + 8, day = dom - 5, i;

    for (i = 0; i < idx; i++) {
        day += kCalMonthDays[i];
    }
    return day;
}

static int is_calendar_day(int month, int dom)
{
    int idx = month >= 4 ? month - 4 : month + 8;

    return month >= 1 && month <= 12 && dom >= 1 && dom <= kCalMonthDays[idx] && !(month == 4 && dom < 5);
}

static void calendar_month_day(int day, int *month, int *dom)
{
    int idx = 0, left = day + 5;   /* 1-based day of April */

    while (idx < 11 && left > kCalMonthDays[idx]) {
        left -= kCalMonthDays[idx];
        idx++;
    }
    *month = idx < 9 ? idx + 4 : idx - 8;
    *dom = left;
}

static int parseCond1(const char *tok, Cond *c, int line)
{
    const char *v = strchr(tok, '=');
    size_t nl = v != NULL ? (size_t)(v - tok) : strlen(tok);
    unsigned major, minor;

    memset(c, 0, sizeof *c);
    if (strcmp(tok, "or") == 0) {   /* COND... or COND...: the groups are alternatives, the conditions of a group all hold */
        c->kind = C_OR;
        return 0;
    }
    if (strncmp(tok, "ctr", 3) == 0 && tok[3] >= '0' && tok[3] <= '7' && strncmp(tok + 4, ">=", 2) == 0) {   /* ctrK>=N: the counter K (`inc K`) has reached N */
        c->kind = C_CTR; c->b = tok[3] - '0'; c->a = atoi(tok + 6);
        return 0;
    }
    {   /* battle party numbers: herohp<N herosp<N (the protagonist, the first unit of the party list), allylow<N (a living ally with fewer HP), anydead (a party member is dead) */
        const char *lt = strchr(tok, '<');

        if (lt != NULL && strncmp(tok, "herohp", 6) == 0) {
            c->kind = C_HEROHP; c->a = atoi(lt + 1);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "herosp", 6) == 0) {
            c->kind = C_HEROSP; c->a = atoi(lt + 1);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "allylow", 7) == 0) {
            c->kind = C_ALLYLOW; c->a = atoi(lt + 1);
            return 0;
        }
        if (strncmp(tok, "herobad", 7) == 0) {   /* herobad[=MASK] (hex, default 0x1f: charm, distress, dizzy, fear, rage): the hero has one of those ailments (\"Too panicked to use a skill!\") */
            c->kind = C_HEROBAD;
            c->a = tok[7] == '=' ? (int)strtoul(tok + 8, NULL, 16) : 0x1f;
            return 0;
        }
        if (lt != NULL && (strncmp(tok, "fpc", 3) == 0 || strncmp(tok, "fspc", 4) == 0)) {   /* fpcID<N / fspcID<N: the HP / SP of the party member with this id (1 the protagonist, 2 Yukari, 5 Junpei) in the field is below N (a member who is not in the party: false) */
            const int sp = tok[1] == 's';

            c->kind = sp ? C_FSPC : C_FPC; c->b = atoi(tok + (sp ? 4 : 3)); c->a = atoi(lt + 1);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "fhp", 3) == 0) {   /* the party in the field (not in a battle): fhp<N a living member with fewer HP, fhero<N the protagonist, fsp<N the protagonist's SP, fdead a member is dead */
            c->kind = C_FHP; c->a = atoi(lt + 1);
            return 0;
        }
        if (lt == NULL && strncmp(tok, "efdown", 6) == 0 && tok[6] >= '0' && tok[6] <= '9') {   /* efdownID: in a battle, a living foe with this enemy id is knocked down (DatUnit.bad bit 0x100000: the third number of the state log's foe list reads 100000): a weakness hit puts it there and it loses its next action getting up */
            c->kind = C_EFDOWN; c->b = atoi(tok + 6);
            return 0;
        }
        if (lt == NULL && strncmp(tok, "atac", 4) == 0 && strchr(tok, '_') != NULL) {   /* atacID_N: in a battle, the party member with this character id has the AI tactic N (DatUnit.aiTactic: 1 Act Freely, 2 Knock Down, 3 Attack Fallen, 4 Full Assault, 5 Heal/Support, 6 Conserve SP, 7 Assign Target, 8 Same Target, 9 Stand By) */
            c->kind = C_ATAC; c->b = atoi(tok + 4); c->a = atoi(strchr(tok, '_') + 1);
            return 0;
        }
        if (lt == NULL && (strncmp(tok, "efweak", 6) == 0 || strncmp(tok, "efnull", 6) == 0) && strchr(tok, '_') != NULL) {   /* efweakID_E / efnullID_E: a living foe with this enemy id is weak to / nulls-repels-drains the element E (0 slash, 1 strike, 2 pierce, 3 fire, 4 ice, 5 elec, 6 wind: the affinity row of the unit's id2, datCalcGetUnitAffinity; Paradigm Shift of the Emperor and the Empress changes id2) */
            c->kind = C_EFAFF; c->b = atoi(tok + 6); c->a = (atoi(strchr(tok, '_') + 1) << 4) | (tok[2] == 'w' ? 1 : 2);   /* a: element << 4 | 1 weak, 2 null */
            return 0;
        }
        if (lt == NULL && strncmp(tok, "efoe", 4) == 0) {   /* efoeID: in a battle, a living foe with this enemy id is on the field (the `e` ids of the state log's L158 list: the Emperor 258, the Empress 257) */
            c->kind = C_EFOE; c->b = atoi(tok + 4);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "bpc", 3) == 0) {   /* bpcID<N: in a battle, the living party member with this character id (1 the protagonist, 5 Junpei, 7 Akihiko of the Emperor fight: the `c` ids of the state log) has fewer than N HP */
            c->kind = C_BPC; c->b = atoi(tok + 3); c->a = atoi(lt + 1);
            return 0;
        }
        if (lt != NULL && (strncmp(tok, "efhp", 4) == 0 || strncmp(tok, "efsp", 4) == 0)) {   /* efhpID<N / efspID<N: a living foe with this enemy id has fewer than N HP / SP */
            c->kind = tok[2] == 'h' ? C_EFHP : C_EFSP; c->b = atoi(tok + 4); c->a = atoi(lt + 1);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "bsp", 3) == 0) {   /* bspID<N: in a battle, the party member with this character id has fewer than N SP */
            c->kind = C_BSP; c->b = atoi(tok + 3); c->a = atoi(lt + 1);
            return 0;
        }
        if (lt == NULL && strncmp(tok, "bdead", 5) == 0 && tok[5] >= '0' && tok[5] <= '9') {   /* bdeadID: in a battle, the party member with this character id is dead */
            c->kind = C_BDEAD; c->b = atoi(tok + 5);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "flv", 3) == 0) {   /* flv<N: the protagonist's level (DatUnit.level of gGlobalWork.heroUnit, +6) is below N (field and battle) */
            c->kind = C_FLV; c->a = atoi(lt + 1);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "fhero", 5) == 0) {
            c->kind = C_FHERO; c->a = atoi(lt + 1);
            return 0;
        }
        if (lt != NULL && strncmp(tok, "fsp", 3) == 0) {
            c->kind = C_FSP; c->a = atoi(lt + 1);
            return 0;
        }
        if (strcmp(tok, "fdead") == 0) {
            c->kind = C_FDEAD;
            return 0;
        }
        if (lt != NULL && strncmp(tok, "enemy", 5) == 0 && lt == tok + 5) {   /* enemy<N: a living Shadow whose encounter group has fewer than N members (`enemy<3`: one or two) */
            c->kind = C_ENEMYG; c->a = atoi(lt + 1);
            return 0;
        }
        if (strncmp(tok, "enemy>", 6) == 0) {   /* enemy>N: a living Shadow whose encounter group has more than N members (`enemy>2`: a fight of three or more) */
            c->kind = C_ENEMYBIG; c->a = atoi(tok + 6);
            return 0;
        }
        if (strcmp(tok, "enemy") == 0) {   /* a living Shadow on the field (gFldUnitsEc): `teleport enemy` has a target */
            c->kind = C_ENEMY;
            return 0;
        }
        if (strcmp(tok, "anydead") == 0) {
            c->kind = C_ANYDEAD;
            return 0;
        }
    }
#define IS(name) (nl == strlen(name) && strncmp(tok, name, nl) == 0)
    if (v != NULL) {
        v++;
    }
    if (IS("field") && v != NULL && sscanf(v, "f%u_%u", &major, &minor) == 2) {
        c->kind = C_FIELD; c->a = (int)major; c->b = (int)minor;
    } else if (IS("control")) {
        c->kind = C_CONTROL;
    } else if (IS("nocontrol")) {
        c->kind = C_NOCONTROL;
    } else if (IS("msg_open") || IS("msg")) {
        c->kind = C_MSG;
    } else if (IS("msg_closed")) {
        c->kind = C_NOMSG;
    } else if (IS("prompt")) {
        c->kind = C_PROMPT;
    } else if (IS("msg_ready")) {
        c->kind = C_MSGREADY;
    } else if (IS("choice_ready")) {
        c->kind = C_CHOICEREADY;
    } else if (IS("title") && v != NULL) {
        c->kind = C_TITLE; c->a = atoi(v);
    } else if (IS("title_ready")) {
        c->kind = C_TITLEREADY;
    } else if (IS("title_cursor") && v != NULL) {
        c->kind = C_TITLECUR; c->a = atoi(v);
    } else if (IS("word") && v != NULL) {
        const char *p = v;
        char *e;

        c->kind = C_WORD;
        c->chain[c->nchain++] = (uint32_t)strtoul(p, &e, 0);
        while (*e == '>' && c->nchain < 4) {
            p = e + 1;
            c->chain[c->nchain++] = (uint32_t)strtoul(p, &e, 0);
        }
        if (*e != ':') {
            c->kind = 0;
        } else {
            e++;
            if (*e == '!') {
                c->neg = 1;
                e++;
            }
            c->a = (int)strtoul(e, NULL, 0);
        }
    } else if (IS("choice")) {
        c->kind = C_CHOICE;
    } else if (IS("nochoice")) {
        c->kind = C_NOCHOICE;
    } else if (IS("choice_cursor") && v != NULL) {
        c->kind = C_CCURSOR; c->a = atoi(v);
    } else if (IS("proc") && v != NULL) {
        c->kind = C_LOG; snprintf(c->text, sizeof c->text, "procedure start <%s>", v);
    } else if (IS("proc_end") && v != NULL) {
        c->kind = C_LOG; snprintf(c->text, sizeof c->text, "end <%s>", v);
    } else if (IS("log") && v != NULL) {
        c->kind = C_LOG; snprintf(c->text, sizeof c->text, "%s", v);
    } else if (IS("task") && v != NULL) {
        c->kind = C_TASK; snprintf(c->text, sizeof c->text, "%s", v);
    } else if (IS("notask") && v != NULL) {
        c->kind = C_NOTASK; snprintf(c->text, sizeof c->text, "%s", v);
    } else if (IS("menu") && v != NULL && strcmp(v, "townmap") == 0) {
        c->kind = C_TOWNMAP;
    } else if (IS("cursor") && v != NULL) {
        c->kind = C_CURSOR; c->a = atoi(v);
    } else if (IS("slot") && v != NULL) {
        c->kind = C_SLOT; c->a = atoi(v);
    } else if (IS("battle")) {
        if (v == NULL) {
            c->kind = C_BATTLE;
        } else if (strcmp(v, "command") == 0) {
            c->kind = C_BCMD;
        } else if (strcmp(v, "target") == 0) {
            c->kind = C_BTARGET;
        } else if (strcmp(v, "allout") == 0) {
            c->kind = C_BALLOUT;                                  /* the All-Out Attack prompt: an action in state 28 ROUNDUP_MES */
        } else {
            c->kind = 0;
        }
    } else if (IS("ui_ready")) {   /* the battle UI takes a press now: the wheel (no tear-down of a list pending), a list, the target cursor */
        c->kind = C_UIREADY; c->a = 1;
    } else if (IS("acting") && v != NULL && parseActing(c, v)) {
        ;
    } else if (IS("btlcam") && v != NULL) {   /* the battle camera's state (BtlCameraState) */
        c->kind = C_BTLCAM; c->a = atoi(v);
    } else if (IS("cut")) {   /* the battle camera has taken another state since the step began */
        c->kind = C_CUT;
    } else if (IS("wheel_ready")) {
        c->kind = C_UIREADY; c->a = 0;
    } else if (IS("wheel") && v != NULL) {   /* the command wheel's cursor (wheelIndex): 0 Attack, 1 Skill, 2 Item, 3 Tactics, 4 Persona, 5 Escape, 6 Wait */
        c->kind = C_WHEEL; c->a = atoi(v);
    } else if (IS("bstate") && v != NULL) {   /* the battle command menu's state: 0 the wheel, 1 the skill list, 2 the item list, 3 the persona list, 4 the tactics list */
        c->kind = C_BSTATE; c->a = atoi(v);
    } else if (IS("bsub") && v != NULL) {
        c->kind = C_BSUB; c->a = atoi(v);
    } else if (IS("skill") && v != NULL) {    /* the skill list's cursor is on the skill with this id */
        c->kind = C_SKILLID; c->a = atoi(v);
    } else if (IS("skillcur") && v != NULL) {
        c->kind = C_SKILLCUR; c->a = atoi(v);
    } else if (IS("itemid") && v != NULL) {
        c->kind = C_ITEMID; c->a = atoi(v);
    } else if (IS("personaid") && v != NULL) {
        c->kind = C_PERSONAID; c->a = atoi(v);
    } else if (IS("turn") && v != NULL) {     /* the unit whose action takes the command (COMMAND) or the target (TARGET) has this character id */
        c->kind = C_TURN; c->a = atoi(v);
    } else if (IS("tacticcur") && v != NULL) {   /* the Tactics list (state 4) has its cursor on row N */
        c->kind = C_TACCUR; c->a = atoi(v);
    } else if (IS("target") && v != NULL) {   /* the target cursor is on the unit with this character id (enemy id for a foe); target=0: the cursor is up, wherever it is */
        c->kind = C_TARGET; c->a = atoi(v);
    } else if (IS("tstrong")) {   /* the target cursor is on a foe with the highest HP of the foes still standing (the dangerous one first, whatever the fight) */
        c->kind = C_TSTRONG;
    } else if (IS("tweak")) {   /* the target cursor is on a foe with the lowest HP of the foes still standing (the quickest kill: one attacker fewer) */
        c->kind = C_TWEAK;
    } else if (IS("tcount") && v != NULL) {   /* the target cursor reaches N units */
        c->kind = C_TCOUNT; c->a = atoi(v);
    } else if (IS("skillok")) {   /* the skill list's cursor is on a skill the hero can pay for (BcmRow.flags bit 0 clear): a Cross on a greyed one does nothing */
        c->kind = C_SKILLOK;
    } else if (IS("equipped") && v != NULL) {   /* the protagonist's equipped Persona has this id (Orpheus 1, Pixie 46) */
        c->kind = C_EQUIPPED; c->a = atoi(v);
    } else if (IS("have") && v != NULL) {     /* have=ID[:N]: the bag holds at least N (default 1) of the item ID (4000 + the consumable's number: Medicine 4001, Snuff Soul 4004, Revival Bead 4009) */
        c->kind = C_HAVE; c->a = atoi(v); c->b = strchr(v, ':') != NULL ? atoi(strchr(v, ':') + 1) : 1;
    } else if (IS("slrank") && v != NULL && strchr(v, ':') != NULL) {   /* slrank=L:N: the rank of social link L (socialLinkStat[L], 0 = not open) is N; slrank=L:>N: above N */
        const char *q = strchr(v, ':') + 1;

        c->kind = C_SLRANK; c->a = atoi(v);
        if (*q == '>') {
            c->neg = 1;
            q++;
        }
        c->b = atoi(q);
    } else if ((IS("tw") || IS("tw16") || IS("tw8")) && v != NULL) {   /* tw=TASK:OFF[>OFF..]:VAL (tw16, tw8: a halfword, a byte): the work of the running task named TASK (task + 0x3c) holds VAL at OFF; each `>` follows the pointer there and adds the next offset (up to four); `:!VAL` not equal; false while the task or a pointer is missing. The menus keep their cursors there (the camp root: H_CampRootDraw +0x10; the memory card list's cursor node: mcProc +0x39c>0xc>0) */
        char tmp[96];
        char *c2, *c1, *q;

        snprintf(tmp, sizeof tmp, "%s", v);
        c2 = strrchr(tmp, ':');
        c1 = NULL;
        if (c2 != NULL) {
            *c2++ = '\0';
            c1 = strrchr(tmp, ':');
        }
        if (c2 == NULL || c1 == NULL) {
            c->kind = 0;
        } else {
            *c1++ = '\0';
            c->kind = C_TW;
            snprintf(c->text, sizeof c->text, "%s", tmp);
            c->b = IS("tw") ? 4 : IS("tw16") ? 2 : 1;
            for (q = c1; c->nchain < 4; ) {
                char *e;

                c->chain[c->nchain++] = (uint32_t)strtoul(q, &e, 0);
                if (*e != '>') {
                    break;
                }
                q = e + 1;
            }
            if (*c2 == '!') {
                c->neg = 1;
                c2++;
            }
            c->a = (int)strtol(c2, NULL, 0);
        }
    } else if (IS("slactive") && v != NULL) {   /* slactive=L: the active social link (the block's activeSocialLink: the link whose event runs) is L */
        c->kind = C_SLACTIVE; c->a = atoi(v);
    } else if (IS("nobattle")) {
        c->kind = C_NOBATTLE;
    } else if (IS("flag") && v != NULL) {
        c->kind = C_FLAG; c->a = atoi(v); c->b = 1;
        if (strchr(v, ':') != NULL) {
            c->b = atoi(strchr(v, ':') + 1);
        }
    } else if (IS("noflag") && v != NULL) {
        c->kind = C_FLAG; c->a = atoi(v); c->b = 0;
    } else if (IS("date") && v != NULL && strchr(v, '/') != NULL) {
        /* date=M/D (April 5 is day 0; the game's year runs 4/5/2009 to 3/31/2010, February has 28 days) */
        const int m = atoi(v), d = atoi(strchr(v, '/') + 1);

        c->kind = C_DATE;
        c->a = is_calendar_day(m, d) ? calendar_day_of(m, d) : -1000;
    } else if (IS("day") && v != NULL) {
        c->kind = C_DATE; c->a = atoi(v);     /* days since April 5 */
    } else if (IS("time") && v != NULL) {
        c->kind = C_TIME; c->a = atoi(v);     /* datGetTime(): 5 after school, 6 evening, 7 late night, 8 dark hour */
    } else if (IS("hit") && v != NULL) {
        c->kind = C_HIT; c->a = (int)strtoul(v, NULL, 16);       /* the scene has the hit box with this id (hex: 3400, the Access Point is 3401) */
    } else if (IS("nohit") && v != NULL) {
        c->kind = C_NOHIT; c->a = (int)strtoul(v, NULL, 16);
    } else if (IS("access")) {
        c->kind = C_ACCESS;                                       /* this Tartarus floor has its Access Point (gFldDungeonTeleport.state 1) */
    } else if (IS("floor") && v != NULL) {
        c->kind = C_FLOOR; c->a = atoi(v);                        /* K_FldDungeon_GetCurrentFloor() */
    } else if (IS("flip") && v != NULL) {
        c->kind = C_FLIP; c->a = atoi(v);
    } else if (IS("ms") && v != NULL) {
        c->kind = C_MS; c->a = atoi(v);                           /* host time since the step began: `hold l1 until ms=2000` turns for the same time at any frame rate */
    } else if (IS("event") && v != NULL) {
        c->kind = C_EVENT; c->a = atoi(v);
    } else if (IS("movie_frame") && v != NULL) {
        c->kind = C_MOVIEFRAME; c->a = atoi(v);
    } else if (IS("movie_over")) {
        c->kind = C_MOVIEOVER;
    } else if (IS("event_over")) {
        c->kind = C_EVENTOVER;
    } else if (IS("script_over") && v != NULL) {
        c->kind = C_SCRIPTOVER; c->a = atoi(v);
    } else if (IS("script_stops") && v != NULL) {
        c->kind = C_SCRIPTSTOPS; c->a = atoi(v);
    } else if (IS("script_waits")) {
        c->kind = C_SCRIPTWAITS;
    } else if (IS("event_frame") && v != NULL) {
        c->kind = C_EVENTFRAME; c->a = atoi(v);
    } else if (IS("near") && v != NULL) {
        const char *p = v;

        c->x = parseNum(&p);
        if (*p == ',') {
            p++;
            c->z = parseNum(&p);
        }
        if (*p == ',') {
            p++;
            c->r = parseNum(&p);
            c->kind = C_NEAR;
        }
    }
#undef IS
    if (c->kind == 0) {
        die("line %d: bad condition '%s'", line, tok);
    }
    return 0;
}

/* a line into whitespace-separated tokens; "double quotes" keep a token together (log=" a b") */
static int tokenize(char *line, char **tok, int max)
{
    int n = 0;
    char *p = line;

    while (*p != '\0' && n < max) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            p++;
        }
        if (*p == '\0' || (*p == '#')) {
            break;
        }
        tok[n++] = p;
        {
            char *w = p;
            int quoted = 0;

            while (*p != '\0' && (quoted || (*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n'))) {
                if (*p == '"') {
                    quoted = !quoted;
                } else {
                    *w++ = *p;
                }
                p++;
            }
            if (*p != '\0') {
                p++;
            }
            *w = '\0';
        }
    }
    return n;
}

/* event [E]338_3 [sub=N] [link=L] [date=M/D] [time=N]
 * area [f]007_002 [at=N] [date=M/D] [time=N]
 * floor N [at=N] [date=M/D] [time=N] */
/* `sound`: what it starts, its numbers in n1 to n3 and its file in text */
enum { SOUND_BGM, SOUND_AMBIENCE, SOUND_FILE, SOUND_ARCHIVE, SOUND_VOICE, SOUND_BANK, SOUND_CUE, SOUND_PACK, SOUND_LINE, SOUND_STOP };
#define SOUND_PARTITION 2u           /* HSND_AFS_PARTITION_EVENT_FIELD */
#define SOUND_CHANNEL_VOICE 2u       /* HsndChannelIndex */
#define SOUND_CHANNEL_EVENT 3u
#define SOUND_CHANNEL_BATTLE 4u
#define SOUND_BANK_SLOT 2u           /* HSND_BANK_DYNAMIC */
#define SOUND_CUE_SLOT 4u
#define FILE_STATE 0xcu              /* HCdvd.request: readState, fileMemory, fileSize */
#define FILE_LOADED 4u
#define FILE_MEMORY 0x110u
#define FILE_SIZE 0x118u
#define PACK_HEADER 0x100u           /* before each file of a pack: its name, and its size in the last word */

static void parseSound(Step *st, char **tok, int nt, int line)
{
    static const struct { const char *name; int words; } kinds[] = { { "bgm", 1 }, { "ambience", 1 }, { "file", 1 }, { "archive", 2 }, { "voice", 1 }, { "bank", 1 },
                                                                     { "cue", 3 }, { "pack", 1 }, { "line", 1 }, { "stop", 1 } };
    const int count = (int)(sizeof kinds / sizeof kinds[0]);
    int kind = 0;

    while (kind < count && (nt < 2 || strcmp(tok[1], kinds[kind].name) != 0)) {
        kind++;
    }
    if (kind == count || nt != 2 + kinds[kind].words) {
        die("line %d: sound wants bgm N, ambience FILE, file FILE, archive MAJOR MINOR, voice N, bank FILE, cue BANK SET SEQUENCE, pack FILE, line N or stop CHANNEL", line);
    }
    st->sound = kind;
    st->n1 = atoi(tok[2]);
    st->n2 = nt > 3 ? atoi(tok[3]) : 0;
    st->n3 = nt > 4 ? atoi(tok[4]) : 0;
    snprintf(st->text, sizeof st->text, "%s", tok[2]);
}

static void parseScene(Step *st, char **tok, int nt, int line)
{
    SceneRequest *r = &st->scene;
    const int event = tok[0][0] == 'e', floor = tok[0][0] == 'f';
    char after;
    int i;

    memset(r, 0, sizeof *r);
    r->seq = event ? SEQ_EVENT : floor ? SEQ_DUNGEON : SEQ_FIELD;
    r->sub = event || floor ? 0 : 0xff;
    r->link = 0xff;
    r->day = r->time = -1;
    if (floor) {
        if (nt < 2 || sscanf(tok[1], "%d%c", &r->major, &after) != 1 || r->major <= 0) {
            die("line %d: floor wants the number of a floor", line);
        }
    } else if (nt < 2 || sscanf(tok[1] + (tok[1][0] == (event ? 'E' : 'f')), "%d_%d%c", &r->major, &r->minor, &after) != 2 || r->major <= 0 || r->minor < 0) {
        die("line %d: %s", line, event ? "event wants a number such as E338_003" : "area wants a number such as f007_002");
    }
    for (i = 2; i < nt; i++) {
        const char *v = strchr(tok[i], '=');
        int month, day;

        v = v != NULL ? v + 1 : "";
        if (event && strncmp(tok[i], "sub=", 4) == 0) {
            r->sub = atoi(v);
        } else if (event && strncmp(tok[i], "link=", 5) == 0) {
            r->link = atoi(v);
        } else if (!event && strncmp(tok[i], "at=", 3) == 0) {
            r->sub = atoi(v);
        } else if (!event && !floor && strcmp(tok[i], "silent") == 0) {
            r->silent = 1;
        } else if (strncmp(tok[i], "date=", 5) == 0 && sscanf(v, "%d/%d", &month, &day) == 2 && is_calendar_day(month, day)) {
            r->day = calendar_day_of(month, day);
        } else if (strncmp(tok[i], "time=", 5) == 0 && v[0] >= '0' && v[0] <= '8' && v[1] == '\0') {
            r->time = v[0] - '0';
        } else if (strncmp(tok[i], "timeout=", 8) == 0) {
            st->timeout = atoi(v);
        } else {
            die("line %d: bad %s argument '%s'", line, tok[0], tok[i]);
        }
    }
}

static void parseScript(const char *text)
{
    char *copy = strdup(text), *save = copy;
    int line = 0, lines = 1;

    /* A step is one line: a table for MAX_STEPS (about 40 MB) would weigh on the Vita's heap in every scripted run. */
    for (const char *c = text; *c != '\0'; c++) {
        lines += *c == '\n';
    }
    sSteps = (Step *)calloc(lines < MAX_STEPS ? (size_t)lines : MAX_STEPS, sizeof(Step));
    while (save != NULL && *save != '\0') {
        char *nl = strchr(save, '\n'), *tok[40];
        int nt, i;
        Step *st;

        line++;
        if (nl != NULL) {
            *nl = '\0';
        }
        {
            char *cur = save;

            save = nl != NULL ? nl + 1 : NULL;
            nt = tokenize(cur, tok, 40);
        }
        if (nt == 0) {
            continue;
        }
        if (sNSteps >= MAX_STEPS) {
            die("more than %d steps", MAX_STEPS);
        }
        st = &sSteps[sNSteps];
        st->line = line;
        st->elsepc = -1;
        for (i = 1; i < nt; i++) {   /* `else=LABEL` (timeout target) of the steps that wait: taken out of the token list */
            if (strncmp(tok[i], "else=", 5) == 0) {
                snprintf(st->elsename, sizeof st->elsename, "%s", tok[i] + 5);
                memmove(&tok[i], &tok[i + 1], (size_t)(nt - i - 1) * sizeof tok[0]);
                nt--;
                i--;
            }
        }
        st->timeout = 6000;
        st->stable = 2;
        snprintf(st->text, sizeof st->text, "%s", tok[0]);
        for (i = 1; i < nt; i++) {
            size_t k = strlen(st->text);

            snprintf(st->text + k, sizeof st->text - k, " %s", tok[i]);
        }
        if (strcmp(tok[0], "wait") == 0 || strcmp(tok[0], "assert") == 0) {
            st->kind = tok[0][0] == 'w' ? S_WAIT : S_ASSERT;
            for (i = 1; i < nt; i++) {
                if (strncmp(tok[i], "timeout=", 8) == 0) {
                    st->timeout = atoi(tok[i] + 8);
                } else if (strncmp(tok[i], "stable=", 7) == 0) {
                    st->stable = atoi(tok[i] + 7);
                } else if (st->ncond < MAX_CONDS) {
                    parseCond(tok[i], &st->cond[st->ncond++], line);
                } else {
                    die("line %d: more than %d conditions", line, MAX_CONDS);
                }
            }
            if (st->ncond == 0) {
                die("line %d: %s without a condition", line, tok[0]);
            }
        } else if (strcmp(tok[0], "press") == 0) {
            st->kind = S_PRESS;
            st->n1 = 3;
            st->n2 = 2;
            if (nt < 2 || (st->button = buttonBit(tok[1])) == 0) {
                die("line %d: press wants a button", line);
            }
            for (i = 2; i < nt; i++) {
                if (strncmp(tok[i], "hold=", 5) == 0) {
                    st->n1 = atoi(tok[i] + 5);
                } else if (strncmp(tok[i], "gap=", 4) == 0) {
                    st->n2 = atoi(tok[i] + 4);
                } else {
                    die("line %d: bad press argument '%s'", line, tok[i]);
                }
            }
        } else if (strcmp(tok[0], "hold") == 0) {
            if (nt < 3 || (st->button = buttonBit(tok[1])) == 0) {
                die("line %d: hold wants a button and a count or `until`", line);
            }
            if (strcmp(tok[2], "until") == 0) {
                st->kind = S_HOLDUNTIL;
                for (i = 3; i < nt; i++) {
                    if (strncmp(tok[i], "timeout=", 8) == 0) {
                        st->timeout = atoi(tok[i] + 8);
                    } else if (st->ncond < MAX_CONDS) {
                        parseCond(tok[i], &st->cond[st->ncond++], line);
                    }
                }
                if (st->ncond == 0) {
                    die("line %d: hold until without a condition", line);
                }
            } else {
                st->kind = S_HOLD;
                st->n1 = atoi(tok[2]);
            }
        } else if (strcmp(tok[0], "spam") == 0) {
            int seen = 0;

            st->kind = S_SPAM;
            st->n1 = 3;
            st->n2 = 40;
            if (nt < 2 || (st->button = buttonBit(tok[1])) == 0) {
                die("line %d: spam wants a button", line);
            }
            for (i = 2; i < nt; i++) {
                if (strncmp(tok[i], "every=", 6) == 0) {
                    st->n2 = atoi(tok[i] + 6);
                } else if (strncmp(tok[i], "hold=", 5) == 0) {
                    st->n1 = atoi(tok[i] + 5);
                } else if (strcmp(tok[i], "until") == 0) {
                    seen = 1;
                } else if (strncmp(tok[i], "timeout=", 8) == 0) {
                    st->timeout = atoi(tok[i] + 8);
                } else if (strncmp(tok[i], "stable=", 7) == 0) {
                    st->stable = atoi(tok[i] + 7);
                } else if (seen && st->ncond < MAX_CONDS) {
                    parseCond(tok[i], &st->cond[st->ncond++], line);
                } else {
                    die("line %d: bad spam argument '%s'", line, tok[i]);
                }
            }
            if (st->ncond == 0 || st->n2 <= 0 || st->n1 <= 0) {
                die("line %d: spam wants `until COND`, every >= 1, hold >= 1", line);
            }
        } else if (strcmp(tok[0], "nav") == 0) {
            /* nav BTN until COND... [every=N] [hold=N]: the battle menu's cursor walk: presses BTN (hold flips) only while the UI takes a press (ui_ready for 3 flips in a row) and the COND is false, and
             * not again before the cursor (the menu's signature) has moved or 90 flips have passed (a lost press), at least `every` flips apart; done when the COND holds (stable flips) */
            int seen = 0;

            st->kind = S_NAV;
            st->n1 = 3;
            st->n2 = 10;
            if (nt < 2 || (st->button = buttonBit(tok[1])) == 0) {
                die("line %d: nav wants a button", line);
            }
            for (i = 2; i < nt; i++) {
                if (strncmp(tok[i], "every=", 6) == 0) {
                    st->n2 = atoi(tok[i] + 6);
                } else if (strncmp(tok[i], "hold=", 5) == 0) {
                    st->n1 = atoi(tok[i] + 5);
                } else if (strcmp(tok[i], "until") == 0) {
                    seen = 1;
                } else if (strncmp(tok[i], "timeout=", 8) == 0) {
                    st->timeout = atoi(tok[i] + 8);
                } else if (strncmp(tok[i], "stable=", 7) == 0) {
                    st->stable = atoi(tok[i] + 7);
                } else if (seen && st->ncond < MAX_CONDS) {
                    parseCond(tok[i], &st->cond[st->ncond++], line);
                } else {
                    die("line %d: bad nav argument '%s'", line, tok[i]);
                }
            }
            if (st->ncond == 0 || st->n1 <= 0) {
                die("line %d: nav wants `until COND`", line);
            }
        } else if (strcmp(tok[0], "talk") == 0) {
            int seen = 0;

            st->kind = S_TALK;
            st->n1 = 3;
            st->n2 = 90;
            for (i = 1; i < nt; i++) {
                if (strncmp(tok[i], "idle=", 5) == 0) {
                    st->n2 = atoi(tok[i] + 5);
                } else if (strncmp(tok[i], "hold=", 5) == 0 && buttonBit(tok[i] + 5) != 0) {
                    st->n3 = (st->n3 & 0x10000) | buttonBit(tok[i] + 5);     /* talk hold=up until ...: walks that way, Cross at the prompt of a hit box too */
                } else if (strcmp(tok[i], "until") == 0) {
                    seen = 1;
                } else if (strncmp(tok[i], "pick=", 5) == 0) {
                    st->pick = 1 + atoi(tok[i] + 5);
                } else if (strcmp(tok[i], "nomenu") == 0) {
                    st->n3 |= 0x10000;                  /* talk nomenu until ...: no press while the battle menu takes input (the wheel, a list, the target cursor: the policy's own presses) */
                } else if (strncmp(tok[i], "timeout=", 8) == 0) {
                    st->timeout = atoi(tok[i] + 8);
                } else if (strncmp(tok[i], "stable=", 7) == 0) {
                    st->stable = atoi(tok[i] + 7);
                } else if (seen && st->ncond < MAX_CONDS) {
                    parseCond(tok[i], &st->cond[st->ncond++], line);
                } else {
                    die("line %d: bad talk argument '%s'", line, tok[i]);
                }
            }
            if (st->ncond == 0 || st->n2 <= 0) {
                die("line %d: talk wants `until COND`", line);
            }
            st->button = P4PC_PAD_CROSS;
        } else if (strcmp(tok[0], "inc") == 0 || strcmp(tok[0], "zero") == 0) {   /* inc K: counter K (0..7) += 1; zero K: counter K = 0; `ctrK>=N` is the condition (an attempt counter of a retry loop, a fight's cast number) */
            st->kind = S_INC;
            st->n2 = tok[0][0] == 'z';
            st->n1 = nt > 1 ? atoi(tok[1]) : 0;
            if (st->n1 < 0 || st->n1 >= N_CTR) {
                die("line %d: inc wants a counter 0..%d", line, N_CTR - 1);
            }
        } else if (strcmp(tok[0], "sleep") == 0) {
            st->kind = S_SLEEP;
            st->n1 = nt > 1 ? atoi(tok[1]) : 1;
        } else if (strcmp(tok[0], "teleport") == 0) {
            st->kind = S_TELEPORT;
            st->button = P4PC_PAD_UP;
            st->n1 = 4;
            if (nt >= 2 && strcmp(tok[1], "ap") == 0) {
                /* teleport ap: onto the floor's Access Point (gFldDungeonTeleport: state 1 = placed, the marker's position at +4 + 0x100: a Tartarus floor's Access Point is a scene marker,
                 * not a hit box of the floor's table) */
                st->hitid = -1;
                i = 2;
            } else if (nt >= 3 && strcmp(tok[1], "hit") == 0) {
                /* teleport hit ID: onto the middle of the scene's hit box ID (hex), e.g. the stairs 3400 or the Access Point 3401 of a Tartarus floor */
                st->hitid = (int)strtoul(tok[2], NULL, 16);
                i = 3;
            } else if (nt >= 2 && strcmp(tok[1], "enemy") == 0) {
                /* teleport enemy [N]: onto the nearest living enemy of the field (gFldUnitsEc), or onto enemy N: contact starts the fight */
                st->n2 = 1;
                i = 2;
                if (nt > 2 && (tok[2][0] >= '0' && tok[2][0] <= '9')) {
                    st->n2 = atoi(tok[2]) + 2;
                    i = 3;
                }
            } else {
                if (nt < 4) {
                    die("line %d: teleport X Y Z [nudge=BTN] [post=N] [press=BTN] | teleport enemy [N] ...", line);
                }
                for (i = 0; i < 3; i++) {
                    const char *p = tok[i + 1];

                    st->f[i] = parseNum(&p);
                }
                i = 4;
            }
            for (; i < nt; i++) {
                if (strncmp(tok[i], "nudge=", 6) == 0 && buttonBit(tok[i] + 6) != 0) {
                    st->button = buttonBit(tok[i] + 6);
                } else if (strncmp(tok[i], "post=", 5) == 0) {
                    st->n1 = atoi(tok[i] + 5);
                } else if (strncmp(tok[i], "press=", 6) == 0 && buttonBit(tok[i] + 6) != 0) {
                    st->n3 = buttonBit(tok[i] + 6);   /* also held for the post flips: a prompt that exists only while he is still walking */
                } else if (strncmp(tok[i], "timeout=", 8) == 0) {
                    st->timeout = atoi(tok[i] + 8);
                } else if (strncmp(tok[i], "maxgroup=", 9) == 0) {
                    st->maxgrp = atoi(tok[i] + 9);   /* teleport enemy: the nearest Shadow whose encounter group has at most N members */
                } else if (strncmp(tok[i], "mingroup=", 9) == 0) {
                    st->mingrp = atoi(tok[i] + 9);   /* teleport enemy: the nearest Shadow whose encounter group has at least N members */
                } else if (strncmp(tok[i], "off=", 4) == 0) {
                    const char *p = tok[i] + 4;

                    st->f[0] = parseNum(&p);    /* teleport enemy: this far from it (x, z) */
                    if (*p == ',') {
                        p++;
                        st->f[2] = parseNum(&p);
                    }
                } else {
                    die("line %d: bad teleport argument '%s'", line, tok[i]);
                }
            }
            if (st->timeout == 6000) {
                st->timeout = 600;
            }
        } else if (strcmp(tok[0], "foehp") == 0 || strcmp(tok[0], "partyhp") == 0) {
            /* foehp N: DEBUG ONLY (like teleport): every foe of the running battle gets N hit points (the foes' list at gBtl+0x158, DatUnit +8 low half), so a fight the
             * route's party cannot win yet ends and the scenes after it can be looked at; a route that uses it says so and its fixture is not a played one.
             * partyhp N: the same for the living party (gBtl+0x150). The game cuts an HP above the unit's maximum down to it at the next hit, so N above the maximum,
             * given again before every hit, keeps a fight going for as long as a measurement needs */
            st->kind = S_FOEHP;
            st->n1 = nt > 1 ? atoi(tok[1]) : 1;
            st->n2 = tok[0][0] == 'p' ? 0x150 : 0x158;
            st->n3 = nt > 2 && strcmp(tok[2], "keep") == 0;   /* N keep: again at each flip, until the next foehp or partyhp, or the end of the fight */
            st->units = st->n3 ? UNITS_ALL : unitsOf(tok, nt, line);
        } else if (strcmp(tok[0], "foebad") == 0 || strcmp(tok[0], "partybad") == 0) {
            st->kind = S_AILMENT;
            st->n1 = nt >= 2 ? (int)strtoul(tok[1], NULL, 16) : -1;
            st->n2 = tok[0][0] == 'p' ? 0x150 : 0x158;
            st->units = unitsOf(tok, nt, line);
            if (st->n1 < 0 || st->n1 > 0x7ff) {
                die("line %d: %s wants a mask of ailments below 800 (hexadecimal)", line, tok[0]);
            }
        } else if (strcmp(tok[0], "poke") == 0) {
            st->kind = S_POKE;
            if (nt != 3) {
                die("line %d: poke wants an address and a value", line);
            }
            st->n1 = (int)strtoul(tok[1], NULL, 16);
            st->n3 = strchr(tok[1], '>') != NULL ? (int)strtoul(strchr(tok[1], '>') + 1, NULL, 16) : -1;
            st->n2 = atoi(tok[2]);
        } else if (strcmp(tok[0], "partymember") == 0) {
            st->kind = S_PARTYMEMBER;
            st->n1 = nt > 1 ? atoi(tok[1]) : -1;
            st->n2 = nt > 2 ? atoi(tok[2]) : -1;
            if (st->n1 < 0 || st->n1 > 2 || st->n2 < 0 || st->n2 == 1 || st->n2 >= PARTY_IDS) {
                die("line %d: partymember wants a place (0 to 2) and the number of a companion", line);
            }
        } else if (strcmp(tok[0], "partyskill") == 0) {
            st->kind = S_PARTYSKILL;
            st->n1 = nt > 1 ? (int)strtoul(tok[1], NULL, 0) : 0;
            st->n2 = nt > 2 ? atoi(tok[2]) : 0;
            if (st->n1 <= 0 || st->n1 > 0xffff || st->n2 < 0 || st->n2 >= PARTY_IDS) {
                die("line %d: partyskill wants the number of a skill, and that of a party member or nothing", line);
            }
        } else if (strcmp(tok[0], "tactic") == 0) {
            st->kind = S_TACTIC;
            st->n1 = nt == 2 ? atoi(tok[1]) : 0;
            if (st->n1 < 1 || st->n1 > 10) {
                die("line %d: tactic wants a number from 1 to 10", line);
            }
        } else if (strcmp(tok[0], "party") == 0) {
            st->kind = S_PARTY;
            if (nt != 2 || sscanf(tok[1], "%d,%d,%d", &st->n1, &st->n2, &st->n3) < 1 || !isCompanion(st->n1) ||
                (st->n2 != 0 && !isCompanion(st->n2)) || (st->n3 != 0 && !isCompanion(st->n3))) {
                die("line %d: party wants one to three of 2 to 5 and 7 to 10, with commas", line);
            }
        } else if (strcmp(tok[0], "actlog") == 0) {
            st->kind = S_ACTLOG;
            st->n1 = nt > 1 ? atoi(tok[1]) : 1;
        } else if (strcmp(tok[0], "people") == 0) {
            st->kind = S_PEOPLE;
            if (nt != 2 || strcmp(tok[1], "off") != 0) {
                die("line %d: people wants off", line);
            }
        } else if (strcmp(tok[0], "reach") == 0) {
            st->kind = S_REACH;
            st->f[0] = nt > 1 ? (float)atof(tok[1]) : 0.0f;
        } else if (strcmp(tok[0], "event") == 0 || strcmp(tok[0], "area") == 0 || strcmp(tok[0], "floor") == 0) {
            st->kind = S_SCENE;
            parseScene(st, tok, nt, line);
        } else if (strcmp(tok[0], "flag") == 0) {
            st->kind = S_FLAG;
            st->n1 = nt == 3 ? atoi(tok[1]) : -1;
            st->n2 = nt == 3 ? atoi(tok[2]) : 0;
            if (st->n1 < 0 || st->n1 >= FLAGS) {
                die("line %d: flag wants a number below %d and 0 or 1", line, FLAGS);
            }
        } else if (strcmp(tok[0], "script") == 0) {
            st->kind = S_SCRIPT;
            if (nt == 4 && strncmp(tok[3], "timeout=", 8) == 0) {
                st->timeout = atoi(tok[3] + 8);
            } else if (nt != 3) {
                die("line %d: script wants a file and a procedure", line);
            }
            snprintf(st->text, sizeof st->text, "%s", tok[1]);
            snprintf(st->cond[0].text, sizeof st->cond[0].text, "%s", tok[2]);
        } else if (strcmp(tok[0], "trace") == 0) {
            st->kind = S_TRACE;
            if (nt != 2) {
                die("line %d: trace wants a seed, or 0", line);
            }
            st->n1 = atoi(tok[1]);
        } else if (strcmp(tok[0], "state") == 0) {
            st->kind = S_STATE;
            st->n1 = nt == 2 && strcmp(tok[1], "keep") == 0 ? STATE_KEEP : nt == 2 && strcmp(tok[1], "back") == 0 ? STATE_BACK
                   : nt == 3 && strcmp(tok[1], "write") == 0 ? STATE_WRITE : 0;
            if (st->n1 == 0) {
                die("line %d: state wants keep, back or write TAG", line);
            }
            snprintf(st->text, sizeof st->text, "%s", nt == 3 ? tok[2] : "");
        } else if (strcmp(tok[0], "sound") == 0) {
            st->kind = S_SOUND;
            parseSound(st, tok, nt, line);
        } else if (strcmp(tok[0], "movie") == 0) {
            char after;

            st->kind = S_MOVIE;
            if (nt < 2 || sscanf(tok[1], "%d%c", &st->n1, &after) != 1 || st->n1 < 0 || st->n1 >= MOVIES) {
                die("line %d: movie wants a number from 0 to %d", line, MOVIES - 1);
            }
            for (i = 2; i < nt; i++) {
                if (strncmp(tok[i], "timeout=", 8) != 0) {
                    die("line %d: bad movie argument '%s'", line, tok[i]);
                }
                st->timeout = atoi(tok[i] + 8);
            }
        } else if (strcmp(tok[0], "log") == 0 || strcmp(tok[0], "where") == 0) {
            st->kind = S_LOG;
            st->n1 = tok[0][0] == 'w';   /* with the place where the hero stands */
            st->text[0] = '\0';
            for (i = 1; i < nt; i++) {
                size_t k = strlen(st->text);

                snprintf(st->text + k, sizeof st->text - k, "%s%s", i > 1 ? " " : "", tok[i]);
            }
        } else if (strcmp(tok[0], "rng") == 0) {
            /* rng KEY WORDS..: one line of a snapshot in the route itself (a remote run ships only the route; at most 30 words a line): `rng rp 48c80282 ..`, `rng eff ..`, `rng prev 53`, `rng rpj 27`; the next `rngload` without a FILE applies the ones before it (and empties them) */
            char buf[1024];
            size_t k = 0;

            for (i = 1; i < nt && k + 16 < sizeof buf; i++) {
                k += (size_t)snprintf(buf + k, sizeof buf - k, "%s%s", i > 1 ? " " : "", tok[i]);
            }
            if (sNRngLines >= (int)(sizeof sRngLines / sizeof sRngLines[0])) {
                die("line %d: more than %d rng lines", line, (int)(sizeof sRngLines / sizeof sRngLines[0]));
            }
            sRngLines[sNRngLines] = (char *)malloc(strlen(buf) + 1);
            strcpy(sRngLines[sNRngLines], buf);
            st->kind = S_RNG;
            st->n1 = sNRngLines++;
        } else if (strcmp(tok[0], "rngkeep") == 0) {
            st->kind = S_RNGKEEP;
            st->n1 = nt > 1 ? atoi(tok[1]) : 0;
        } else if (strcmp(tok[0], "rngarm") == 0) {
            /* rngarm: DEV ONLY: like `rngload` with the route's `rng` lines, but the snapshot goes in immediately BEFORE the next datCalcRand call (the battle's own rolls: the set-up rolls
             * of the actions, the initiative, the ambush), from inside the game (config/mirror_fixes_late.txt, p4pc_dcr_pre): the opening of a fight is then drawn from retail's state */
            st->kind = S_RNGARM;
        } else if (strcmp(tok[0], "rnglog") == 0) {
            /* rnglog 0|1: DEV ONLY: the draw log of both generators (kernel_init.c, P4PC_LOG_RNG) on or off from this step on */
            st->kind = S_RNGLOG;
            st->n1 = nt > 1 ? atoi(tok[1]) : 1;
        } else if (strcmp(tok[0], "rngload") == 0) {
            /* rngload [FILE]: DEV ONLY (retail oracle, docs/p3/ORACLE.md "RNG-aligned battle comparison"): copies a retail RNG snapshot (tools/p3/oracle/rngstate.py) into guest RAM
             * at this point of the route: the RpRandom state words, the MT, effMiscRand's four words, datCalcRand's previous percent roll. FILE, else P4PC_RNG_LOAD. Not in any shipped route. */
            st->kind = S_RNGLOAD;
            st->text[0] = '\0';
            if (nt > 1) {
                snprintf(st->text, sizeof st->text, "%s", tok[1]);
            }
        } else if (strcmp(tok[0], "dump") == 0) {
            /* dump TAG: the guest RAM at this point of the route (tools/p3/oracle: the retail oracle compares a checkpoint's game state, not a flip's) */
            st->kind = S_DUMP;
            if (nt != 2) {
                die("line %d: dump TAG", line);
            }
            snprintf(st->text, sizeof st->text, "%s", tok[1]);
        } else if (strcmp(tok[0], "shot") == 0) {
            st->kind = S_SHOT;
            if (nt != 2) {
                die("line %d: shot NAME", line);
            }
            snprintf(st->text, sizeof st->text, "%s", tok[1]);
        } else if (strcmp(tok[0], "measure") == 0) {
            st->kind = S_MEASURE;
            if (nt != 1) {
                die("line %d: measure takes no argument", line);
            }
        } else if (strcmp(tok[0], "key") == 0) {
            /* key NAME: a keyboard key (SDL's scancode name: Escape, F1, Z, "Left Shift") pressed and released, as the settings test device (P4PC_SETTINGS_TEST=1): it reaches the
             * settings code only, never the game's pad */
            st->kind = S_KEY;
            if (nt != 2) {
                die("line %d: key NAME", line);
            }
            snprintf(st->text, sizeof st->text, "%s", tok[1]);
            if (SDL_GetScancodeFromName(st->text) == SDL_SCANCODE_UNKNOWN) {
                die("line %d: key %s: not an SDL scancode name", line, st->text);
            }
        } else if (strcmp(tok[0], "label") == 0) {
            st->kind = S_LABEL;
            if (nt != 2) {
                die("line %d: label NAME", line);
            }
            snprintf(st->text, sizeof st->text, "%s", tok[1]);
        } else if (strcmp(tok[0], "goto") == 0) {
            /* goto NAME [if COND...]: jumps (forward or back) when the condition holds now, always without one */
            st->kind = S_GOTO;
            if (nt < 2) {
                die("line %d: goto NAME [if COND...]", line);
            }
            snprintf(st->text, sizeof st->text, "%s", tok[1]);
            if (nt > 2) {
                if (strcmp(tok[2], "if") != 0) {
                    die("line %d: goto NAME [if COND...]", line);
                }
                for (i = 3; i < nt; i++) {
                    if (st->ncond < MAX_CONDS) {
                        parseCond(tok[i], &st->cond[st->ncond++], line);
                    }
                }
            }
            st->n3 = -1;
        } else if (strcmp(tok[0], "exit") == 0) {
            st->kind = S_EXIT;
            st->n1 = nt > 1 ? atoi(tok[1]) : 0;
        } else {
            die("line %d: unknown step '%s'", line, tok[0]);
        }
        if (st->timeout > 0) {
            st->timeout = (int)((long long)st->timeout * sTimeoutScale / 100);
        }
        for (i = 0; i < st->ncond; i++) {
            if (st->cond[i].kind == C_CONTROL && st->stable < 4) {
                st->stable = 4;
            }
        }
        sNSteps++;
    }
    free(copy);
    {
        int i, k;

        for (i = 0; i < sNSteps; i++) {
            if (sSteps[i].elsename[0] != '\0') {
                for (k = 0; k < sNSteps; k++) {
                    if (sSteps[k].kind == S_LABEL && strcmp(sSteps[k].text, sSteps[i].elsename) == 0) {
                        sSteps[i].elsepc = k;
                    }
                }
                if (sSteps[i].elsepc < 0) {
                    die("line %d: else=%s: no such label", sSteps[i].line, sSteps[i].elsename);
                }
            }
            if (sSteps[i].kind == S_GOTO) {
                for (k = 0; k < sNSteps; k++) {
                    if (sSteps[k].kind == S_LABEL && strcmp(sSteps[k].text, sSteps[i].text) == 0) {
                        sSteps[i].n3 = k;
                    }
                }
                if (sSteps[i].n3 < 0) {
                    die("line %d: goto %s: no such label", sSteps[i].line, sSteps[i].text);
                }
            }
        }
    }
}

/* ---- the log lines the game printed ---- */
#define RING 256
static struct { uint32_t seq; char text[192]; } sRing[RING];
static volatile uint32_t sSeq;
static volatile int sRingLock;
static uint32_t sMark;

static void ringLock(void)
{
    while (__sync_lock_test_and_set(&sRingLock, 1)) {
    }
}

static void ringUnlock(void)
{
    __sync_lock_release(&sRingLock);
}

void p4pc_input_script_log_line(const char *line)
{
    size_t n;
    uint32_t seq;

    if (sMode == 0 || line == NULL) {
        return;
    }
    if (sMode < 0 && !p4pc_input_script_active()) {
        return;
    }
    n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
        n--;
    }
    if (n == 0) {
        return;
    }
    ringLock();
    seq = ++sSeq;
    sRing[seq % RING].seq = seq;
    snprintf(sRing[seq % RING].text, sizeof sRing[0].text, "%.*s", (int)n, line);
    ringUnlock();
}

static int ringFind(const char *text, uint32_t after)
{
    uint32_t seq, from, last;
    int found = 0;

    ringLock();
    last = sSeq;
    from = last > RING ? last - RING + 1 : 1;
    if (from <= after) {
        from = after + 1;
    }
    for (seq = from; seq <= last && !found; seq++) {
        found = sRing[seq % RING].seq == seq && strstr(sRing[seq % RING].text, text) != NULL;
    }
    ringUnlock();
    return found;
}

/* called by datCalcRand after its draws (config/mirror_fixes_late.txt): the retail outcome of this roll while an `rng rolls` table is installed and every maxima so far agreed; -1 else. A roll whose
 * maximum is not the retail one (the battle made another decision) switches the injection off: from there the port plays on its own and the log says where. */
int32_t p4pc_dcr_inject(uint32_t max, uint32_t value)
{
    int32_t r = -1;

    (void)value;
    if (sInject.on) {
        if (sInject.idx >= sInject.n) {
            sInject.on = 0;
            fprintf(stderr, "[input_script] rolls: the table (%d rolls) is used up at flip %u\n", sInject.n, p4pc_flip_count());
        } else if (sInject.max[sInject.idx] != max) {
            fprintf(stderr, "[input_script] rolls: MAXIMUM MISMATCH at roll %d: retail max %u, port max %u (flip %u): the injection stops here\n", sInject.idx, sInject.max[sInject.idx], max, p4pc_flip_count());
            sInject.on = 0;
            sInject.mismatch = 1;
        } else {
            r = (int32_t)sInject.val[sInject.idx++];
        }
    }
    return r;
}

/* called by datCalcRand before its first draw (a mirror row of config/mirror_fixes_late.txt): the armed snapshot, once */
void p4pc_dcr_pre(uint32_t max)
{
    (void)max;
    if (sRngIsArmed) {
        sRngIsArmed = 0;
        rngApply(&sRngArmed, "(armed: before the next datCalcRand)", p4pc_flip_count());
    }
}

/* ---- the state snapshot ---- */
typedef struct {
    unsigned flip;
    unsigned major, minor, mgr;
    int tasks;
    uint32_t fevent, ppad;
    int event_type, in_locked, ia_locked, obj_scr, battle_task, camp_task, prompt, fldhit, npc, tgt, fc, f8, opening;
    int pp_state, pp_mode, pp_flags;
    int padfree, control;
    int nmsg, msg_open, msg_ready, choice, choice_ready, choice_cursor;
    int op_mode, op_sel, op_stage, op_ready;
    int town_state, town_sel, town_count, town_slot, town_ready;
    int in_battle, bcm_state, bcm_flags, bcm_ready;
    unsigned bact_states;   /* bit n: an action of the battle is in state n (btlAction.c sActionStateTable: 5 COMMAND takes the player's command, 6 TARGET) */
    /* the battle command menu (BcmWork, bcm_main.h) found through the battle panel task: the wheel's cursor (wheelIndex +0x24: 0 Attack, 1 Skill, 2 Item, 3 Tactics, 4 Persona, 5 Escape, 6 Wait),
     * the menu state (+0x10: 0 the wheel, 1 the skill list, 2 the item list, 3 the persona list (+0x14: 0 the list, 1 the details), 4 the tactics list, 9..11 tutorials), the lists' cursors
     * (BpListWork.selected: rowList +0x7664, itemList +0x7698, personaList +0x76cc) and what is under them (rows[].id, itemIds[], personaRows[].id) */
    int bw_tac, bw_ok, bw_root_flags, bw_flags, bw_unk4, bw_state, bw_sub, bw_wheel, bw_row, bw_rowid, bw_rowflags, bw_item, bw_itemid, bw_pers, bw_persid;
    int tgt_hp, foe_maxhp, foe_minhp;   /* the HP of the unit under the target cursor (-1 none); the highest and the lowest HP of a living foe */
    int turn_char, tgt_char, tgt_count, ui_ready;   /* the charId of the unit whose action is in COMMAND / TARGET state; the charId of the unit under the target cursor; how many the cursor can reach; the menu takes a press now */
} State;

#define MAX_TASKS 1024
#define TASK_NAME_MAX 23   /* kwlnTaskInit cuts a longer name */
static struct { uint32_t addr; char name[TASK_NAME_MAX + 1]; } sTasks[MAX_TASKS], sOldTasks[MAX_TASKS];
static int sNTasks, sNOldTasks;

#define MAX_ENEMIES 64
static struct { float p[3]; int alive; int grp; } sEnemy[MAX_ENEMIES];   /* grp: the members of the Shadow's encounter group (DatUnitGenusBase.count, u16 at genusBase + 2 of FldUnit.genusBase +0x48) */
static int sNEnemy;
static float sHero[3];
static unsigned sHeroFlip = 0xffffffffu;
static int sHeroSeen;

static void collectTasks(void)
{
    static const uint32_t heads[2] = { A_TASK_RUNNING, A_TASK_STAGED };
    int k;

    sNTasks = 0;
    for (k = 0; k < 2; k++) {
        uint32_t t = rd32(heads[k]);
        int guard = 0;

        while (t != 0 && guard++ < 4096 && sNTasks < MAX_TASKS) {
            if (t < 0x00100000u || t > IS_TOP) {
                break;
            }
            sTasks[sNTasks].addr = t;
            memcpy(sTasks[sNTasks].name, P4_G2H(t), TASK_NAME_MAX);
            sTasks[sNTasks].name[TASK_NAME_MAX] = '\0';
            sNTasks++;
            t = rd32(t + 0x40u);
        }
    }
}

static uint32_t findTask(const char *name)
{
    int i;

    for (i = 0; i < sNTasks; i++) {
        if (strncmp(sTasks[i].name, name, TASK_NAME_MAX) == 0) {
            return sTasks[i].addr;
        }
    }
    return 0;
}

/* The work of the task that changes the game's scene (AdminiWork), 0 before the game has one. */
static uint32_t sequenceWork(void)
{
    const uint32_t task = findTask("admini");

    return task != 0 ? rd32(task + 0x3cu) : 0;
}

/* The work of the movie player that scripts use (H_SfdPlay_CreateTaskIdle): a loaded game always has it, idle between movies. */
static uint32_t moviePlayer(void)
{
    int i;

    for (i = 0; i < sNTasks; i++) {
        if (strcmp(sTasks[i].name, "H_SfdPlay") == 0) {
            const uint32_t w = rd32(sTasks[i].addr + 0x3cu);

            if (w != 0 && rd32(w + MOVIE_OWN_TASK) == 0) {
                return w;
            }
        }
    }
    return 0;
}

static int movieOver(void)
{
    const uint32_t w = moviePlayer();

    return w != 0 && rd16s(w + MOVIE_STATE) == 0 && rd32(w + MOVIE_REINIT) == 0;
}

/* No scene runs and none is asked for: how an event leaves the game when no area follows it. */
static int sequenceIdle(void)
{
    const uint32_t w = sequenceWork();

    return w != 0 && rd8s(w + 8u) == 0 && rd8s(w + 9u) == -1;
}

/* The last flip at which the script of the step `script` was not over, the last one at which it did not wait for a menu to be left, and the last one at
 * which it did something new. */
#define SCRIPT_MENU_FLIPS 30u
#define SCRIPT_NEWS_FLIPS 600u
static unsigned sScriptOver, sScriptMenu, sScriptNews;
static int scriptWaits(unsigned flip) { return flip - sScriptMenu >= SCRIPT_MENU_FLIPS || flip - sScriptNews >= SCRIPT_NEWS_FLIPS; }

typedef struct {
    uint32_t flags;
    int row, sel, cur, cnt, box0, handle;
    uint32_t obj;
} Mes;
static Mes sMes[16];

static int battleUnit(uint32_t listOff, int idx, int *hp, int *sp, int *dead);

/* A fight that ends over its page of advice (The Answer's Metis) leaves the page's object behind, shown nowhere: one that has asked for nothing in 600 flips is no page, for as
 * long as it lives. */
static int page_left_behind(const Mes *m, unsigned flip)
{
    static struct {
        uint32_t obj;
        int handle;
        unsigned asked, seen;
        int left;
    } pages[16];
    int at = -1;

    for (int i = 0; i < 16; i++) {
        if (pages[i].obj == m->obj && pages[i].handle == m->handle && flip - pages[i].seen <= 2u) {
            at = i;
            break;
        }
        if (at < 0 || pages[i].seen < pages[at].seen) {
            at = i;
        }
    }
    if (pages[at].obj != m->obj || pages[at].handle != m->handle || flip - pages[at].seen > 2u) {
        pages[at].obj = m->obj;
        pages[at].handle = m->handle;
        pages[at].asked = flip;
        pages[at].left = 0;
    }
    pages[at].seen = flip;
    if ((m->flags & 7u) == 4u || m->sel > 0) {
        pages[at].asked = flip;
        pages[at].left = 0;
    } else if (flip - pages[at].asked >= 600u) {
        pages[at].left = 1;
    }
    return pages[at].left;
}

static void readState(State *s, unsigned flip)
{
    uint32_t sc, e, w;
    int i, nm = 0;

    memset(s, 0, sizeof *s);
    s->flip = flip;
    s->turn_char = s->tgt_char = -1;
    s->tgt_hp = -1;
    sc = rd32(A_MTSCENE);
    if (sc != 0) {
        s->major = rd32(sc) & 0xffffu;
        s->minor = rd32(sc + 4) & 0xffffu;
        s->mgr = rd32(sc + 8);
    }
    collectTasks();
    s->tasks = sNTasks;
    sNEnemy = 0;
    {
        const uint32_t cnt = rd32(A_ENEMY_COUNT);
        uint32_t i;

        for (i = 0; i < cnt && i < MAX_ENEMIES; i++) {
            const uint32_t u = A_ENEMIES + 0x1c0u * i, mdl = rd32(u + 0x50);

            if (mdl < 0x00100000u || mdl > IS_TOP) {
                continue;
            }
            memcpy(sEnemy[sNEnemy].p, P4_G2H(mdl + 0x30u), 12);
            sEnemy[sNEnemy].alive = rd32(u + 0x48) != 0;
            sEnemy[sNEnemy].grp = sEnemy[sNEnemy].alive ? (rd16s(rd32(u + 0x48) + 2u) & 0xffff) : 0;
            sNEnemy++;
        }
    }
    s->fevent = findTask("field event");
    s->ppad = findTask("player pad proc");
    s->event_type = -1;
    if (s->fevent != 0) {
        w = rd32(s->fevent + 0x3c);
        if (w != 0) {
            s->event_type = (int)rd32(w);
            s->in_locked = (int)rd32(w + 4);
            s->ia_locked = (int)rd32(w + 8);
            s->obj_scr = rd32(w + 0x60) != 0;
            s->battle_task = rd32(w + 0x64) != 0;
            s->camp_task = findTask("H_CampDraw") != 0;   /* not the word at +0x68: the event task never clears campTask after the menu closed (k_event.c case 24), a stale pointer kept `control` false for the rest of the scene */
            s->prompt = (int)rd32(w + 0xe0) == 1;   /* FldEvent.promptShown: the hero stands where Cross acts (a hit box in view, an NPC, an object) */
            s->fldhit = (int)(rd32(w + 0x0c) & 0xffffu);
            s->npc = rd32(w + 0x1c) != 0;           /* interactableNpc */
            s->tgt = rd32(w + 0x24) != 0;           /* target (an enemy in reach) */
            s->fc = (int)rd32(w + 0xfc);            /* the talk cool-down */
            s->f8 = (int)rd32(w + 0xf8);
            s->opening = rd16s(w + 0x28) & 0xffff;   /* startInfo.openingFlags: 1 | 2 = the enemy touched him first (ambush), 2 | 4 | 8 set by his weapon swing hitting (advantage) */
        }
    }
    s->pp_state = -1;
    if (s->ppad != 0) {
        w = rd32(s->ppad + 0x3c);
        if (w != 0) {
            s->pp_state = (int)rd32(w);
            s->pp_mode = (int)rd32(w + 0x5c);
            s->pp_flags = (int)rd32(w + 0x60);
            s->padfree = s->pp_state == 1 && s->pp_mode != 1 && s->pp_flags != 1;
        }
    }
    /* the message manager's live windows */
    e = rd32(A_ITFMES_USED);
    for (i = 0; e != 0 && i < 64; i++, e = rd32(e + 4)) {
        uint32_t obj = rd32(e + 0xc);

        if (obj == 0) {
            continue;
        }
        if (nm < 16) {
            sMes[nm].obj = obj;
            sMes[nm].handle = (int)rd32(e + 8);
            sMes[nm].flags = rd32(obj);
            sMes[nm].row = rd8s(obj + 0x34);
            sMes[nm].sel = rd16s(obj + 0x54);
            sMes[nm].cur = rd16s(obj + 0x56);
            sMes[nm].cnt = rd16s(obj + 0x5a);
            sMes[nm].box0 = (int)rd32(obj + 0xa8);
            /* a text window: row 1 shows a page (flags & 7: 2 opening, 3 typing, 4 the page is complete and waits for a button), -1 closing;
             * a choice window: sel 1 opening, 2 takes input (cur = the highlighted entry), 3 and 4 confirmed, -1 done */
            if (sMes[nm].sel > 0) {
                s->choice = 1;
                if (sMes[nm].sel == 2) {
                    s->choice_ready = 1;
                    s->choice_cursor = sMes[nm].cur;
                }
            }
            if (sMes[nm].row > 0 && (sMes[nm].flags & 7u) == 4u) {
                s->msg_ready = 1;
            }
            if ((sMes[nm].row > 0 || sMes[nm].sel > 0) && !page_left_behind(&sMes[nm], flip)) {
                s->msg_open = 1;
            }
            nm++;
        }
    }
    s->nmsg = nm;
    /* the title (the opening root): mode 8 the title, 9 and 0x11 the menu lists */
    s->op_mode = -1;
    {
        uint32_t o = rd32(A_OPROOT);

        if (o != 0) {
            s->op_mode = (int)rd32(o + 4);
            s->op_sel = (int)rd32(o + 0x4520);
            s->op_stage = (int)rd32(o + 0x4528);
            /* mode 8 takes the title's button only when the wait and title parts are done (opRootUpdateMode: opWaitIsIntroRunning, opTitleIsTransitionActive, opWaitIsTimerRunning) */
            if (s->op_mode == 8) {
                const uint32_t w = rd32(A_OPWAIT), t = rd32(A_OPTITLE);

                s->op_ready = w != 0 && t != 0 && (rd32(w) & 8u) != 0 && (rd32(t) & 4u) != 0 && (rd32(w) & 4u) != 0;
            } else if (s->op_mode == 9 || s->op_mode == 17) {
                const uint32_t m = rd32(A_OPMENU);   /* opMenuIsIntroPlaying: flags & 8 = busy */

                s->op_ready = m != 0 && (rd32(m) & 8u) == 0;
            }
        }
    }
    /* the Town Map (the lmap menu task): state 5 takes input (UP / DOWN / CROSS act when released) */
    s->town_state = -1;
    {
        uint32_t t = findTask("y_LMapMenu proc");

        if (t != 0) {
            w = rd32(t + 0x3c);
            if (w != 0) {
                s->town_state = rd8s(w);
                s->town_count = rd8s(w + 0x8e);
                s->town_sel = rd8s(w + 0x96);
                s->town_slot = s->town_sel >= 0 && s->town_sel < 6 ? rd8s(w + 0x8f + (uint32_t)s->town_sel) : -1;
                s->town_ready = s->town_state == 5;
            }
        }
    }
    /* the battle: gBtl set, the command wheel takes input when gBcmWork's state is 0 and its flag 0x20 clear (bcmIsCommandInputReady) */
    s->in_battle = rd32(A_BTL) != 0;
    if (s->in_battle) {
        const uint32_t b = rd32(A_BTL);
        int w, guard;
        uint32_t cmdAct = 0, tgtAct = 0;

        for (w = 0; w < 2; w++) {
            uint32_t a = rd32(b + 0x148u + 4u * (uint32_t)w);   /* BtlActionList {head, tail}: walk both ways: next +0x4a4, prev +0x4a8 */

            for (guard = 0; a != 0 && guard < 48; guard++) {
                const unsigned st = (unsigned)rd16s(a + 0x0cu) & 0xffffu;

                if (st < 32u) {
                    s->bact_states |= 1u << st;
                }
                if (st == 5u) {
                    cmdAct = a;
                } else if (st == 6u) {
                    tgtAct = a;
                }
                a = rd32(a + (w == 0 ? 0x4a4u : 0x4a8u));
            }
        }
        s->turn_char = -1;
        s->tgt_char = -1;
        if (cmdAct != 0 || tgtAct != 0) {   /* BtlAction: unit +0x30 (BtlUnit charId +0xa4); in TARGET state target.targetedActions[0] (+0x38) is the action under the cursor, selection.count (+0x88 + 0x38) how many the cursor reaches */
            const uint32_t act = tgtAct != 0 ? tgtAct : cmdAct, au = rd32(act + 0x30u);

            s->turn_char = au != 0 ? (int)(rd32(au + 0xa4u) & 0xffffu) : -1;
            if (tgtAct != 0) {
                const uint32_t ta = rd32(tgtAct + 0x38u), tu = ta != 0 ? rd32(ta + 0x30u) : 0;

                s->tgt_char = tu != 0 ? (int)(rd32(tu + 0xa4u) & 0xffffu) : -1;
                s->tgt_hp = -1;
                if (tu != 0 && rd32(tu + 0xa2cu) != 0) {
                    s->tgt_hp = (int)(rd32(rd32(tu + 0xa2cu) + 8u) & 0xffffu);
                }
                s->tgt_count = rd16s(tgtAct + 0xc0u) & 0xffff;
            }
        }
        {   /* the highest HP of a living foe (the foe list at +0x158) */
            int fi, fhp, fsp, fdead;

            s->foe_maxhp = 0;
            s->foe_minhp = 0x7fffffff;
            for (fi = 0; fi < 8 && battleUnit(0x158u, fi, &fhp, &fsp, &fdead); fi++) {
                if (!fdead && fhp > s->foe_maxhp) {
                    s->foe_maxhp = fhp;
                }
                if (!fdead && fhp > 0 && fhp < s->foe_minhp) {
                    s->foe_minhp = fhp;
                }
            }
        }
        {   /* the battle command menu */
            const uint32_t task = rd32(A_BTLPANEL), root = task != 0 ? rd32(task + 0x3cu) : 0;

            if (root != 0) {
                const uint32_t bw = root + 0x20u;
                const int sel = (int)rd32(bw + 0x7664u), isel = (int)rd32(bw + 0x7698u), psel = (int)rd32(bw + 0x76ccu);

                s->bw_ok = 1;
                s->bw_tac = (int)rd32(bw + 0x7734u);   /* tacticsList (BpListWork at +0x7728).selected: the row of the Tactics list (state 4) */
                s->bw_root_flags = (int)rd32(root);
                s->bw_flags = (int)rd32(bw);
                s->bw_unk4 = (int)rd32(bw + 4u);
                s->bw_state = (int)rd32(bw + 0x10u);
                s->bw_sub = (int)rd32(bw + 0x14u);
                s->bw_wheel = (int)rd32(bw + 0x24u);
                s->bw_row = sel;
                s->bw_rowid = sel >= 0 && sel < 8 ? rd16s(bw + 0x28u + 8u * (uint32_t)sel + 4u) & 0xffff : -1;   /* rows[] (BcmRow 8 bytes: flags, id) */
                s->bw_rowflags = sel >= 0 && sel < 8 ? (int)rd32(bw + 0x28u + 8u * (uint32_t)sel) : 0;   /* BcmRow.flags: bit 0 cannot be used (not enough SP / HP), bit 1 not available */
                s->bw_item = isel;
                s->bw_itemid = isel >= 0 && isel < 0xe0 ? rd16s(bw + 0x9cu + 2u * (uint32_t)isel) & 0xffff : -1;   /* itemIds[] */
                s->bw_pers = psel;
                s->bw_persid = psel >= 0 && psel < 12 ? rd16s(bw + 0x268u + 8u * (uint32_t)psel) & 0xffff : -1;   /* personaRows[] (BcmPersonaRow 8 bytes: id, level) */
                /* when a press is taken (bcmUpdate): the wheel and the lists look at justPressed / justPressedRepeat (justReleased until gate 568) only while no flag says the panel is busy: bcmIsInputLocked = flags 1 | 0x20000000, flags 0x40 (set for
                 * the frame a refresh ran), and for the wheel (state 0) and the tactics list (4) pendingDestroy == 0 (a list is still being torn down: that is where presses were lost); flag 0x20: the command is decided */
                if (s->bw_root_flags & 4) {
                    switch (s->bw_state) {
                    case 0: s->ui_ready = (s->bact_states & (1u << 5)) != 0 && (s->bw_flags & (1 | 0x20 | 0x40 | 0x20000000)) == 0 && s->bw_unk4 == 0; break;
                    case 1:
                    case 2: s->ui_ready = (s->bw_flags & (1 | 0x20 | 0x40 | 0x20000000)) == 0; break;
                    case 3: s->ui_ready = s->bw_sub == 0 && (s->bw_flags & (0x20 | 0x40)) == 0; break;
                    case 4: s->ui_ready = (s->bw_flags & (1 | 0x20 | 0x40 | 0x20000000)) == 0 && s->bw_unk4 == 0; break;
                    default: break;
                    }
                }
            }
        }
        if ((s->bact_states & (1u << 6)) != 0 && tgtAct != 0) {
            s->ui_ready = 1;   /* the target cursor takes the d-pad on every frame */
        }
    }
    s->bcm_state = -1;
    {
        uint32_t b = rd32(A_BCM);

        if (b != 0) {
            s->bcm_flags = (int)rd32(b);
            s->bcm_state = (int)rd32(b + 0x10);
            s->bcm_ready = s->bcm_state == 0 && (s->bcm_flags & 0x20) == 0;
        }
    }
    s->control = s->padfree && s->event_type == 1 && s->in_locked == 0 && s->ia_locked == 0 && !s->obj_scr && !s->battle_task && !s->camp_task &&
                 !s->msg_open && s->town_state < 0 && !s->in_battle;
}

static int hero_alive(const State *s)
{
    return sHeroSeen && s->flip - sHeroFlip <= 3u;
}

/* the battle's party (gBtl->unitLists[UNIT_GENUS_PC] at +0x150: BtlUnit chain by next +0xa34, DatUnit at +0xa2c: hp +8, sp +0xa, bad +0xc (0x80000 = dead)); hero = charId 1 */
static uint32_t sPartyBad, sPartyChar;   /* the status word and the charId (BtlUnit +0xa4) of the unit partyUnit() read last */

static int battleUnit(uint32_t listOff, int idx, int *hp, int *sp, int *dead)
{
    uint32_t u = rd32(rd32(A_BTL) + listOff);
    int i;

    for (i = 0; u != 0 && i < 8; i++, u = rd32(u + 0xa34u)) {
        if (i == idx) {
            const uint32_t d = rd32(u + 0xa2cu);

            if (d == 0) {
                return 0;
            }
            *hp = (int)(rd32(d + 8u) & 0xffffu);
            *sp = (int)((rd32(d + 8u) >> 16) & 0xffffu);
            sPartyBad = rd32(d + 0xcu);
            sPartyChar = rd32(u + 0xa4u) & 0xffffu;
            *dead = (sPartyBad & 0x80000u) != 0;
            return 1;
        }
    }
    return 0;
}

static int partyUnit(int idx, int *hp, int *sp, int *dead)
{
    return battleUnit(0x150u, idx, hp, sp, dead);
}

/* the foes: the next list of gBtl (unitLists[1] at +0x154; charId = the enemy id) */
static int foeUnit(int idx, int *hp, int *sp, int *dead)
{
    return battleUnit(0x154u, idx, hp, sp, dead);
}

/* the protagonist is the party unit with charId 1 (the list order is Yukari, Junpei, the hero in the Monorail fights); ally = any other */
static int partyHero(int *hp, int *sp, int *dead)
{
    int i;

    for (i = 0; i < 4 && partyUnit(i, hp, sp, dead); i++) {
        if (sPartyChar == 1u) {
            return 1;
        }
    }
    return 0;
}

/* the party outside a battle: the protagonist is gGlobalWork.heroUnit (0x00836224), the others gPcs[id].unit (0x00833948 + id * 0x364 + 4; Yukari 2, Junpei 3); a DatUnit has flags +0 (1 = in use),
 * hp +8, sp +0xa, bad +0xc. Returns 0 for a member that is not in the party (the unit's flags have no 1 bit and its hp is 0) */
static int fieldUnit(int pc, int *hp, int *sp, int *dead)
{
    const uint32_t u = pc == 1 ? A_HEROUNIT : A_PCS + 0x364u * (uint32_t)pc + 4u;

    if ((rd32(u) & 1u) == 0 || ((rd32(u + 8u) & 0xffffu) == 0 && (rd32(u + 0xcu) & 0x80000u) == 0)) {
        return 0;
    }
    *hp = (int)(rd32(u + 8u) & 0xffffu);
    *sp = (int)((rd32(u + 8u) >> 16) & 0xffffu);
    *dead = (rd32(u + 0xcu) & 0x80000u) != 0;
    return 1;
}

/* the scene's hit box (type 13 of the scene manager's resource lists) with id `id`: its middle in x and z (the corners at +0x11c, 12 bytes each), y of its centre record (+0x108) */
static int findHit(uint32_t id, float *out)
{
    const uint32_t sc = rd32(A_MTSCENE), mgr = sc != 0 ? rd32(sc + 8) : 0;
    uint32_t h;
    int n;

    if (mgr == 0) {
        return 0;
    }
    for (h = rd32(mgr + 4u * 13u), n = 0; h != 0 && n < 300; n++, h = rd32(h + 0xf8u)) {
        if (((unsigned)rd16s(h) & 0xffffu) == id) {
            float v[4][3], cy;
            int i;
            float x0 = 1e30f, x1 = -1e30f, z0 = 1e30f, z1 = -1e30f;

            memcpy(&cy, P4_G2H(h + 0x108u), 4);
            for (i = 0; i < 4; i++) {
                memcpy(v[i], P4_G2H(h + 0x11cu + 12u * (uint32_t)i), 12);
                x0 = v[i][0] < x0 ? v[i][0] : x0;
                x1 = v[i][0] > x1 ? v[i][0] : x1;
                z0 = v[i][2] < z0 ? v[i][2] : z0;
                z1 = v[i][2] > z1 ? v[i][2] : z1;
            }
            out[0] = 0.5f * (x0 + x1);
            out[1] = cy;
            out[2] = 0.5f * (z0 + z1);
            return 1;
        }
    }
    return 0;
}

static int condTrue1(const Cond *c, const State *s);

/* the id of the persona the protagonist has equipped (-1: none): gGlobalWork.heroPersona.equippedPersona indexes personas[] */
static int heroPersonaId(void)
{
    const int idx = rd16s(A_HEROPERSONA);

    return idx >= 0 && idx < 12 ? rd16s(A_HEROPERSONA + 4u + 0x34u * (uint32_t)idx + 2u) & 0xffff : -1;
}

static int condTrue(const Cond *c, const State *s)
{
    return c->inv ? !condTrue1(c, s) : condTrue1(c, s);
}

static int condTrue1(const Cond *c, const State *s)
{
    switch (c->kind) {
    case C_FIELD: return s->mgr != 0 && (int)s->major == c->a && (int)s->minor == c->b;
    case C_CONTROL: return s->control;
    case C_NOCONTROL: return !s->control;
    case C_MSG: return s->msg_open;
    case C_NOMSG: return !s->msg_open;
    case C_CHOICE: return s->choice;
    case C_NOCHOICE: return !s->choice;
    case C_CCURSOR: return s->choice_ready && s->choice_cursor == c->a;
    case C_PROMPT: return s->prompt && s->event_type == 1;
    case C_MSGREADY: return s->msg_ready;
    case C_CHOICEREADY: return s->choice_ready;
    case C_TITLE: return s->op_mode == c->a;
    case C_TITLECUR: return s->op_mode >= 0 && s->op_sel == c->a;
    case C_TITLEREADY: return s->op_ready;
    case C_WORD: {
        uint32_t addr = c->chain[0], v;
        int i;

        for (i = 1; i < c->nchain; i++) {
            addr = rd32(addr);
            if (addr == 0) {
                return c->neg;
            }
            addr += c->chain[i];
        }
        v = rd32(addr);
        return c->neg ? v != (uint32_t)c->a : v == (uint32_t)c->a;
    }
    case C_LOG: return ringFind(c->text, sMark);
    case C_TASK: return findTask(c->text) != 0;
    case C_NOTASK: return findTask(c->text) == 0;
    case C_TOWNMAP: return s->town_ready;
    case C_CURSOR: return s->town_ready && s->town_sel == c->a;
    case C_SLOT: return s->town_ready && s->town_slot == c->a;
    case C_BATTLE: return s->in_battle;
    case C_BCMD: return s->in_battle && ((s->bact_states & (1u << 5)) != 0 || s->bcm_ready);
    case C_BTARGET: return s->in_battle && (s->bact_states & (1u << 6)) != 0;
    case C_NOBATTLE: return !s->in_battle;
    case C_FLAG: {
        const int v = (int)datGetFlag(c->a);

        return c->b == 1 ? v != 0 : v == c->b;
    }
    case C_FLIP: return s->flip >= (unsigned)c->a;
    case C_MS: return sStepMs >= (uint64_t)c->a;
    case C_HIT: {
        float p[3];

        return s->mgr != 0 && findHit((uint32_t)c->a, p);
    }
    case C_NOHIT: {
        float p[3];

        return s->mgr != 0 && !findHit((uint32_t)c->a, p);
    }
    case C_ACCESS: return rd32(A_FLDTELE) == 1u;
    case C_HEROBAD: {
        int hp, sp, dead;

        return s->in_battle && partyHero(&hp, &sp, &dead) && (sPartyBad & (uint32_t)c->a) != 0;
    }
    case C_ENEMYG: {
        int k;

        for (k = 0; k < sNEnemy; k++) {
            if (sEnemy[k].alive && sEnemy[k].grp < c->a) {
                return 1;
            }
        }
        return 0;
    }
    case C_ENEMYBIG: {
        int k;

        for (k = 0; k < sNEnemy; k++) {
            if (sEnemy[k].alive && sEnemy[k].grp > c->a) {
                return 1;
            }
        }
        return 0;
    }
    case C_ENEMY: {
        int k;

        for (k = 0; k < sNEnemy; k++) {
            if (sEnemy[k].alive) {
                return 1;
            }
        }
        return 0;
    }
    case C_HEROHP:
    case C_HEROSP: {
        int hp, sp, dead;

        if (!s->in_battle || !partyHero(&hp, &sp, &dead)) {
            return 0;
        }
        return c->kind == C_HEROHP ? hp < c->a : sp < c->a;
    }
    case C_ALLYLOW:
    case C_ANYDEAD: {
        int i, hp, sp, dead;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; i < 4 && partyUnit(i, &hp, &sp, &dead); i++) {
            if (c->kind == C_ANYDEAD ? dead : (!dead && sPartyChar != 1u && hp < c->a)) {
                return 1;
            }
        }
        return 0;
    }
    case C_FPC:
    case C_FSPC: {
        int hp, sp, dead;

        return !s->in_battle && fieldUnit(c->b, &hp, &sp, &dead) && (c->kind == C_FPC ? !dead && hp < c->a : sp < c->a);
    }
    case C_FHP:
    case C_FHERO:
    case C_FSP:
    case C_FDEAD: {
        int pc, hp, sp, dead;

        if (s->in_battle) {
            return 0;
        }
        for (pc = 1; pc <= 5; pc++) {
            if (!fieldUnit(pc, &hp, &sp, &dead)) {
                continue;
            }
            switch (c->kind) {
            case C_FHP: if (!dead && hp < c->a) return 1; break;
            case C_FHERO: if (pc == 1 && hp < c->a) return 1; break;
            case C_FSP: if (pc == 1 && sp < c->a) return 1; break;
            default: if (dead) return 1; break;
            }
        }
        return 0;
    }
    case C_BPC: {
        int i, hp, sp, dead;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; i < 4 && partyUnit(i, &hp, &sp, &dead); i++) {
            if ((int)sPartyChar == c->b && !dead && hp < c->a) {
                return 1;
            }
        }
        return 0;
    }
    case C_EFOE: {
        int i, hp, sp, dead;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; i < 6 && battleUnit(0x158u, i, &hp, &sp, &dead); i++) {
            if ((int)sPartyChar == c->b && !dead && hp > 0) {
                return 1;
            }
        }
        return 0;
    }
    case C_UIREADY: return s->in_battle && s->ui_ready && (c->a != 0 || (s->bw_state == 0 && (s->bact_states & (1u << 5)) != 0 && (s->bact_states & (1u << 6)) == 0));
    case C_WHEEL: return s->in_battle && s->bw_ok && s->bw_state == 0 && s->bw_wheel == c->a;
    case C_BSTATE: return s->in_battle && s->bw_ok && s->bw_state == c->a;
    case C_BSUB: return s->in_battle && s->bw_ok && s->bw_sub == c->a;
    case C_SKILLID: return s->in_battle && s->bw_ok && s->bw_state == 1 && s->bw_rowid == c->a;
    case C_SKILLCUR: return s->in_battle && s->bw_ok && s->bw_state == 1 && s->bw_row == c->a;
    case C_ITEMID: return s->in_battle && s->bw_ok && s->bw_state == 2 && s->bw_itemid == c->a;
    case C_PERSONAID: return s->in_battle && s->bw_ok && s->bw_state == 3 && s->bw_persid == c->a;
    case C_TURN: return s->in_battle && s->turn_char == c->a;
    case C_TARGET: return s->in_battle && (s->bact_states & (1u << 6)) != 0 && (c->a == 0 || s->tgt_char == c->a);   /* target=0: the cursor is up, wherever it is */
    case C_TSTRONG: return s->in_battle && (s->bact_states & (1u << 6)) != 0 && s->tgt_hp > 0 && s->tgt_hp >= s->foe_maxhp;
    case C_TWEAK: return s->in_battle && (s->bact_states & (1u << 6)) != 0 && s->tgt_hp > 0 && s->tgt_hp <= s->foe_minhp;
    case C_TCOUNT: return s->in_battle && (s->bact_states & (1u << 6)) != 0 && s->tgt_count == c->a;
    case C_EFDOWN: {
        int i, hp, sp, dead;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; i < 6 && battleUnit(0x158u, i, &hp, &sp, &dead); i++) {
            if ((int)sPartyChar == c->b && !dead && hp > 0 && (sPartyBad & 0x100000u) != 0) {
                return 1;
            }
        }
        return 0;
    }
    case C_TACCUR: return s->in_battle && s->bw_ok && s->bw_state == 4 && s->bw_tac == c->a;
    case C_ATAC: {
        uint32_t u = rd32(rd32(A_BTL) + 0x150u);
        int i;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; u != 0 && i < 8; i++, u = rd32(u + 0xa34u)) {
            const uint32_t d = rd32(u + 0xa2cu);

            if (d != 0 && (int)(rd32(u + 0xa4u) & 0xffffu) == c->b) {
                return (int)(int8_t)(rd32(d + 0x10u) & 0xffu) == c->a;
            }
        }
        return 0;
    }
    case C_EFAFF: {
        /* the foes' list at gBtl + 0x158 (BtlUnit.datUnit +0xa2c, next +0xa34); an enemy DatUnit (flags & 4) takes its affinity from the row id2 (+4) of the table behind the pointer at 0x007ce414 (DatAffinityRow:
         * 16 halfwords, element index = the word; bit 0x0800 weak, 0x2700 null / repel / drain / strong: the game's datCalcGetUnitAffinity shifts them to 0x08000000 / 0x27000000) */
        uint32_t u = rd32(rd32(A_BTL) + 0x158u);
        int i;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; u != 0 && i < 8; i++, u = rd32(u + 0xa34u)) {
            const uint32_t d = rd32(u + 0xa2cu), tbl = rd32(A_AFFTBL);

            if (d != 0 && tbl != 0 && (int)(rd32(u + 0xa4u) & 0xffffu) == c->b && (rd32(d + 8u) & 0xffffu) != 0 && (rd32(d) & 4u) != 0) {
                const unsigned id2 = (unsigned)(rd16s(d + 4u) & 0xffff), el = (unsigned)(c->a >> 4) & 15u;
                const unsigned raw = (unsigned)(rd16s(tbl + id2 * 0x20u + el * 2u) & 0xffff);

                if ((c->a & 3) == 1 ? (raw & 0x0800u) != 0 : (raw & 0x2700u) != 0) {
                    return 1;
                }
            }
        }
        return 0;
    }
    case C_EFHP:
    case C_EFSP: {
        int i, hp, sp, dead;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; i < 6 && battleUnit(0x158u, i, &hp, &sp, &dead); i++) {
            if ((int)sPartyChar == c->b && !dead && hp > 0 && (c->kind == C_EFHP ? hp : sp) < c->a) {
                return 1;
            }
        }
        return 0;
    }
    case C_BSP:
    case C_BDEAD: {
        int i, hp, sp, dead;

        if (!s->in_battle) {
            return 0;
        }
        for (i = 0; i < 4 && partyUnit(i, &hp, &sp, &dead); i++) {
            if ((int)sPartyChar == c->b) {
                return c->kind == C_BDEAD ? dead : (!dead && sp < c->a);
            }
        }
        return 0;
    }
    case C_SKILLOK: return s->in_battle && s->bw_ok && s->bw_state == 1 && (s->bw_rowflags & 3) == 0;
    case C_CTR: return sCtr[c->b] >= c->a;
    case C_EQUIPPED: return heroPersonaId() == c->a;
    case C_HAVE: return (int)datGetItemCount(1, (int16_t)c->a) >= c->b;
    case C_SLRANK: {   /* gGlobalWork.heroStatus.socialLink (0x00836274): activeSocialLink s16 +0, socialLinkStat[30] s8 +2 */
        const int lv = c->a >= 0 && c->a < 30 ? rd8s(A_SLBLOCK + 2u + (uint32_t)c->a) : 0;

        return c->neg ? lv > c->b : lv == c->b;
    }
    case C_SLACTIVE: return rd16s(A_SLBLOCK) == c->a;
    case C_TW: {   /* tw=TASK:OFF[>OFF..]:VAL: a word of the task's work (task + 0x3c is workData), through the pointer chain */
        const uint32_t t = findTask(c->text);
        uint32_t addr, v;
        int i;

        if (t == 0) {
            return 0;
        }
        addr = rd32(t + 0x3cu);
        if (addr == 0) {
            return 0;
        }
        addr += c->chain[0];
        for (i = 1; i < c->nchain; i++) {
            addr = rd32(addr);
            if (addr == 0) {
                return 0;
            }
            addr += c->chain[i];
        }
        v = c->b == 4 ? rd32(addr) : c->b == 2 ? (uint32_t)rd16s(addr) : (uint32_t)rd8s(addr);
        return c->neg ? v != (uint32_t)c->a : v == (uint32_t)c->a;
    }
    case C_FLV: return (int)((rd32(A_HEROUNIT + 4u) >> 16) & 0xffu) < c->a;
    case C_FLOOR: return (int)K_FldDungeon_GetCurrentFloor() == c->a;
    case C_ACTING: return isActing((unsigned)c->a, c->b);
    case C_BTLCAM: return fightCamera() == c->a;
    case C_CUT: return fightCamera() != sStepCamera;
    case C_BALLOUT: return s->in_battle && (s->bact_states & (1u << 28)) != 0;
    case C_DATE: return (int)datGetDaysSinceApr5() == c->a;
    case C_TIME: return (int)datGetTime() == c->a;
    case C_MOVIEFRAME: {
        const uint32_t w = moviePlayer();

        return w != 0 && rd16s(w + MOVIE_STATE) >= 3 && (int)rd32(w + MOVIE_FRAME) >= c->a;
    }
    case C_MOVIEOVER: return movieOver();
    case C_EVENTOVER: return s->control || sequenceIdle();
    case C_SCRIPTSTOPS:
        if (scriptWaits(s->flip)) {
            return 1;
        }   /* fall through */
    case C_SCRIPTOVER: return p4pc_script_trace_state.asks != 0 || s->flip - sScriptOver >= (unsigned)c->a;
    case C_SCRIPTWAITS: return scriptWaits(s->flip);
    case C_EVENTFRAME: {
        const uint32_t viewer = findTask(EVENT_VIEWER);

        return viewer != 0 && (int)rd32(rd32(viewer + 0x3cu) + 0x18u) >= c->a;   /* EvtEventWork.frame */
    }
    case C_NEAR: return hero_alive(s) && fabsf(sHero[0] - c->x) <= c->r && fabsf(sHero[2] - c->z) <= c->r;
    case C_EVENT: return s->event_type == c->a;
    default: return 0;
    }
}

/* The questions that `talk pick=N` has met since the step began. The open one counts as answered when it goes away after the press: the game can miss a press. */
static struct { int row, count, times; } sAsked[64];
static int sAskedCount, sAskedOpen = -1;

static void forgetQuestions(void)
{
    sAskedCount = 0;
    sAskedOpen = -1;
}

static void closeQuestion(void)
{
    if (sAskedOpen >= 0) {
        sAsked[sAskedOpen].times++;
        sAskedOpen = -1;
    }
}

/* talk pick=N: the button that brings the open question to its answer. A question that comes back gets the next entry, so a menu ends. */
static uint16_t pickButton(const Step *st)
{
    int i, k, want;

    for (i = 0; i < 16 && sMes[i].sel != 2; i++) {
    }
    if (i == 16 || sMes[i].cnt <= 0) {
        return st->button;
    }
    for (k = 0; k < sAskedCount && (sAsked[k].row != sMes[i].box0 || sAsked[k].count != sMes[i].cnt); k++) {
    }
    if (k == sAskedCount && sAskedCount < 64) {
        sAsked[sAskedCount].row = sMes[i].box0;
        sAsked[sAskedCount].count = sMes[i].cnt;
        sAsked[sAskedCount++].times = 0;
    }
    if (k == 64) {
        return st->button;
    }
    want = st->pick - 1 < sMes[i].cnt ? st->pick - 1 : sMes[i].cnt - 1;
    want = (want + sAsked[k].times) % sMes[i].cnt;
    if (sMes[i].cur != want) {
        return P4PC_PAD_DOWN;
    }
    sAskedOpen = k;
    return st->button;
}

static int condsTrue(const Step *st, const State *s)
{
    int i, ok = 1;

    for (i = 0; i < st->ncond; i++) {
        if (st->cond[i].kind == C_OR) {
            if (ok) {
                return 1;
            }
            ok = 1;
        } else if (ok && !condTrue(&st->cond[i], s)) {
            ok = 0;
        }
    }
    return ok;
}

static void describeState(FILE *f, const State *s)
{
    fprintf(f, "flip=%u field=f%03u_%03u mgr=%x control=%d (padfree=%d event=%d locks=%d/%d obj=%d btl=%d camp=%d) msg=%d%s choice=%d%s cursor=%d town=%d/%d/%d battle=%d/%x bcm=%d/%x title=%d/%d/%d%s hero=(%d,%d,%d)%s prompt=%d hit=%x npc=%d tgt=%d fc=%d f8=%d open=%x tasks=%d",
            s->flip, s->major, s->minor, s->mgr, s->control, s->padfree, s->event_type, s->in_locked, s->ia_locked, s->obj_scr, s->battle_task, s->camp_task,
            s->msg_open, s->msg_ready ? "R" : "", s->choice, s->choice_ready ? "R" : "", s->choice_cursor, s->town_state, s->town_sel, s->town_slot, s->in_battle, s->bact_states, s->bcm_state, (unsigned)s->bcm_flags,
            s->op_mode, s->op_sel, s->op_stage, s->op_ready ? "R" : "",
            (int)sHero[0], (int)sHero[1], (int)sHero[2], hero_alive(s) ? "" : "(stale)", s->prompt, s->fldhit, s->npc, s->tgt, s->fc, s->f8, s->opening, s->tasks);
    if (s->in_battle) {   /* the party: hp/sp/status word (0x80000 dead; 0x1f the mental ailments) */
        int i, hp, sp, dead;

        if (s->bw_ok) {   /* the command menu: state/sub, flags, unk4, the wheel, the skill / item / persona cursor and the id under it, the unit whose turn it is, the target under the cursor, ready */
            fprintf(f, " menu=%d/%d/f%x/u%x wheel=%d skill=%d:%d%s item=%d:%d pers=%d:%d turn=%d tgt=%d/%d ready=%d", s->bw_state, s->bw_sub, s->bw_flags, s->bw_unk4, s->bw_wheel, s->bw_row, s->bw_rowid, (s->bw_rowflags & 3) != 0 ? "x" : "", s->bw_item, s->bw_itemid, s->bw_pers, s->bw_persid,
                    s->turn_char, s->tgt_char, s->tgt_count, s->ui_ready);
        }
        fprintf(f, " party");
        for (i = 0; i < 4 && partyUnit(i, &hp, &sp, &dead); i++) {
            fprintf(f, " c%u:%d/%d/%x", (unsigned)sPartyChar, hp, sp, (unsigned)sPartyBad);
        }
        {   /* the foes' affinities (the table row of the unit's id2: weak / null bits of the elements 0 slash, 1 strike, 2 pierce, 3 fire, 4 ice, 5 elec, 6 wind): ` aff e258:w78/n6` */
            uint32_t u = rd32(rd32(A_BTL) + 0x158u);
            const uint32_t tbl = rd32(A_AFFTBL);
            int k;

            fprintf(f, " tac%d", s->bw_state == 4 ? s->bw_tac : -1);
            if (s->bw_ok) {   /* the cursor words of the six lists of the BcmWork (+0xc of each BpListWork: row 0x7658, item 0x768c, persona 0x76c0, action 0x76f4, tactics 0x7728, target 0x775c) */
                const uint32_t bwk = rd32(rd32(A_BTLPANEL) + 0x3cu) + 0x20u;

                fprintf(f, " sel=%d/%d/%d/%d/%d/%d", (int)rd32(bwk + 0x7664u), (int)rd32(bwk + 0x7698u), (int)rd32(bwk + 0x76ccu), (int)rd32(bwk + 0x7700u), (int)rd32(bwk + 0x7734u), (int)rd32(bwk + 0x7768u));
            }
            {
                uint32_t pu = rd32(rd32(A_BTL) + 0x150u);

                for (k = 0; pu != 0 && k < 4; k++, pu = rd32(pu + 0xa34u)) {
                    const uint32_t pd = rd32(pu + 0xa2cu);

                    if (pd != 0) {
                        fprintf(f, " t%u:%d", (unsigned)(rd32(pu + 0xa4u) & 0xffffu), (int)(int8_t)(rd32(pd + 0x10u) & 0xffu));
                    }
                }
            }
            u = rd32(rd32(A_BTL) + 0x158u);
            fprintf(f, " aff");
            for (k = 0; u != 0 && k < 6; k++, u = rd32(u + 0xa34u)) {
                const uint32_t d = rd32(u + 0xa2cu);

                if (d != 0 && tbl != 0 && (rd32(d) & 4u) != 0) {
                    const unsigned id2 = (unsigned)(rd16s(d + 4u) & 0xffff);
                    unsigned w = 0, n = 0, el;

                    for (el = 0; el < 7; el++) {
                        const unsigned raw = (unsigned)(rd16s(tbl + id2 * 0x20u + el * 2u) & 0xffff);

                        w |= (raw & 0x0800u) != 0 ? 1u << el : 0u;
                        n |= (raw & 0x2700u) != 0 ? 1u << el : 0u;
                    }
                    fprintf(f, " e%u:w%x/n%x", (unsigned)(rd32(u + 0xa4u) & 0xffffu), w, n);
                }
            }
        }
        {   /* the other unit lists of gBtl (+0x154 ...: which one holds the foes is probed here) */
            unsigned l;

            for (l = 0x154u; l <= 0x160u; l += 4u) {
                fprintf(f, " L%x", l);
                for (i = 0; i < 6 && battleUnit(l, i, &hp, &sp, &dead); i++) {
                    fprintf(f, " e%u:%d/%d/%x", (unsigned)sPartyChar, hp, sp, (unsigned)sPartyBad);
                }
            }
        }
    }
    if (!s->in_battle) {   /* the party in the field: pc:hp/sp(/flags) */
        int pc, hp, sp, dead;

        fprintf(f, " fparty");
        for (pc = 1; pc <= 5; pc++) {
            const uint32_t u = pc == 1 ? A_HEROUNIT : A_PCS + 0x364u * (uint32_t)pc + 4u;

            fieldUnit(pc, &hp, &sp, &dead);
            fprintf(f, " %d:%d/%d/f%x/b%x/L%u", pc, (int)(rd32(u + 8u) & 0xffffu), (int)((rd32(u + 8u) >> 16) & 0xffffu), (unsigned)(rd32(u) & 0xffffu), (unsigned)rd32(u + 0xcu), (unsigned)((rd32(u + 4u) >> 16) & 0xffu));
        }
    }
    {
        const int d = (int)datGetDaysSinceApr5();   /* the calendar (4/5 = 0 .. 3/31 = 360) */
        int month, dom;

        calendar_month_day(d, &month, &dom);
        fprintf(f, " equipped=%d", heroPersonaId());
        fprintf(f, " wcmd=%u nexp=%u floor=%d access=%u date=%d/%d(day %d) time=%d", (unsigned)rd32(A_WHEELCMD), (unsigned)rd32(A_HERONEXTEXP), (int)K_FldDungeon_GetCurrentFloor(), (unsigned)rd32(A_FLDTELE), month, dom, d, (int)datGetTime());
    }
}

static void describeConds(FILE *f, const Step *st, const State *s)
{
    int i;

    for (i = 0; i < st->ncond; i++) {
        fprintf(f, " [%d:%s]", st->cond[i].kind, condTrue(&st->cond[i], s) ? "yes" : "NO");
    }
}

static void fail(const Step *st, const State *s, const char *why)
{
    int i;
    uint32_t last, from, seq;

    if (sMacro) {
        /* a macro the port started for the player (the Config shortcut) is a request the game may refuse: it is dropped, never fatal */
        fprintf(stderr, "p4pc: the Config request was dropped (the game was not ready for it: %s: %s)\n", why, st->text);
        sPc = sNSteps;
        return;
    }
    fprintf(stderr, "p4pc: INPUT_SCRIPT FAIL line %d (step %d): %s: %s\n", st->line, sPc, why, st->text);
    fprintf(stderr, "p4pc: INPUT_SCRIPT   state: ");
    describeState(stderr, s);
    fprintf(stderr, "\n");
    if (st->ncond > 0) {
        fprintf(stderr, "p4pc: INPUT_SCRIPT   conditions:");
        describeConds(stderr, st, s);
        fprintf(stderr, " (kinds: 1 field 2 control 3 nocontrol 4 msg 5 nomsg 6 choice 7 nochoice 8 choice_cursor 9 log 10 task 11 notask 12 townmap 13 cursor 14 slot 15 battle 16 battle=command 17 nobattle 18 flag 19 flip 20 near 21 event 22 msg_ready 23 choice_ready 24 title 25 title_cursor 26 word 27 title_ready 28 prompt 29 battle=target 30 date/day 31 time 32 hit 33 access 34 floor 35 battle=allout 36 nohit 37 or 38 herohp 39 herosp 40 allylow 41 anydead 42 enemy 43 herobad)\n");
    }
    fprintf(stderr, "p4pc: INPUT_SCRIPT   tasks:");
    for (i = 0; i < sNTasks && i < 40; i++) {
        fprintf(stderr, " %s", sTasks[i].name);
    }
    fprintf(stderr, "\n");
    ringLock();
    last = sSeq;
    from = last > 8 ? last - 7 : 1;
    for (seq = from; seq <= last; seq++) {
        fprintf(stderr, "p4pc: INPUT_SCRIPT   log[%u]: %s\n", seq, sRing[seq % RING].text);
    }
    ringUnlock();
    fflush(stderr);
    exit(4);
}

/* ---- the hero ---- */
static int sTeleArmed, sTeleMask;
static unsigned sTeleMgr, sTeleField;   /* the scene (manager and field id) the teleport was armed in: a teleport belongs to one scene */
static float sTelePos[3];

void p4pc_input_script_hero(unsigned id, float *pos)
{
    extern uint32_t p4pc_flip_count(void);

    if (id >= 3 || sMode == 0) {
        return;
    }
    if (sTeleArmed && (sTeleMask & (1 << id))) {
        sTeleMask &= ~(1 << id);
        pos[0] = sTelePos[0] - 90.0f * (float)id;
        pos[1] = sTelePos[1];
        pos[2] = sTelePos[2] + 70.0f * (float)id;
        if (sTeleMask == 0) {
            sTeleArmed = 0;
        }
    }
    if (id == 0) {
        sHero[0] = pos[0];
        sHero[1] = pos[1];
        sHero[2] = pos[2];
        sHeroFlip = p4pc_flip_count();
        sHeroSeen = 1;
        {
            /* P4PC_DT_HERO=-1: the hero's position at every update (a tick and, in the 60 Hz mode, its sub-tick), when the hero's task reports it (docs/p3/FRAMERATE.md) */
            static int each = -1;

            if (each < 0) {
                const char *v = getenv("P4PC_DT_HERO");

                each = v != NULL && atoi(v) < 0;
            }
            if (each) {
                extern int p4dt_sub_update(void);

                fprintf(stderr, "[dthu flip=%u %s %.2f %.2f %.2f]\n", sHeroFlip, p4dt_sub_update() ? "sub" : "tick", (double)pos[0], (double)pos[1], (double)pos[2]);
            }
        }
    }
}

/* ---- the probe: the state whenever it changes ---- */
static void fightLog(unsigned flip)
{
    static uint32_t last;
    uint32_t actions[MAX_ACTIONS], sum;
    const int n = listActions(actions), camera = fightCamera();
    int i;

    sum = mixWord(fightKey(), (uint32_t)camera);
    for (i = 0; i < n; i++) {
        sum = mixWord(mixWord(sum, rd32(actions[i] + 0xccu)), rd32(actions[i] + 0xe0u));
    }
    if (n == 0 || sum == last) {
        return;
    }
    last = sum;
    fprintf(stderr, "[fight flip=%u turn=%u camera=%d", flip, rd32(rd32(A_BTL) + BTL_TURN), camera);
    for (i = 0; i < n; i++) {
        const uint32_t unit = rd32(actions[i] + ACTION_UNIT), target = rd32(actions[i] + 0x38u), other = target != 0 ? rd32(target + ACTION_UNIT) : 0;

        fprintf(stderr, " %d:%d", unit != 0 ? rd16s(unit + 0xa4u) : -1, rd16s(actions[i] + ACTION_STATE));
        if (rd16s(actions[i] + ACTION_STATE) > 1) {
            fprintf(stderr, "(command %d/%d at %d: hit %d/%d, hp %d)", rd16s(actions[i] + 0x6cu), rd16s(actions[i] + 0x6eu), other != 0 ? rd16s(other + 0xa4u) : -1,
                    rd16s(actions[i] + 0xccu), rd16s(actions[i] + 0xceu), (int)rd32(actions[i] + 0xe0u));
        }
    }
    fprintf(stderr, "]\n");
}

static void stateLog(const State *s)
{
    static int have;
    static int lastSig[28];
    int sig[28], i, changed = 0;

    sig[0] = (int)s->major; sig[1] = (int)s->minor; sig[2] = s->control; sig[3] = s->padfree; sig[4] = s->event_type; sig[5] = s->msg_open; sig[6] = s->choice;
    sig[7] = s->choice_cursor; sig[8] = s->town_state; sig[9] = s->town_sel; sig[10] = s->in_battle; sig[11] = s->bcm_state; sig[12] = s->in_locked | (s->ia_locked << 1) | (s->obj_scr << 2);
    sig[13] = s->nmsg; sig[14] = (int)(s->mgr != 0); sig[15] = s->battle_task | (s->camp_task << 1);
    sig[16] = s->op_mode; sig[17] = s->op_sel; sig[18] = s->msg_ready | (s->choice_ready << 1) | (s->prompt << 2) | (s->npc << 3) | (s->tgt << 4) | (s->opening << 8); sig[19] = s->bcm_flags | (s->op_ready << 8) | ((int)s->bact_states << 12);
    sig[20] = s->bw_state | (s->bw_sub << 4) | (s->bw_wheel << 8) | (s->ui_ready << 12); sig[21] = s->bw_row | (s->bw_item << 8) | (s->bw_pers << 16); sig[22] = s->turn_char; sig[23] = s->tgt_char;
    sig[24] = 0; sig[25] = 0; sig[26] = s->bw_rowid; sig[27] = s->bw_itemid ^ (s->bw_persid << 16);
    for (i = 0; i < 28; i++) {
        if (!have || sig[i] != lastSig[i]) {
            changed = 1;
        }
    }
    fightLog(s->flip);
    if (changed) {
        fprintf(stderr, "[state ");
        describeState(stderr, s);
        fprintf(stderr, "]\n");
        memcpy(lastSig, sig, sizeof sig);
        have = 1;
    }
    if (sStateLog >= 3 && sNEnemy > 0) {
        static unsigned lastE;
        unsigned sig = 0;
        int k;

        for (k = 0; k < sNEnemy; k++) {
            sig = sig * 31u + (unsigned)(int)sEnemy[k].p[0] + 7u * (unsigned)(int)sEnemy[k].p[2] + (unsigned)sEnemy[k].alive;
        }
        if (sig != lastE && s->flip % 30u == 0) {
            lastE = sig;
            fprintf(stderr, "[enemies flip=%u n=%d]", s->flip, sNEnemy);
            for (k = 0; k < sNEnemy; k++) {
                fprintf(stderr, " %d:%s%d(%d,%d,%d)", k, sEnemy[k].alive ? "a" : "x", sEnemy[k].grp, (int)sEnemy[k].p[0], (int)sEnemy[k].p[1], (int)sEnemy[k].p[2]);
            }
            fprintf(stderr, "\n");
        }
    }
    if (sStateLog >= 2) {
        static int lastMes[16 * 8], lastN = -1;
        int mes[16 * 8], k;

        for (k = 0; k < 16; k++) {
            mes[k * 8 + 0] = (int)sMes[k].flags; mes[k * 8 + 1] = sMes[k].row; mes[k * 8 + 2] = sMes[k].sel; mes[k * 8 + 3] = sMes[k].cur;
            mes[k * 8 + 4] = sMes[k].cnt; mes[k * 8 + 5] = sMes[k].box0 != 0; mes[k * 8 + 6] = sMes[k].handle; mes[k * 8 + 7] = (int)sMes[k].obj;
        }
        if (k > 0 && (lastN != s->nmsg || memcmp(mes, lastMes, (size_t)(s->nmsg * 8) * sizeof(int)) != 0)) {
            fprintf(stderr, "[mes flip=%u n=%d]", s->flip, s->nmsg);
            for (k = 0; k < s->nmsg; k++) {
                if (sMes[k].flags == 0 && sMes[k].row == 0 && sMes[k].sel == 0 && sMes[k].box0 == 0) {
                    continue;   /* an idle handle */
                }
                fprintf(stderr, " {h%d obj=%x flags=%x row=%d sel=%d cur=%d cnt=%d box=%d}", sMes[k].handle, (unsigned)sMes[k].obj, (unsigned)sMes[k].flags, sMes[k].row, sMes[k].sel,
                        sMes[k].cur, sMes[k].cnt, sMes[k].box0 != 0);
            }
            fprintf(stderr, "\n");
            memcpy(lastMes, mes, sizeof mes);
            lastN = s->nmsg;
        }
        /* the task list: names that appeared or went away */
        {
            int a, b;

            for (a = 0; a < sNTasks; a++) {
                for (b = 0; b < sNOldTasks; b++) {
                    if (sOldTasks[b].addr == sTasks[a].addr && strcmp(sOldTasks[b].name, sTasks[a].name) == 0) {
                        break;
                    }
                }
                if (b == sNOldTasks) {
                    fprintf(stderr, "[task flip=%u +%s]\n", s->flip, sTasks[a].name);
                }
            }
            for (b = 0; b < sNOldTasks; b++) {
                for (a = 0; a < sNTasks; a++) {
                    if (sOldTasks[b].addr == sTasks[a].addr && strcmp(sOldTasks[b].name, sTasks[a].name) == 0) {
                        break;
                    }
                }
                if (a == sNTasks) {
                    fprintf(stderr, "[task flip=%u -%s]\n", s->flip, sOldTasks[b].name);
                }
            }
            memcpy(sOldTasks, sTasks, sizeof(sTasks[0]) * (size_t)sNTasks);
            sNOldTasks = sNTasks;
        }
    }
}

/* ---- the executor ---- */
static unsigned sLastFlip;
static int sHaveFlip;
static uint16_t sOut;
static int sDone;
static unsigned sStartFlip;
static int sShotPending;
static unsigned sShotFlip;

static void stepOk(const Step *st, const State *s, unsigned waited)
{
    if (sStepLog) {
        fprintf(stderr, "[input_script] line %d ok flip=%u waited=%u: %s\n", st->line, s->flip, waited, st->text);
    }
}

static struct {
    int id;                      /* the movie of the last `movie` step, -1 when it is over */
    int first, last;             /* frame numbers, -1 before the first picture */
    unsigned begun, start, end;  /* flips: asked for, first picture, last new picture */
    int skipped, held;           /* frame numbers left out, flips without a new picture before the last one */
    int wait;
    char shot[200];              /* a `shot` was asked for in the flip before */
} sMovie = { .id = -1 };

static void doShot(const Step *st, const State *s)
{
    const char *pat = getenv("P4PC_CAPTURE_PNG");
    char path[600];
    const char *slash;
    size_t dir;

    if (pat == NULL || pat[0] == '\0') {
        pat = "shot_%d.png";
    }
    slash = strrchr(pat, '/');
    if (slash == NULL) {
        slash = strrchr(pat, '\\');
    }
    dir = slash != NULL ? (size_t)(slash - pat) + 1 : 0;
    snprintf(path, sizeof path, "%.*sshot_%s.png", (int)dir, pat, st->text);
    p4gl_context_capture_next(path);
    if (sMovie.id >= 0) {
        snprintf(sMovie.shot, sizeof sMovie.shot, "%s", st->text);
    }
    sShotPending = 1;
    sShotFlip = s->flip;
}

/* goto: the steps from `pc` on run again (their run state is cleared) */
static void jumpTo(int pc)
{
    int k;

    sMark = sSeq;
    sPc = pc;
    for (k = pc; k < sNSteps; k++) {
        sSteps[k].begun = 0;
    }
}

static void wr8(uint32_t a, int v) { *(volatile uint8_t *)P4_G2H(a) = (uint8_t)v; }
static void wr16(uint32_t a, int v)
{
    const uint16_t h = (uint16_t)v;

    memcpy(P4_G2H(a), &h, 2);
}

static void setCalendar(const SceneRequest *r)
{
    const uint32_t hud = findTask("H_DayPartsDraw");
    const uint32_t evening = A_FLAGS + 4u * (FLAG_EVENING / 32), bit = 1u << (FLAG_EVENING % 32);

    if (r->day >= 0) {
        wr16(A_DAY, r->day);
    }
    if (r->time >= 0) {
        wr8(A_DAY + 2u, r->time);
        wr32(evening, r->time == 6 ? rd32(evening) | bit : rd32(evening) & ~bit);
    }
    if (hud != 0) {   /* CalendarDayPartsWork: month, day, time */
        const uint32_t w = rd32(hud + 0x3cu);
        int month, day;

        calendar_month_day(datGetDaysSinceApr5(), &month, &day);
        wr32(w + 0x18u, (uint32_t)month);
        wr32(w + 0x1cu, (uint32_t)day);
        wr32(w + 0x20u, datGetTime());
    }
}

/* What the game's script commands CALL_EVENT, CALL_LINK_EVENT, CHANGE_FIELD and CHANGE_DUNGEON_FLOOR do (k_dungeon.c), by writes alone, so that it also works on the
 * original in PCSX2: adminiChangeSeq's words, with the request in memory of ours. The game copies the request when it takes it and would free the
 * memory at the next change, so sceneStep takes the pointer back at once. */
static void requestScene(const SceneRequest *r, uint32_t w)
{
    static uint8_t *request;   /* the game reads it by its guest address */

    if (request == NULL && (request = p4_guest_stack_alloc(SCENE_REQUEST_SIZE)) == NULL) {
        die("no guest memory for the request of a scene");
    }
    memset(request, 0, SCENE_REQUEST_SIZE);
    if (r->seq == SEQ_EVENT) {
        const uint32_t event[3] = { (uint32_t)r->major, (uint32_t)r->minor, (uint32_t)r->sub };

        memcpy(request + 0xc, event, sizeof event);
        wr16(A_SLBLOCK, r->link);
    } else if (r->seq == SEQ_DUNGEON) {
        const uint32_t floor[2] = { (uint32_t)r->major, (uint32_t)r->sub };

        memcpy(request, floor, sizeof floor);
    } else {
        const uint16_t area[3] = { (uint16_t)r->major, (uint16_t)r->minor, (uint16_t)r->sub };

        memcpy(request, area, sizeof area);
    }
    wr32(w + 0x1cu, P4_H2G(request));
    wr8(w + 0x20u, r->seq == SEQ_DUNGEON ? DUNGEON_REQUEST_SIZE : SCENE_REQUEST_SIZE);
    wr8(w + 0x21u, 1);
    wr8(w + 9u, r->seq);
    wr32(w, (rd32(w) & ~0x1000cu) | 1u);
}

/* Why the scene does not run yet, by the state of the field root (FldRootWork.state, k_field.c; -1: there is no root). */
static const char *sceneWaits(const SceneRequest *r, int state)
{
    static const char *const waits[] = {
        "the event's file (is there such an event?)",
        "the sounds and effects",
        "the area's files",
        "the area's script",
        "the script that runs before the area loads",
        "the area's models and tables",
        "the script that runs when the area has loaded",
        "the models of the party, or for an event also flag 5136 to clear or the hold on the fade",
        "the area's script of the party",
        "the area's script of the party",
        "the Shadows, the supporter or the fade",
        "the fade",
        "nothing: an area is on screen",
        "nothing: an area is on screen",
        "the end of an event",
        "the party after an event",
        "the script after an event",
        "the fade to the next scene",
        "nothing: it has stopped",
    };
    static char why[200];
    const char *what = state < 0 ? "the scene has no field root" : state < (int)(sizeof waits / sizeof waits[0]) ? waits[state] : "an unknown state";

    snprintf(why, sizeof why, "TIMEOUT: the %s did not start: field root state %d, waits for: %s", r->seq == SEQ_EVENT ? "event" : r->seq == SEQ_DUNGEON ? "floor" : "area", state, what);
    return why;
}

/* The field root starts the area's script four times (k_field.c). The last time, when the fade-in has ended, is the one that starts events: with no
 * script to be found then, it goes on to the hero's control. The game frees the script later, so it comes back. */
static void silenceArea(int state)
{
    static uint32_t script;
    const uint32_t at = P4_H2G(K_Field_Get()) + FIELD_SCRIPT_COPY;

    if (state == ROOT_START_FIELD_SCRIPT) {
        if (rd32(at) != 0) {
            script = rd32(at);
            wr32(at, 0);
        }
    } else if (script != 0) {
        wr32(at, script);
        script = 0;
    }
}

/* One flip of `event`, `area` or `floor`: NULL when the scene has started, else what it waits for. */
static const char *sceneStep(Step *st, const State *s)
{
    static uint32_t payload;
    static int payload_size;
    SceneRequest *r = &st->scene;
    const uint32_t w = sequenceWork();
    uint32_t root;
    int state;

    if (s->flip == st->t0) {
        r->phase = 0;
        st->stable_count = 0;
    }
    if (r->phase == 0) {
        const int quiet = w != 0 && rd8s(w + 9u) == -1 && (rd32(w) & 1u) == 0 && datGetFlag(FLAG_CALENDAR_BUSY) == 0 && (s->control || sequenceIdle());

        st->stable_count = quiet ? st->stable_count + 1 : 0;
        if (st->stable_count < 10) {
            return "TIMEOUT: the game is not at rest: the hero has no control and a scene runs";
        }
        payload = rd32(w + 0x1cu);
        payload_size = rd8s(w + 0x20u);
        setCalendar(r);
        requestScene(r, w);
        r->phase = 1;
        return "";
    }
    if (r->phase == 1) {
        if (rd8s(w + 8u) != r->seq || rd8s(w + 9u) != -1) {
            return "TIMEOUT: the game did not take the request";
        }
        wr32(w + 0x1cu, payload);
        wr8(w + 0x20u, payload_size);
        r->phase = 2;
    }
    root = findTask("field root");
    state = root != 0 ? (int)rd32(rd32(root + 0x3cu)) : -1;   /* FldRootWork.state */
    if (r->silent) {
        silenceArea(state);
    }
    if (r->seq == SEQ_EVENT ? state == 14 && findTask(EVENT_VIEWER) != 0
        : r->seq == SEQ_DUNGEON ? state >= 12 && state <= 13 && (int)K_FldDungeon_GetCurrentFloor() == r->major
                                : state >= 12 && state <= 13 && (int)s->major == r->major && (int)s->minor == r->minor) {
        return NULL;
    }
    return sceneWaits(r, state);
}

/* Follows the movie at each flip: the frame number that each picture shows, and at the end what was played. */
static void followMovie(unsigned flip)
{
    const uint32_t w = sMovie.id >= 0 ? moviePlayer() : 0;
    int frame;

    if (w == 0) {
        return;
    }
    frame = (int)rd32(w + MOVIE_FRAME);
    if (sMovie.shot[0] != '\0') {
        fprintf(stderr, "[input_script] log: flip=%u picture %s shows movie frame %d\n", flip, sMovie.shot, frame);
        sMovie.shot[0] = '\0';
    }
    if (frame >= 0 && sMovie.first < 0) {
        sMovie.first = sMovie.last = frame;
        sMovie.start = sMovie.end = flip;
    } else if (frame > sMovie.last) {
        sMovie.skipped += frame - sMovie.last - 1;
        sMovie.held += sMovie.wait;
        sMovie.wait = 0;
        sMovie.last = frame;
        sMovie.end = flip;
    } else if (sMovie.first >= 0) {
        sMovie.wait++;
    }
    if (movieOver()) {
        fprintf(stderr, "[input_script] log: flip=%u movie %d over: frames %d to %d, first after %u flips, played %u flips, %d skipped, %d held, %u flips to the end\n",
                flip, sMovie.id, sMovie.first, sMovie.last, sMovie.start - sMovie.begun, sMovie.end - sMovie.start, sMovie.skipped, sMovie.held, flip - sMovie.end);
        sMovie.id = -1;
    }
}

/* One flip of `movie`: NULL when its first picture is out, else what it waits for. What the script command CALL_MOVIE does (H_SfdPlayCmd_CALL_MOVIE), by writes alone. */
static const char *movieStep(Step *st, const State *s)
{
    const uint32_t w = moviePlayer();

    if (s->flip == st->t0) {
        st->stable_count = 0;
        st->n2 = 0;
    }
    if (st->n2 == 0) {
        const uint32_t seq = sequenceWork();
        const int quiet = movieOver() && seq != 0 && rd8s(seq + 9u) == -1 && (s->control || sequenceIdle());

        st->stable_count = quiet ? st->stable_count + 1 : 0;
        if (st->stable_count < 10) {
            return "TIMEOUT: the game is not at rest: no idle movie player, or the hero has no control and a scene runs";
        }
        memset(&sMovie, 0, sizeof sMovie);
        sMovie.id = st->n1;
        sMovie.first = sMovie.last = -1;
        sMovie.begun = s->flip;
        wr16(w + MOVIE_ID, st->n1);
        wr16(w + MOVIE_TIMER, 0);
        wr32(w + MOVIE_FADE_OUT, 0);
        wr32(w + MOVIE_FADE_IN, 0);
        wr32(w + MOVIE_FLAGS, 0);
        wr32(w + MOVIE_FRAME, 0xffffffffu);
        wr16(w + MOVIE_STATE, 2);
        st->n2 = 1;
        return "";
    }
    if (movieOver()) {
        return "TIMEOUT: the movie ended before its first picture (is there such a file?)";
    }
    return (int)rd32(w + MOVIE_FRAME) >= 0 ? NULL : "TIMEOUT: the movie has no picture yet: it waits for the fade, or for the disc";
}

static uint32_t sSoundPack;   /* the HCdvd of the last `pack`: its lines play from its memory */

/* The first file of a loaded pack whose name ends in `suffix`, or 0. A file without a pack around it is one itself. */
static uint32_t findInPack(uint32_t request, const char *suffix)
{
    const uint32_t memory = rd32(request + FILE_MEMORY), end = memory + rd32(request + FILE_SIZE);
    const size_t k = strlen(suffix);
    uint32_t at = memory;

    while (at + PACK_HEADER <= end) {
        const char *name = (const char *)P4_G2H(at);
        const size_t n = strnlen(name, PACK_HEADER - 4u);

        if (n == 0) {
            return 0;
        }
        if (n > k && strcasecmp(name + n - k, suffix) == 0) {
            return at + PACK_HEADER;
        }
        at += PACK_HEADER + (rd32(at + PACK_HEADER - 4u) + 63u) / 64u * 64u;
    }
    return 0;
}

/* The HD, BD and SQ of a skill's or an enemy's sounds go to the bank slot of a fight (mdlCueOwnerSetData). */
static int loadBank(uint32_t request)
{
    uint32_t at = findInPack(request, ".se"), a[SOUND_CALL_ARGS] = { SOUND_BANK_SLOT };
    int i;

    at = at != 0 ? at : rd32(request + FILE_MEMORY);
    for (i = 0; i < 3; i++) {
        const uint32_t size = rd32(at + PACK_HEADER - 4u);

        a[1 + 2 * i] = at + PACK_HEADER;
        a[2 + 2 * i] = size;
        at += PACK_HEADER + (size + 63u) / 64u * 64u;
    }
    if (strstr((const char *)P4_G2H(a[1] - PACK_HEADER), ".hd") == NULL) {
        return 0;
    }
    p4pc_sound_call(SOUND_CALL_BANK, a, "");
    return 1;
}

#define SOUND_ASKED 9                /* a phase: the last call is out. The original takes one call a flip */
#define CALL(function, ...) p4pc_sound_call(function, (const uint32_t[SOUND_CALL_ARGS]){ __VA_ARGS__ }, st->text)

/* `sound bank` and `sound pack`: a file comes in, and a bank goes on to the sound memory. */
static const char *loadSounds(Step *st)
{
    if (st->phase == 0) {
        if (st->sound == SOUND_PACK && sSoundPack != 0) {
            CALL(SOUND_CALL_FREE, sSoundPack);
            sSoundPack = 0;
            return "";
        }
        CALL(SOUND_CALL_LOAD, SOUND_CALL_TEXT);
        st->phase = 1;
    } else if (st->phase == 1) {
        st->work = p4pc_sound_result();
        st->phase = 2;
    } else if (st->phase == 2) {
        if (rd32(st->work + FILE_STATE) == FILE_LOADED) {
            if (st->sound == SOUND_PACK) {
                sSoundPack = st->work;
                return NULL;
            }
            if (!loadBank(st->work)) {
                return "TIMEOUT: the file has no bank";
            }
            st->phase = 3;
        }
    } else if (st->phase == 3) {
        CALL(SOUND_CALL_BANK_DONE, SOUND_BANK_SLOT);
        st->phase = 4;
    } else if (p4pc_sound_result() != 0) {
        CALL(SOUND_CALL_FREE, st->work);
        st->phase = SOUND_ASKED;
    } else {
        st->phase = 3;
    }
    return "TIMEOUT: the file is not loaded";
}

/* One flip of `sound`: NULL when the sound has been asked for, or what is loaded is there; else what it waits for. */
static const char *soundStep(Step *st, const State *s)
{
    const uint32_t one = (uint32_t)st->n1, two = (uint32_t)st->n2, three = (uint32_t)st->n3;

    if (s->flip == st->t0) {
        st->phase = 0;
    }
    if (st->phase == SOUND_ASKED) {
        return NULL;
    }
    switch (st->sound) {
    case SOUND_BGM: CALL(SOUND_CALL_BGM, one); break;
    case SOUND_AMBIENCE: CALL(SOUND_CALL_BGM_FILE, SOUND_CHANNEL_BATTLE, SOUND_CALL_TEXT); break;
    case SOUND_FILE: CALL(SOUND_CALL_FILE, SOUND_CHANNEL_EVENT, SOUND_CALL_TEXT); break;
    case SOUND_VOICE: CALL(SOUND_CALL_MEMBER, SOUND_PARTITION, SOUND_CHANNEL_VOICE, one); break;
    case SOUND_CUE: CALL(SOUND_CALL_CUE, one, SOUND_CUE_SLOT, two, three); break;
    case SOUND_STOP: CALL(SOUND_CALL_STOP, one); break;
    case SOUND_LINE: {
        const uint32_t lines = sSoundPack != 0 ? findInPack(sSoundPack, ".acx") : 0;

        if (lines == 0) {
            return "TIMEOUT: no pack with lines is loaded";
        }
        CALL(SOUND_CALL_MEMORY, SOUND_CHANNEL_BATTLE, lines, one);
        break;
    }
    case SOUND_ARCHIVE:
        if (st->phase == 0) {
            CALL(SOUND_CALL_ARCHIVE, 0, SOUND_PARTITION, 0, 2, one, two);
            st->phase = 1;
            return "TIMEOUT: the archive is not loaded";
        }
        if (st->phase == 1) {
            st->work = p4pc_sound_result();
            st->phase = 2;
        } else if (p4pc_sound_result() != 0) {
            return NULL;
        }
        CALL(SOUND_CALL_ARCHIVE_DONE, st->work);
        return "TIMEOUT: the archive is not loaded";
    default:
        return loadSounds(st);
    }
    st->phase = SOUND_ASKED;
    return "";
}
#undef CALL

/* a timeout (or a false assert) of a step with `else=LABEL` goes there instead of failing: an adaptive route (retry a fight, try the next facing) */
#define TIMEOUT_ELSE(why) {                                                                                                  \
        if (st->elsepc >= 0) {                                                                                               \
            fprintf(stderr, "[input_script] line %d %s -> else %s: %s\n", st->line, why, st->elsename, st->text);          \
            jumpTo(st->elsepc);                                                                                              \
            continue;                                                                                                        \
        }                                                                                                                    \
        fail(st, s, why);                                                                                                    \
    }

static int sFoeHpKept, sPartyHpKept;   /* `foehp N keep`, `partyhp N keep`: 0 for none */

/* Sets the HP of each unit of one of the battle's two lists, but a fallen member stays down. */
static int setUnitsHp(uint32_t list, int hp, int units)
{
    uint32_t u = rd32(rd32(A_BTL) + list);
    int i, n = 0;

    for (i = 0; u != 0 && i < 8; i++, u = rd32(u + 0xa34u)) {
        const uint32_t d = rd32(u + 0xa2cu);

        if (d != 0 && unitMeant(u, units) && (list == 0x158 || (rd32(d + 0xcu) & 0x80000u) == 0)) {
            wr32(d + 8u, (rd32(d + 8u) & 0xffff0000u) | ((uint32_t)hp & 0xffffu));
            n++;
        }
    }
    return n;
}

/* The ailments of the units of a list become `mask` (UNIT_BADSTATUS_*), as datCalcSetBadStatus sets them. */
static int setUnitsAilment(uint32_t list, uint32_t mask, int units)
{
    uint32_t u = rd32(rd32(A_BTL) + list);
    int i, n = 0;

    for (i = 0; u != 0 && i < 8; i++, u = rd32(u + 0xa34u)) {
        const uint32_t d = rd32(u + 0xa2cu);

        if (d != 0 && unitMeant(u, units) && (rd32(d + 0xcu) & 0x80000u) == 0) {
            wr32(d + 0xcu, (rd32(d + 0xcu) & 0xfff00000u) | mask);
            n++;
        }
    }
    return n;
}

/* The last skill of the Persona that a member of the party uses becomes `skill`: a passive one gives the member its affinity. `member` 0: all in the fight. */
static int setPartySkill(int member, int skill)
{
    const uint16_t last = (uint16_t)skill;
    uint32_t u = rd32(rd32(A_BTL) + 0x150u);
    int i, n = 0;

    for (i = 0; u != 0 && i < 8; i++, u = rd32(u + 0xa34u)) {
        const int id = rd16s(u + 0xa4u);

        if (id > 0 && id < PARTY_IDS && (member == 0 || member == id)) {
            const uint32_t persona = id == 1 ? A_HEROPERSONA + 4u + 0x34u * (uint32_t)rd16s(A_HEROPERSONA) : A_PCS + 0x364u * (uint32_t)id + PC_PERSONA;

            memcpy(P4_G2H(persona + PERSONA_LAST_SKILL), &last, 2);
            n++;
        }
    }
    return n;
}

/* `tactic N`: the choice of the battle menu for every living companion. For Assign Target (7) the menu also stores whom: here the enemy that stands first. */
static int setTactics(int tactic)
{
    uint32_t actions[MAX_ACTIONS], foe = 0;
    const int n = listActions(actions);
    int i, set = 0;

    for (i = 0; i < n; i++) {
        const uint32_t unit = rd32(actions[i] + ACTION_UNIT), d = unit != 0 ? rd32(unit + 0xa2cu) : 0;

        if (d != 0 && whoActs(actions[i]) == WHO_FOE && (rd32(d + 0xcu) & 0x80000u) == 0) {
            foe = actions[i];   /* the list starts with the newest */
        }
    }
    for (i = 0; i < n; i++) {
        const uint32_t unit = rd32(actions[i] + ACTION_UNIT), d = unit != 0 ? rd32(unit + 0xa2cu) : 0;

        if (d == 0 || whoActs(actions[i]) != WHO_ALLY || (rd32(d + 0xcu) & 0x80000u) != 0) {
            continue;
        }
        wr8(d + 0x10u, tactic);
        if (tactic == 7 && foe != 0) {
            memcpy(P4_G2H(actions[i] + ACTION_TARGET_UID), P4_G2H(foe), 8);
        }
        set++;
    }
    return set;
}

/* `actlog 1`: when a unit's action ends, a line with its turn, the unit, its tactic, the command (BtlCommandId, skill, item), the targets, and then every unit of
 * the fight: HP/SP/ailments. A unit is its character's number and its place in the fight (f12:4), so a line is the same text on the port and on the original. */
static int sActLog;
static struct { uint32_t action; int command, skill, item, targets[12], n; } sActing[MAX_ACTIONS];

static void printUnit(uint32_t action, int place)
{
    fprintf(stderr, " %c%d:%d", whoActs(action) == WHO_FOE ? 'f' : 'p', rd16s(rd32(action + ACTION_UNIT) + 0xa4u), place);
}

static void logActions(void)
{
    uint32_t actions[MAX_ACTIONS];
    const int n = listActions(actions);
    int i, k, m;

    for (i = 0; i < n; i++) {
        const uint32_t a = actions[i], unit = rd32(a + ACTION_UNIT);
        const int place = n - 1 - i, state = rd16s(a + ACTION_STATE);

        if (unit == 0) {
            continue;
        }
        if (state > ACTION_STANDBY && state < ACTION_END) {
            if (sActing[place].action != a) {
                memset(&sActing[place], 0, sizeof sActing[place]);
                sActing[place].action = a;
            }
            if (state >= ACTION_READY) {
                sActing[place].command = rd16s(a + ACTION_COMMAND);
                sActing[place].skill = rd16s(a + ACTION_COMMAND + 2u) & 0xffff;
                sActing[place].item = rd16s(a + ACTION_COMMAND + 4u) & 0xffff;
                sActing[place].n = 0;
                for (k = 0; k < rd16s(a + ACTION_TARGET_COUNT) && k < 12; k++) {
                    for (m = 0; m < n; m++) {
                        if (actions[m] == rd32(a + ACTION_TARGETS + 4u * (unsigned)k)) {
                            sActing[place].targets[sActing[place].n++] = m;
                        }
                    }
                }
            }
            continue;
        }
        if (sActing[place].action != a) {
            continue;
        }
        sActing[place].action = 0;
        fprintf(stderr, "[input_script] act %u", rd32(rd32(A_BTL) + BTL_TURN));
        printUnit(a, place);
        fprintf(stderr, " tactic %d command %d skill %x item %x to", rd8s(rd32(unit + 0xa2cu) + 0x10u), sActing[place].command, sActing[place].skill, sActing[place].item);
        for (k = 0; k < sActing[place].n; k++) {
            printUnit(actions[sActing[place].targets[k]], n - 1 - sActing[place].targets[k]);
        }
        fprintf(stderr, " |");
        for (m = n - 1; m >= 0; m--) {
            const uint32_t u = rd32(actions[m] + ACTION_UNIT), d = u != 0 ? rd32(u + 0xa2cu) : 0;

            if (d != 0) {
                printUnit(actions[m], n - 1 - m);
                fprintf(stderr, "=%d/%d/%x", rd16s(d + 8u), rd16s(d + 0xau), rd32(d + 0xcu));
            }
        }
        fprintf(stderr, "\n");
    }
}

/* The game's own gate of a model and of its shadow (k_sceneDraw.c, k_shadow.c). Each flip, as every new scene makes its models visible. */
static int sPeopleHidden;
static void hidePeople(void)
{
    static const uint32_t types[] = { RESRC_MODELCHAR, RESRC_MODELNPC };
    const uint32_t scene = rd32(A_MTSCENE), manager = scene != 0 ? rd32(scene + 8u) : 0;

    if (manager == 0) {
        return;
    }
    for (unsigned i = 0; i < sizeof types / sizeof types[0]; i++) {
        for (uint32_t model = rd32(manager + 4u * types[i]); model != 0; model = rd32(model + RESRC_NEXT)) {
            wr32(model + RESRC_FLAGS, rd32(model + RESRC_FLAGS) & ~RESRC_VISIBLE);
        }
    }
}

/* A step that lasts `until script_over=N` or `script_stops=N` presses nothing in the N flips that tell the end of the script from a pause in it. */
static int scriptRests(const Step *st, unsigned flip)
{
    return (st->cond[0].kind == C_SCRIPTSTOPS || st->cond[0].kind == C_SCRIPTOVER) && sScriptOver != flip;
}

/* P4PC_SCRIPT_HEAP_LOG=1: the heap of H_Malloc (h_malloc.c), that holds the scripts, their messages and the task records. A line at each `state back`, at each new area
 * and at each new day: the bytes and blocks in use, the largest gap, and the most bytes in use since the last line. =2 adds the blocks, counted by size and first words. */
#define A_HEAP_TABLE 0x007ce04cu    /* gHeapAllocs: {address, size} by HEAP_SLOTS, and the blocks follow it. The word before it: the heap's end */
#define HEAP_SLOTS 500u

typedef struct { uint32_t at, size; } HeapBlock;
static int sHeapLog = -1;
static uint32_t sHeapPeak, sHeapPeakBlocks;

static int heapByAddress(const void *a, const void *b)
{
    const uint32_t x = ((const HeapBlock *)a)->at, y = ((const HeapBlock *)b)->at;

    return x < y ? -1 : x > y;
}

static uint32_t heapBlocks(HeapBlock *blocks, uint32_t *used)
{
    const uint32_t table = rd32(A_HEAP_TABLE);
    uint32_t count = 0;

    *used = 0;
    for (uint32_t i = 0; table != 0 && i < HEAP_SLOTS; i++) {
        const HeapBlock block = { rd32(table + 8u * i), rd32(table + 8u * i + 4u) };

        if (block.size != 0) {
            blocks[count++] = block;
            *used += block.size;
        }
    }
    return count;
}

static void heapGroups(const HeapBlock *blocks, uint32_t count)
{
    uint8_t seen[HEAP_SLOTS] = { 0 };

    for (uint32_t i = 0; i < count; i++) {
        uint32_t same = 0;
        char head[17] = { 0 };

        if (seen[i]) {
            continue;
        }
        for (uint32_t k = i; k < count; k++) {
            if (blocks[k].size == blocks[i].size && memcmp(P4_G2H(blocks[k].at), P4_G2H(blocks[i].at), 16) == 0) {
                seen[k] = 1;
                same++;
            }
        }
        memcpy(head, P4_G2H(blocks[i].at), 16);
        for (int k = 0; k < 16; k++) {
            head[k] = head[k] >= ' ' && head[k] <= '~' ? head[k] : '.';
        }
        fprintf(stderr, "[heap]   %u x %u %s\n", same, blocks[i].size, head);
    }
}

static void heapLine(const char *when, unsigned flip)
{
    HeapBlock blocks[HEAP_SLOTS];
    uint32_t used, gap = 0;
    const uint32_t count = heapBlocks(blocks, &used), end = rd32(A_HEAP_TABLE - 4u);
    uint32_t from = rd32(A_HEAP_TABLE) + 8u * HEAP_SLOTS;

    qsort(blocks, count, sizeof blocks[0], heapByAddress);
    for (uint32_t i = 0; i <= count; i++) {
        const uint32_t to = i < count ? blocks[i].at : end;

        gap = to > from && to - from > gap ? to - from : gap;
        from = i < count ? blocks[i].at + blocks[i].size : from;
    }
    fprintf(stderr, "[heap] flip=%u day=%d %s: %u bytes in %u blocks, largest gap %u, peak %u bytes, %u blocks\n", flip, datGetDaysSinceApr5(), when, used, count, gap,
            sHeapPeak, sHeapPeakBlocks);
    if (sHeapLog > 1) {
        heapGroups(blocks, count);
    }
    sHeapPeak = used;
    sHeapPeakBlocks = count;
}

static void heapWatch(const State *s, unsigned flip)
{
    static uint32_t area;
    static int day = -1;
    HeapBlock blocks[HEAP_SLOTS];
    uint32_t used, count;

    if (sHeapLog < 0) {
        const char *v = getenv("P4PC_SCRIPT_HEAP_LOG");

        sHeapLog = v != NULL ? atoi(v) : 0;
    }
    if (sHeapLog <= 0) {
        return;
    }
    count = heapBlocks(blocks, &used);
    sHeapPeak = used > sHeapPeak ? used : sHeapPeak;
    sHeapPeakBlocks = count > sHeapPeakBlocks ? count : sHeapPeakBlocks;
    if (s->mgr != 0 && (area != (s->major << 16 | s->minor) || day != datGetDaysSinceApr5())) {
        char when[32];

        area = s->major << 16 | s->minor;
        day = datGetDaysSinceApr5();
        snprintf(when, sizeof when, "area f%03u_%03u", (unsigned)s->major, (unsigned)s->minor);
        heapLine(when, flip);
    }
}

static void run(const State *s)
{
    static uint32_t logged;
    static int message;
    int guard;
    unsigned flip = s->flip;

    if (sRngKept != 0) {
        keepRng();
    }
    followMovie(flip);
    if (!s->control && !sequenceIdle()) {
        sScriptOver = flip;
    }
    if (!p4pc_script_at_menu()) {
        sScriptMenu = flip;
    }
    if (logged != p4pc_script_trace_state.logged || (s->msg_ready && !message)) {
        sScriptNews = flip;
    }
    logged = p4pc_script_trace_state.logged;
    message = s->msg_ready;
    if (sActLog) {
        logActions();
    }
    if (sPeopleHidden) {
        hidePeople();
    }
    if (rd32(A_BTL) == 0) {
        sFoeHpKept = sPartyHpKept = 0;
    } else {
        if (sFoeHpKept != 0) {
            setUnitsHp(0x158, sFoeHpKept, UNITS_ALL);
        }
        if (sPartyHpKept != 0) {
            setUnitsHp(0x150, sPartyHpKept, UNITS_ALL);
        }
    }

    for (guard = 0; guard < 256 && sPc < sNSteps; guard++) {
        Step *st = &sSteps[sPc];

        if (!st->begun) {
            st->begun = 1;
            st->t0 = flip;
            st->ms0 = SDL_GetTicks();
            st->camera = fightCamera();
            st->stable_count = 0;
            if (st->kind == S_NAV) {
                st->last_press = 0;
                st->navready = 0;
                st->navsig = -1;
            }
        }
        sStepMs = SDL_GetTicks() - st->ms0;
        sStepCamera = st->camera;
        switch (st->kind) {
        case S_WAIT:
        case S_ASSERT: {
            const int ok = condsTrue(st, s);

            if (st->kind == S_ASSERT) {
                if (!ok) {
                    TIMEOUT_ELSE("assertion false");
                }
                stepOk(st, s, 0);
                sPc++;
                continue;
            }
            st->stable_count = ok ? st->stable_count + 1 : 0;
            if (st->stable_count >= (unsigned)st->stable) {
                stepOk(st, s, flip - st->t0);
                sMark = sSeq;
                sPc++;
                continue;
            }
            if (st->timeout > 0 && flip - st->t0 > (unsigned)st->timeout) {
                TIMEOUT_ELSE("TIMEOUT");
            }
            return;
        }
        case S_PRESS: {
            const unsigned t = flip - st->t0;

            if (t == 0) {
                stepOk(st, s, 0);
            }
            if (t < (unsigned)st->n1) {
                sOut |= st->button;
            }
            if (t + 1 >= (unsigned)(st->n1 + st->n2)) {
                sPc++;
                return;   /* the next step starts on the next flip */
            }
            return;
        }
        case S_HOLD: {
            const unsigned t = flip - st->t0;

            if (t == 0) {
                stepOk(st, s, 0);
            }
            if (t < (unsigned)st->n1) {
                sOut |= st->button;
            }
            if (t + 1 >= (unsigned)st->n1) {
                sPc++;
                return;
            }
            return;
        }
        case S_HOLDUNTIL:
            if (condsTrue(st, s)) {
                stepOk(st, s, flip - st->t0);
                sMark = sSeq;
                sPc++;
                continue;
            }
            if (st->timeout > 0 && flip - st->t0 > (unsigned)st->timeout) {
                TIMEOUT_ELSE("TIMEOUT");
            }
            sOut |= st->button;
            return;
        case S_SPAM: {
            const unsigned t = flip - st->t0;
            const int ok = condsTrue(st, s);

            st->stable_count = ok ? st->stable_count + 1 : 0;
            if (st->stable_count >= (unsigned)st->stable) {
                stepOk(st, s, t);
                sMark = sSeq;
                sPc++;
                continue;
            }
            if (st->timeout > 0 && t > (unsigned)st->timeout) {
                TIMEOUT_ELSE("TIMEOUT");
            }
            if (!ok && !scriptRests(st, flip) && (t % (unsigned)st->n2) < (unsigned)st->n1) {
                sOut |= st->button;
            }
            return;
        }
        case S_NAV: {
            const unsigned t = flip - st->t0;
            const int ok = condsTrue(st, s);
            const int sig = s->bw_state | (s->bw_sub << 4) | (s->bw_wheel << 8) | (s->bw_row << 12) | (s->bw_item << 16) | (s->bw_pers << 20) | ((s->tgt_char & 0x3ff) << 22);

            st->stable_count = ok ? st->stable_count + 1 : 0;
            if (st->stable_count >= (unsigned)st->stable) {
                stepOk(st, s, t);
                sMark = sSeq;
                sPc++;
                continue;
            }
            if (st->timeout > 0 && t > (unsigned)st->timeout) {
                TIMEOUT_ELSE("TIMEOUT");
            }
            if (st->last_press != 0 && flip - st->last_press < (unsigned)st->n1) {
                sOut |= st->button;
                return;
            }
            if (ok) {
                return;
            }
            if (!s->ui_ready) {
                st->navready = 0;
                return;
            }
            st->navready++;
            if (st->navready >= 3 && (st->last_press == 0 || (flip - st->last_press >= (unsigned)st->n2 && (sig != st->navsig || flip - st->last_press >= 90u)))) {
                st->last_press = flip;
                st->navsig = sig;
                sOut |= st->button;
            }
            return;
        }
        case S_TALK: {
            const unsigned t = flip - st->t0;
            const int ok = condsTrue(st, s);

            if (t == 0) {
                forgetQuestions();
            } else if (!s->choice_ready) {
                closeQuestion();
            }
            st->stable_count = ok ? st->stable_count + 1 : 0;
            if (st->stable_count >= (unsigned)st->stable) {
                stepOk(st, s, t);
                sMark = sSeq;
                sPc++;
                continue;
            }
            if (st->timeout > 0 && t > (unsigned)st->timeout) {
                TIMEOUT_ELSE("TIMEOUT");
            }
            if (ok || scriptRests(st, flip) || (st->cond[0].kind == C_SCRIPTSTOPS && sScriptMenu != flip)) {
                return;
            }
            if ((st->n3 & 0x10000) != 0 && s->in_battle && s->ui_ready) {
                return;     /* nomenu: the battle menu takes input, the route's own presses are for it */
            }
            if ((st->n3 & 0xffff) != 0 && s->control) {
                sOut |= (uint16_t)(st->n3 & 0xffff);   /* talk hold=BTN: he walks that way while nothing else is going on */
            }
            /* st->t1 is the flip of the last press start (0 = none yet since the step began) */
            if (st->last_press != 0 && flip - st->last_press < (unsigned)st->n1) {
                sOut |= (uint16_t)(st->n4 != 0 ? st->n4 : st->button);
                return;
            }
            if ((s->msg_ready || s->choice_ready || ((st->n3 & 0xffff) != 0 && s->control && s->prompt)) && (st->last_press == 0 || flip - st->last_press >= 8u)) {
                st->n4 = st->pick != 0 && s->choice_ready ? pickButton(st) : st->button;
                st->last_press = flip;
                sOut |= (uint16_t)st->n4;
            } else if (flip - (st->last_press != 0 ? st->last_press : st->t0) >= (unsigned)st->n2) {
                st->last_press = flip;
                sOut |= st->button;
            }
            return;
        }
        case S_SLEEP:
            if (flip - st->t0 >= (unsigned)st->n1) {
                stepOk(st, s, flip - st->t0);
                sPc++;
                continue;
            }
            return;
        case S_TELEPORT:
            /* the hero's controller updates only while he moves: the nudge direction is held until the teleport has happened (the first update),
             * then for `post` more flips so that he turns to face that way (the hit boxes with mode 1 want that) */
            if (flip == st->t0) {   /* a member that never updates (not in this scene) must not keep an old teleport armed */
                float tp[3] = { st->f[0], st->f[1], st->f[2] };   /* st->f stays the step's own parameters (the target of X Y Z, or the off= of hit / enemy): a step that a goto runs again starts from them */

                if (st->hitid == -1) {
                    uint32_t b[3];
                    float p[3];
                    int k;

                    if (rd32(A_FLDTELE) != 1u) {
                        fail(st, s, "no Access Point on this floor (gFldDungeonTeleport.state != 1)");
                    }
                    for (k = 0; k < 3; k++) {
                        b[k] = rd32(A_FLDTELE + 4u + 0x100u + 4u * (uint32_t)k);
                        memcpy(&p[k], &b[k], 4);
                    }
                    tp[0] = p[0] + st->f[0];
                    tp[1] = p[1];
                    tp[2] = p[2] + st->f[2];
                    fprintf(stderr, "[input_script] teleport ap at (%d,%d,%d)\n", (int)tp[0], (int)tp[1], (int)tp[2]);
                } else if (st->hitid != 0) {
                    float p[3];

                    if (!findHit((uint32_t)st->hitid, p)) {
                        fail(st, s, "no such hit box in this scene");
                    }
                    tp[0] = p[0] + st->f[0];   /* off=X,Z: this far from the middle (the parse put it in f[0], f[2]) */
                    tp[1] = p[1];
                    tp[2] = p[2] + st->f[2];
                    fprintf(stderr, "[input_script] teleport hit %x at (%d,%d,%d)\n", (unsigned)st->hitid, (int)tp[0], (int)tp[1], (int)tp[2]);
                } else if (st->n2 != 0) {
                    int best = -1, k;
                    float bd = 1e30f;

                    for (k = 0; k < sNEnemy; k++) {
                        const float dx = sEnemy[k].p[0] - sHero[0], dz = sEnemy[k].p[2] - sHero[2], d = dx * dx + dz * dz;

                        if (st->n2 > 1 ? k == st->n2 - 2 : (sEnemy[k].alive && (st->maxgrp == 0 || sEnemy[k].grp <= st->maxgrp) && sEnemy[k].grp >= st->mingrp && d < bd)) {
                            best = k;
                            bd = d;
                        }
                    }
                    if (best < 0) {
                        fail(st, s, "no enemy in this field");
                    }
                    tp[0] = sEnemy[best].p[0] + st->f[0];
                    tp[1] = sEnemy[best].p[1];
                    tp[2] = sEnemy[best].p[2] + st->f[2];
                    fprintf(stderr, "[input_script] teleport enemy %d at (%d,%d,%d)\n", best, (int)tp[0], (int)tp[1], (int)tp[2]);
                }
                sTelePos[0] = tp[0];
                sTelePos[1] = tp[1];
                sTelePos[2] = tp[2];
                sTeleMask = 7;
                sTeleArmed = 1;
                sTeleMgr = s->mgr;
                sTeleField = (s->major << 16) | s->minor;
                st->last_press = 0;
            }
            if (!(sTeleMask & 1) && st->last_press == 0) {
                st->last_press = flip;
            }
            if (st->last_press != 0 && flip - st->last_press >= (unsigned)st->n1) {
                stepOk(st, s, flip - st->t0);
                sPc++;
                continue;
            }
            if (st->timeout > 0 && flip - st->t0 > (unsigned)st->timeout) {
                fail(st, s, "TIMEOUT (the hero never updated: no control?)");
            }
            sOut |= st->button;
            if (st->last_press != 0) {
                sOut |= (uint16_t)st->n3;
            }
            return;
        case S_INC:
            sCtr[st->n1] = st->n2 ? 0 : sCtr[st->n1] + 1;
            if (st->n1 == 0 || st->n2) {   /* the attempt counter (0) is logged, the cast counters are not (a line per cast) */
                fprintf(stderr, "[input_script] counter %d = %d (line %d)\n", st->n1, sCtr[st->n1], st->line);
            }
            sPc++;
            continue;
        case S_LABEL:
            sPc++;
            continue;
        case S_GOTO:
            if (st->ncond == 0 || condsTrue(st, s)) {
                stepOk(st, s, 0);
                jumpTo(st->n3);
            } else {
                sPc++;
            }
            continue;
        case S_SCENE: {
            const char *waits = sceneStep(st, s);

            if (waits == NULL) {
                stepOk(st, s, flip - st->t0);
                sMark = sSeq;
                sPc++;
                continue;
            }
            if (st->timeout > 0 && flip - st->t0 > (unsigned)st->timeout) {
                TIMEOUT_ELSE(waits);
            }
            return;
        }
        case S_MOVIE: {
            const char *waits = movieStep(st, s);

            if (waits == NULL) {
                stepOk(st, s, flip - st->t0);
                sMark = sSeq;
                sPc++;
                continue;
            }
            if (st->timeout > 0 && flip - st->t0 > (unsigned)st->timeout) {
                TIMEOUT_ELSE(waits);
            }
            return;
        }
        case S_SOUND: {
            const char *waits = soundStep(st, s);

            if (waits == NULL) {
                stepOk(st, s, flip - st->t0);
                sPc++;
                continue;
            }
            if (st->timeout > 0 && flip - st->t0 > (unsigned)st->timeout) {
                TIMEOUT_ELSE(waits);
            }
            return;
        }
        case S_FLAG:
            datSetFlag(st->n1, st->n2);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_SCRIPT: {
            const char *wrong = s->control ? p4pc_script_start(st->text, st->cond[0].text) : "the hero has no control";

            if (wrong == NULL) {
                stepOk(st, s, flip - st->t0);
                sMark = sSeq;
                sScriptOver = sScriptMenu = sScriptNews = flip;
                sPc++;
                return;
            }
            if (st->timeout > 0 && flip - st->t0 > (unsigned)st->timeout) {
                TIMEOUT_ELSE(wrong);
            }
            return;
        }
        case S_TRACE:
            if (st->n1 == 0 && p4pc_script_trace_state.asks == 0 && p4pc_script_at() >= 0) {
                fprintf(stderr, "[script] stands at %d\n", p4pc_script_at());
            }
            p4pc_script_trace((uint32_t)st->n1);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_STATE:
            if (st->n1 == STATE_BACK && sHeapLog > 0) {
                heapLine("state back", flip);
            }
            if (st->n1 == STATE_KEEP) {
                p4pc_script_state_keep();
            } else if (!(st->n1 == STATE_BACK ? p4pc_script_state_back() : p4pc_script_state_write(st->text))) {
                die("line %d: no state is kept", st->line);
            }
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_LOG:
            fprintf(stderr, "[input_script] log: flip=%u %s", flip, st->text);
            if (st->n1) {
                fprintf(stderr, " f%03d_%03d %.1f %.1f %.1f%s", s->major, s->minor, (double)sHero[0], (double)sHero[1], (double)sHero[2], hero_alive(s) ? "" : " (stale)");
            }
            fputc('\n', stderr);
            sPc++;
            continue;
        case S_REACH: {
            const uint32_t swings = rd32(A_SWINGS);
            const float around = 360.0f;
            uint32_t fov, range;
            uint32_t i;

            memcpy(&fov, &around, 4);
            memcpy(&range, &st->f[0], 4);
            for (i = 0; swings != 0 && i < 8; i++) {
                wr32(swings + 0x18u * i + 0x10u, fov);
                wr32(swings + 0x18u * i + 0x14u, range);
            }
            stepOk(st, s, 0);
            sPc++;
            continue;
        }
        case S_FOEHP:
            if (rd32(A_BTL) == 0) {
                return;   /* waits for a battle */
            }
            fprintf(stderr, "[input_script] debug %s %d: %d units at flip=%u\n", st->n2 == 0x158 ? "foehp" : "partyhp", st->n1, setUnitsHp((uint32_t)st->n2, st->n1, st->units), flip);
            *(st->n2 == 0x158 ? &sFoeHpKept : &sPartyHpKept) = st->n3 ? st->n1 : 0;
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_AILMENT:
            if (rd32(A_BTL) == 0) {
                return;   /* waits for a battle */
            }
            fprintf(stderr, "[input_script] debug %s %x: %d units at flip=%u\n", st->n2 == 0x158 ? "foebad" : "partybad", (unsigned)st->n1,
                    setUnitsAilment((uint32_t)st->n2, (uint32_t)st->n1, st->units), flip);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_TACTIC:
            if (rd32(A_BTL) == 0) {
                return;   /* waits for a battle */
            }
            fprintf(stderr, "[input_script] debug tactic %d: %d units at flip=%u\n", st->n1, setTactics(st->n1), flip);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_PARTY:
            wr16(A_PARTY, st->n1);
            wr16(A_PARTY + 2u, st->n2);
            wr16(A_PARTY + 4u, st->n3);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_ACTLOG:
            sActLog = st->n1;
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_PEOPLE:
            sPeopleHidden = 1;
            hidePeople();
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_POKE: {
            const uint32_t at = st->n3 < 0 ? (uint32_t)st->n1 : rd32((uint32_t)st->n1) + (uint32_t)st->n3, shift = (at & 2u) * 8u;

            wr32(at & ~3u, (rd32(at & ~3u) & ~(0xffffu << shift)) | (((uint32_t)st->n2 & 0xffffu) << shift));
            stepOk(st, s, 0);
            sPc++;
            continue;
        }
        case S_PARTYMEMBER: {
            const int16_t id = (int16_t)st->n2;

            memcpy(P4_G2H(A_PARTYIDS + 2u * (uint32_t)st->n1), &id, 2);
            stepOk(st, s, 0);
            sPc++;
            continue;
        }
        case S_PARTYSKILL:
            if (rd32(A_BTL) == 0) {
                return;   /* waits for a battle */
            }
            fprintf(stderr, "[input_script] debug partyskill %d: %d units at flip=%u\n", st->n1, setPartySkill(st->n2, st->n1), flip);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_RNG: {
            char buf[1024];

            snprintf(buf, sizeof buf, "%s", sRngLines[st->n1]);
            rngParseLine(&sRngPending, buf, "rng step");
            stepOk(st, s, 0);
            sPc++;
            continue;
        }
        case S_RNGKEEP:
            sRngKept = (uint32_t)st->n1;
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_RNGARM:
            sRngArmed = sRngPending;
            sRngIsArmed = 1;
            memset(&sRngPending, 0, sizeof sRngPending);
            sRngPending.rpj = sRngPending.rpk = -1;
            fprintf(stderr, "[input_script] rngarm at flip=%u: the snapshot loads before the next datCalcRand\n", flip);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_RNGLOG:
            p4pc_rng_log_set(st->n1);
            fprintf(stderr, "[input_script] rnglog %d at flip=%u\n", st->n1, flip);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_RNGLOAD:
            rngLoadFile(st->text[0] != '\0' ? st->text : getenv("P4PC_RNG_LOAD"), flip);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_DUMP: {
            /* DEBUG tool, no game effect: asks the flip hook (state_dump.c) for the RAM dump of the NEXT flip (this one's frame is done by then) and names the file:
             * <P4PC_DUMP_RAM>_<flip>.bin, 31 MiB. Without P4PC_DUMP_RAM the step only logs. */
            const char *prefix = getenv("P4PC_DUMP_RAM");

            if (prefix != NULL && prefix[0] != '\0') {
                p4pc_state_dump_request(flip + 1);
            }
            fprintf(stderr, "[input_script] dump %s: flip=%u -> %s_%u.bin\n", st->text, flip, prefix != NULL && prefix[0] != '\0' ? prefix : "(P4PC_DUMP_RAM unset: nothing written)", flip + 1);
            stepOk(st, s, 0);
            sPc++;
            continue;
        }
        case S_KEY: {
            SDL_Event event;
            const SDL_Scancode scancode = SDL_GetScancodeFromName(st->text);

            if (getenv("P4PC_SETTINGS_TEST") == NULL) {
                die("line %d: key %s needs P4PC_SETTINGS_TEST=1", st->line, st->text);
            }
            memset(&event, 0, sizeof event);
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.which = P4_SETTINGS_TEST_DEVICE;
            event.key.scancode = scancode;
            event.key.key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
            event.key.down = true;
            SDL_PushEvent(&event);
            event.type = SDL_EVENT_KEY_UP;
            event.key.down = false;
            SDL_PushEvent(&event);
            stepOk(st, s, 0);
            sPc++;
            return;   /* the settings code reads the event at the next pad poll */
        }
        case S_MEASURE:
            /* tools/p3vita/scenario.sh reaches the scene under P4PC_TURBO=2 and measures from here: the perf lines after this step's line are the scene's.
             * P4PC_MEASURE_PACED=1 measures at the game's own 30 Hz on the host clock, as a player sees it, instead of unpaced. */
            if (getenv("P4PC_MEASURE_PACED") != NULL && getenv("P4PC_MEASURE_PACED")[0] == '1')
                p4pc_pace_from_measure();
            p4gl_context_draw_between(0, 0x7fffffffu);
            p4diag_restart_window();
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_SHOT:
            doShot(st, s);
            stepOk(st, s, 0);
            sPc++;
            continue;
        case S_EXIT:
            if (sShotPending && !p4gl_context_capture_written() && flip - sShotFlip < 60) {
                return;
            }
            stepOk(st, s, 0);
            fprintf(stderr, "[input_script] exit %d at flip=%u (%u flips since the first step)\n", st->n1, flip, flip - sStartFlip);
            fflush(stderr);
            exit(st->n1);
        default:
            sPc++;
        }
    }
    if (sMacro && sPc >= sNSteps) {
        macroEnd();
        return;
    }
    if (sPc >= sNSteps && !sDone) {
        sDone = 1;
        fprintf(stderr, "[input_script] DONE flip=%u (%u flips since the first step), %d steps\n", flip, flip - sStartFlip, sNSteps);
        fflush(stderr);
        if (getenv("P4PC_INPUT_SCRIPT_EXIT") != NULL) {   /* a test run: leave when the route is done */
            sPc = sNSteps - 1;
            sSteps[sPc].kind = S_EXIT;
            sSteps[sPc].n1 = 0;
            sSteps[sPc].begun = 0;
            sDone = 0;
        }
    }
}

/* ---- a macro: a short script of the port's own ----
 * The Config shortcut (Esc / F1 / Select + Start, src/platform/config/p4settings.c) opens the game's own Config screen by pressing what a player would, when the game's memory says
 * each press can be taken: the engine above already knows how to wait for the hero's control, the COMMAND menu and the title's lists. A macro takes the engine over for its
 * steps (the script it interrupted, if any, is put back when it ends) and drops quietly when a step times out: a request the game's gates refuse is discarded, not forced. */
static void macroEnd(void)
{
    free(sSteps);
    sSteps = sSaved.steps;
    sNSteps = sSaved.nsteps;
    sPc = sSaved.pc;
    sDone = sSaved.done;
    sMode = sSaved.mode;
    sStartFlip = sSaved.start;
    sMacro = 0;
    sHaveFlip = 0;
    sOut = 0;
}

int p4pc_input_macro(const char *text)
{
    (void)p4pc_input_script_active();   /* settles sMode from the environment */
    if (sMacro) {
        return -1;
    }
    sSaved.steps = sSteps;
    sSaved.nsteps = sNSteps;
    sSaved.pc = sPc;
    sSaved.done = sDone;
    sSaved.mode = sMode;
    sSaved.start = sStartFlip;
    sSteps = NULL;
    sNSteps = 0;
    sPc = 0;
    sDone = 0;
    parseScript(text);
    sMacro = 1;
    sMode = 1;
    sHaveFlip = 0;
    return 0;
}

int p4pc_input_macro_running(void)
{
    return sMacro;
}

void p4pc_input_macro_cancel(void)
{
    if (sMacro) {
        macroEnd();
    }
}

int p4pc_input_script_active(void)
{
    if (sMode < 0) {
        const char *path = getenv("P4PC_INPUT_SCRIPT");
        const char *lg = getenv("P4PC_INPUT_STATE_LOG");
        const char *sl = getenv("P4PC_INPUT_SCRIPT_LOG");
        const char *ts = getenv("P4PC_INPUT_SCRIPT_TIMEOUT_SCALE");

        sStateLog = lg != NULL ? atoi(lg) : 0;
        sStepLog = sl != NULL ? atoi(sl) != 0 : 1;
        if (ts != NULL && atoi(ts) > 0) {
            sTimeoutScale = atoi(ts);
        }
        sMode = (path != NULL && path[0] != '\0') || sStateLog > 0 || getenv("P4PC_RNG_LOAD") != NULL;
        if (path != NULL && path[0] != '\0') {
            FILE *f = fopen(path, "rb");
            char *text;
            size_t n;

            if (f == NULL) {
                die("cannot open %s", path);
            }
            text = (char *)malloc(1u << 21);
            n = fread(text, 1, (1u << 21) - 1, f);
            fclose(f);
            text[n] = '\0';
            parseScript(text);
            free(text);
            fprintf(stderr, "[input_script] %s: %d steps\n", path, sNSteps);
        }
    }
    return sMode > 0;
}

int p4pc_input_script_wants_game_lines(void)
{
    return p4pc_input_script_active() && sWantsGameLines;
}

/* P4PC_RNG_LOAD=FILE without an `rngload` step in the route: the snapshot goes in at the first command wheel (an action of the battle in state 5 COMMAND) that has stood for 2 flips
 * (P4PC_RNG_LOAD_STABLE=N), once per process. Dev only; neutral when the variable is not set. */
static void rngAuto(const State *s, unsigned flip)
{
    static int done, stable = -1;
    int i;

    if (done || (stable < 0 && getenv("P4PC_RNG_LOAD") == NULL)) {
        return;
    }
    if (stable < 0) {
        stable = 0;
        for (i = 0; i < sNSteps; i++) {
            if (sSteps[i].kind == S_RNGLOAD) {
                done = 1;   /* the route loads it itself */
                return;
            }
        }
    }
    if (s->in_battle && (s->bact_states & (1u << 5)) != 0) {
        const char *n = getenv("P4PC_RNG_LOAD_STABLE");

        if (++stable >= (n != NULL ? atoi(n) : 2)) {
            done = 1;
            rngLoadFile(getenv("P4PC_RNG_LOAD"), flip);
        }
    } else {
        stable = 0;
    }
}

uint16_t p4pc_input_script_buttons(uint32_t flip)
{
    State s;

    if (!p4pc_input_script_active()) {
        return 0;
    }
    if (sHaveFlip && flip == sLastFlip) {
        return sOut;
    }
    if (!sHaveFlip) {
        sStartFlip = flip;
    }
    sHaveFlip = 1;
    sLastFlip = flip;
    sOut = 0;
    readState(&s, flip);
    if (sTeleArmed && (s.mgr != sTeleMgr || ((s.major << 16) | s.minor) != sTeleField)) {
        /* a party member that has not updated yet (on the Dark Hour of 4/9 the party is two: id 2 never updates) would keep the teleport armed for the next scene and put the hero on
         * these coordinates there too: the stair boxes of 2F, 3F and 4F bounced him back down, `teleport` into a box that leads to another scene never worked twice */
        sTeleArmed = 0;
        sTeleMask = 0;
    }
    if (sStateLog > 0) {
        stateLog(&s);
    }
    rngAuto(&s, flip);
    heapWatch(&s, flip);
    {
        /* P4PC_DT_HERO=N: the hero's position every Nth flip (a tick), to compare a run of the 60 Hz mode with one at 30 (docs/p3/FRAMERATE.md) */
        static int every = -1;

        if (every < 0) {
            const char *v = getenv("P4PC_DT_HERO");

            every = v != NULL && atoi(v) > 0 ? atoi(v) : 0;
        }
        if (every > 0 && flip % (unsigned)every == 0) {
            fprintf(stderr, "[dthero flip=%u %.2f %.2f %.2f]\n", flip, (double)sHero[0], (double)sHero[1], (double)sHero[2]);
        }
    }
    if (sSteps != NULL && !sDone) {
        run(&s);
    }
    return sOut;
}
