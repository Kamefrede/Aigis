/* The scripts of the game (FLW0), for a run that has to go through all of them.
 *
 * P4PC_SCRIPT_LOG=1 writes on stderr what tools/p3vita/script-coverage.py reads. SCRIPT is `checksum/instructions`: the CRC-32 of the script's
 * procedure table and its number of instructions, because a loaded script does not know its file.
 *   [script] enter SCRIPT INDEX NAME          a procedure, the first time
 *   [script] command N SCRIPT:PC              a command, the first time, before it runs
 *   [script] command N done                   the same command, when it has finished for the first time
 *   [script] choice SCRIPT:PC MESSAGE ENTRY   an answer to a question, every time
 * The interpreter calls the hooks (config/mirror_fixes_late.txt, scrTraceCode.c).
 *
 * p4pc_script_start is the step `script` of input_script.c, p4pc_script_trace the step `trace`, p4pc_script_state_* the step `state`. The library that
 * plays the routes on the original (tools/p3vita/pcsx2/engine.c) is built with this file too, so both sides write the same lines. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/guest.h"
#include "p4pc/script_run.h"

/* ScrData (decomp/include/Script/scr.h) */
#define SCR_PC 0x18u
#define SCR_SP 0x1cu
#define SCR_RETURN_VALUE (0x3cu + 4u * 27u)
#define SCR_ENTRIES 0xb0u
#define SCR_PROCEDURES 0xb4u
#define SCR_CODE 0xbcu
/* ScrHeader and ScrContentEntry */
#define HEADER_MAGIC 8u
#define HEADER_ENTRIES 0x20u
#define ENTRY_SIZE 16u
#define ENTRY_COUNT 8u
#define ENTRY_OFFSET 12u
#define PROCEDURE_SIZE 32u
#define NAME_SIZE 24u

#define CMD_CHOOSE 3u              /* itfMesCmdWindowChoose */
#define COMMANDS P4_SCRIPT_COMMANDS
#define PROCEDURES_SEEN 8192u      /* the disc has 5,351 */

/* Field (decomp/include/Kosaka/Field/k_field.h) */
#define FIELD_EVENT_TASK 0x08u
#define FIELD_PAD_TASK 0x0cu
#define FIELD_MAP_TASK 0x18u
#define FIELD_SUPPORTER_TASK 0x20u
#define FIELD_REAPER_TASK 0x24u
#define FIELD_PARTY_PANEL 0x28u
#define FIELD_AREA_PANEL 0x2cu
#define FIELD_SCRIPT 0x1048u
#define FIELD_NS_SCRIPT 0x114cu
#define TASK_WORK 0x3cu
#define TASK_NEXT 0x40u
/* FldEvent (k_event.h) */
#define EVENT_TYPE 0x00u
#define EVENT_SCRIPT_TASK 0x60u
#define EVENT_TYPE_IDLE 1u
#define EVENT_TYPE_OBJ_INTERACT 2u

#define A_TASK_RUNNING 0x007ce07cu /* the running tasks (kwlnTask.c) */
#define A_FIELD_BF 0x007ce228u     /* gFldScrMemory; its size is the word before */
#define A_NPCCOMU_BF 0x007ce23cu   /* gFldObjScrMemory; its size is the word before */
#define A_COMU_SCRIPT 0x0095b074u  /* gComuTable.scriptHeader: SITEIBIEVENT.BF */
#define PRIO_GAME_ROOT 10u

#define OP_PUSH_INT 0u             /* these two are followed by a word */
#define OP_PUSH_FLOAT 1u
#define OP_COMMAND 8u
#define OP_END 9u

/* HCdvd (h_cdvd.h) */
#define CDVD_MEMORY 0x110u
#define CDVD_SIZE 0x118u

extern void *K_Field_Get(void);
extern void *scrCreateTaskFromScriptMemory(uint32_t priority, void *memory, uint32_t size, uint32_t procedure);
extern void *scrCreateTaskFromHeader(uint32_t priority, void *header, uint32_t procedure);
extern void K_Encount_SetPaused(uint32_t paused);
extern void K_Support_SetPeriodicDisabled(void *task, uint32_t disabled);
extern void K_VPad_SetControlMode(void *task, int32_t mode);
extern void K_FldUnit_SetEnemyPopPaused(void *task, uint32_t value);
extern void Y_StParts_SetEnemiesPaused(uint8_t value);
extern void Y_Misc_SetFollowersPausedExcept(char exclude, int32_t value);
extern void Y_Misc_SetSmapDrawVisible(void *task, uint8_t value);
extern void h_permixefcSetPartyPanelVisible(void *task, int32_t visible);
extern void h_permixefcSetAreaPanelVisible(void *task, uint32_t visible);
extern void Y_StParts_PauseKyotoNpcs(void);
extern uint32_t H_Cdvd_FileExists(const char *path);
extern void *H_Cdvd_Request(const char *path, uint32_t mode);
extern void H_Cdvd_ReadSync(void *request);
extern uint32_t H_Cdvd_Destroy(void *request);

static uint32_t rd(uint32_t a)
{
    uint32_t v;

    memcpy(&v, P4_G2H(a), 4);
    return v;
}

static void wr(uint32_t a, uint32_t v) { memcpy(P4_G2H(a), &v, 4); }

static int logging(void)
{
    static int on = -1;

    if (on < 0) {
        const char *v = getenv("P4PC_SCRIPT_LOG");

        on = v != NULL && v[0] == '1';
    }
    return on;
}

static uint32_t checksum(const uint8_t *p, uint32_t n)
{
    uint32_t crc = ~0u;

    while (n-- != 0) {
        int bit;

        crc ^= *p++;
        for (bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

typedef struct { uint32_t crc, instructions; } ScriptId;

static ScriptId scriptId(uint32_t scr)
{
    const uint32_t entries = rd(scr + SCR_ENTRIES);
    ScriptId id;

    id.crc = checksum((const uint8_t *)P4_G2H(rd(scr + SCR_PROCEDURES)), PROCEDURE_SIZE * rd(entries + ENTRY_COUNT));
    id.instructions = rd(entries + 2u * ENTRY_SIZE + ENTRY_COUNT);
    return id;
}

void p4pc_script_enter(const void *host, int procedure)
{
    static struct { ScriptId id; int procedure; } seen[PROCEDURES_SEEN];
    static unsigned count;
    uint32_t scr;
    ScriptId id;
    unsigned i;

    if (!logging()) {
        return;
    }
    scr = P4_H2G(host);
    id = scriptId(scr);
    for (i = 0; i < count; i++) {
        if (seen[i].procedure == procedure && seen[i].id.crc == id.crc && seen[i].id.instructions == id.instructions) {
            return;
        }
    }
    if (count < PROCEDURES_SEEN) {
        seen[count].id = id;
        seen[count++].procedure = procedure;
    }
    fprintf(stderr, "[script] enter %08x/%u %d %.24s\n", (unsigned)id.crc, (unsigned)id.instructions, procedure,
            (const char *)P4_G2H(rd(scr + SCR_PROCEDURES) + PROCEDURE_SIZE * (uint32_t)procedure));
}

/* ---- the trace: each command that finishes, once for each place and arguments, as a loop that waits runs as often as the frames allow */

#define A_COMMANDS 0x007b92b0u     /* gScrCmdTable.cmds: function, number of arguments */
#define A_RW_GLOBALS 0x00960070u   /* the random numbers: as in input_script.c */
#define A_RANDOM_OFFSET 0x007ce778u
#define A_PREVIOUS_PERCENT 0x007ce510u
#define RANDOM_WORDS 31u
#define TAG_FLOAT 1
#define TAG_STRING 5
#define TRACE_SEEN 8192u           /* a power of two */

P4ScriptTrace p4pc_script_trace_state;
static uint32_t traceSeen[TRACE_SEEN];


static uint32_t operation(uint32_t scr, uint32_t pc) { return rd(rd(scr + SCR_CODE) + 4u * pc); }

int p4pc_script_is_request(uint32_t command)
{
    switch (command) {
    case 33: case 467:             /* K_Cmd_CHANGE_FIELD, K_Cmd_CHANGE_FIELD_CLEAR_VARIANT */
    case 118: case 401: case 125:  /* K_Cmd_CALL_EVENT, K_Cmd_CALL_LINK_EVENT, scrComuStartLinkEvent */
    case 119:                      /* Y_Misc_ScrCmd_CALL_LMAP */
    case 120: case 126: case 296:  /* K_Cmd_CHANGE_DUNGEON_FLOOR, K_Cmd_ADVANCE_DUNGEON_FLOOR, K_Cmd_CHANGE_DUNGEON_FLOOR_AT_ENTRY */
    case 122: case 214: case 295:  /* K_Cmd_REQ_CLND_SKIP, K_Cmd_SKIP_TO_DARK_HOUR, clndScrCmd_SKIP_TIME_SLOTS */
    case 148:                      /* btlScrCmd_CALL_BATTLE */
    case 426:                      /* H_SfdPlayCmd_CALL_MOVIE */
    case 468: case 480: case 499:  /* edSrRunCredits, clndCreateGameClearDrawTask, hmallocCmdStartCarryOverImport */
        return 1;
    default:
        return 0;
    }
}

/* Sends the script to an END with an empty stack, so that it leaves as after its last command. */
static void endScript(uint32_t scr)
{
    const uint32_t instructions = scriptId(scr).instructions;
    uint32_t pc;

    for (pc = 0; pc < instructions; pc++) {
        const uint32_t op = operation(scr, pc) & 0xffffu;

        if (op == OP_END) {
            wr(scr + SCR_SP, 0);
            wr(scr + SCR_PC, pc);
            return;
        }
        if (op == OP_PUSH_INT || op == OP_PUSH_FLOAT) {
            pc++;
        }
    }
}

void p4pc_script_trace(uint32_t seed)
{
    if (p4pc_script_trace_state.asks != 0) {
        endScript(p4pc_script_trace_state.asks);
        p4pc_script_trace_state.asks = 0;
    }
    p4pc_script_trace_state.seed = seed;
    p4pc_script_trace_state.count = 0;
    p4pc_script_trace_state.begun++;
    memset(traceSeen, 0, sizeof traceSeen);
}

/* A command's rolls depend only on the seed and on how many commands have finished: how many numbers the effects of a scene take depends on the frames. */
static void seedRandom(void)
{
    const uint32_t g = A_RW_GLOBALS + rd(A_RANDOM_OFFSET), words = rd(g);
    uint32_t x = p4pc_script_trace_state.seed ^ p4pc_script_trace_state.count * 0x9e3779b1u, i;

    if (words == 0) {
        return;
    }
    wr(g + 4u, words + 12u);
    wr(g + 8u, words);
    for (i = 0; i < RANDOM_WORDS; i++) {
        x = x * 1103515245u + 12345u;
        wr(words + 4u * i, x ^ (x >> 16));
    }
    wr(A_PREVIOUS_PERCENT, 1000);
}

static int isNew(const char *text)
{
    const uint32_t key = checksum((const uint8_t *)text, (uint32_t)strlen(text)) | 1u;
    uint32_t i;

    for (i = 0; i < TRACE_SEEN; i++) {
        uint32_t *slot = &traceSeen[(key / 2u + i) % TRACE_SEEN];

        if (*slot == key) {
            return 0;
        }
        if (*slot == 0) {
            *slot = key;
            return 1;
        }
    }
    return 0;
}

void p4pc_script_trace_row(const P4ScriptRow *row)
{
    const uint32_t count = rd(A_COMMANDS + 8u * row->command + 4u);
    char text[200];
    int n = snprintf(text, sizeof text, "%u:%u %u", (unsigned)row->instructions, (unsigned)row->pc, (unsigned)row->command);
    uint32_t i;

    for (i = count < P4_SCRIPT_ARGUMENTS ? count : P4_SCRIPT_ARGUMENTS; i-- != 0;) {
        float number;

        memcpy(&number, &row->values[i], 4);
        if (row->tags[i] == TAG_FLOAT) {
            n += snprintf(text + n, sizeof text - (size_t)n, " %.6g", (double)number);
        } else if (row->tags[i] == TAG_STRING) {
            n += snprintf(text + n, sizeof text - (size_t)n, " text");   /* its address is not the same on both sides */
        } else {
            n += snprintf(text + n, sizeof text - (size_t)n, " %d", (int)row->values[i]);
        }
    }
    if (isNew(text)) {
        p4pc_script_trace_state.logged++;
        fprintf(stderr, "[script] ran %s = %d\n", text, (int)row->result);
    }
}

static void traceRow(uint32_t scr, uint32_t command, uint32_t pc)
{
    P4ScriptRow row = { 0 };
    const int32_t sp = (int32_t)rd(scr + SCR_SP);
    int i;

    row.instructions = scriptId(scr).instructions;
    row.pc = pc;
    row.command = command;
    row.result = rd(scr + SCR_RETURN_VALUE);
    for (i = 0; i < P4_SCRIPT_ARGUMENTS && i < sp; i++) {
        row.tags[i] = *(const uint8_t *)P4_G2H(scr + 0x20u + (uint32_t)(sp - 1 - i));
        row.values[i] = rd(scr + 0x3cu + 4u * (uint32_t)(sp - 1 - i));
    }
    p4pc_script_trace_row(&row);
}

void p4pc_script_asks(uint32_t scr)
{
    const uint32_t pc = rd(scr + SCR_PC), command = operation(scr, pc) >> 16;

    p4pc_script_trace_state.asks = scr;
    fprintf(stderr, "[script] asks %u\n", (unsigned)command);
    traceRow(scr, command, pc);
}

/* 1 when the command has to stand still. */
static int traceCommand(uint32_t scr, uint32_t command, int done)
{
    static uint32_t pc;

    if (done) {
        p4pc_script_trace_state.count++;
        traceRow(scr, command, pc);
        return 0;
    }
    if (p4pc_script_is_request(command)) {
        if (p4pc_script_trace_state.asks == 0) {
            p4pc_script_asks(scr);
        }
        return 1;
    }
    pc = rd(scr + SCR_PC);
    seedRandom();
    return 0;
}

/* The script of p4pc_script_start. Its task tells whether it still runs: the area that it began in can be gone, as in a shop. */
static struct { uint32_t task, scr; } started;

int p4pc_script_at(void)
{
    uint32_t task = started.task != 0 ? rd(A_TASK_RUNNING) : 0, op;

    while (task != 0 && task != started.task) {
        task = rd(task + TASK_NEXT);
    }
    if (task == 0 || rd(task + TASK_WORK) != started.scr) {
        return -1;
    }
    op = operation(started.scr, rd(started.scr + SCR_PC));
    return (op & 0xffffu) == OP_COMMAND ? (int)(op >> 16) : -1;
}

int p4pc_script_at_menu(void)
{
    switch (p4pc_script_at()) {
    case 43:    /* fclShopScriptWait */
    case 310:   /* h_campFrStatusScrCmd_WAIT_STATUS_CLOSED */
    case 322:   /* h_campTradeScrCmd_WAIT_EQUIPMENT_SWAP */
    case 325:   /* h_campScrCmd_WAIT_ITEM_TRANSFER */
    case 400:   /* clndScrCmdPollSaveWindow */
        return 1;
    default:
        return 0;
    }
}

/* ---- the lasting state: what datBuildSaveImage (decomp/src/Main/g_data_2.c) saves, and the scripts' own variables, which no save keeps */

#define STATE_BYTES 0xa000u
static const struct { const char *name; uint32_t at, size; int pointed; } kState[] = {
    { "game", 0x00833948u, 0x00836794u - 0x00833948u, 0 },   /* gPcs and gGlobalWork, up to its two pointers */
    { "gear", 0x00836794u, 0x1770u, 1 },
    { "items", 0x00836798u, 0x258u, 1 },
    { "more", 0x0083679cu, 0x0083aa9cu - 0x0083679cu, 0 },   /* the rest of gGlobalWork, and gNewGameCycleCount */
    { "vars", 0x007cca5cu, 0x800u, 1 },                      /* gScrMemory */
};
#define STATE_PARTS (sizeof kState / sizeof kState[0])
static uint8_t keptState[STATE_BYTES];
static int isKept;

static uint8_t *statePart(size_t part) { return P4_G2H(kState[part].pointed ? rd(kState[part].at) : kState[part].at); }

static void printState(const char *tag, size_t part, uint32_t from, uint32_t to)
{
    const uint8_t *now = statePart(part);

    fprintf(stderr, "[state] %s %s %x ", tag, kState[part].name, (unsigned)from);
    for (; from < to; from++) {
        fprintf(stderr, "%02x", now[from]);
    }
    fputc('\n', stderr);
}

void p4pc_script_state_keep(void)
{
    uint8_t *kept = keptState;
    uint32_t from;
    size_t part;

    for (part = 0; part < STATE_PARTS; kept += kState[part++].size) {
        memcpy(kept, statePart(part), kState[part].size);
        for (from = 0; from < kState[part].size; from += 64u) {
            printState("kept", part, from, from + 64u < kState[part].size ? from + 64u : kState[part].size);
        }
    }
    isKept = 1;
}

int p4pc_script_state_back(void)
{
    const uint8_t *kept = keptState;
    size_t part;

    for (part = 0; isKept && part < STATE_PARTS; kept += kState[part++].size) {
        memcpy(statePart(part), kept, kState[part].size);
    }
    return isKept;
}

/* Each run of words that differ from the kept state. */
int p4pc_script_state_write(const char *tag)
{
    const uint8_t *kept = keptState;
    size_t part;

    for (part = 0; isKept && part < STATE_PARTS; kept += kState[part++].size) {
        const uint8_t *now = statePart(part);
        uint32_t from = 0, to;

        for (; from < kState[part].size; from = to + 4u) {
            for (to = from; to < kState[part].size && memcmp(now + to, kept + to, 4) != 0; to += 4u) {
            }
            if (to > from) {
                printState(tag, part, from, to);
            }
        }
    }
    fprintf(stderr, "[state] %s end\n", tag);
    return isKept;
}

int p4pc_script_command(const void *host, int command, int done)
{
    static uint8_t seen[2][COMMANDS];
    static uint32_t question;
    uint32_t scr;
    ScriptId id;

    if (p4pc_script_trace_state.seed != 0 && command >= 0 && (unsigned)command < COMMANDS && traceCommand(P4_H2G(host), (uint32_t)command, done)) {
        return 1;
    }
    if (!logging() || command < 0 || (unsigned)command >= COMMANDS) {
        return 0;
    }
    scr = P4_H2G(host);
    if (!done && command == CMD_CHOOSE) {
        question = rd(scr + 0x3cu + 4u * (rd(scr + 0x1cu) - 1u));   /* the last argument */
    }
    if (done && command == CMD_CHOOSE) {
        id = scriptId(scr);
        fprintf(stderr, "[script] choice %08x/%u:%u %u %d\n", (unsigned)id.crc, (unsigned)id.instructions, (unsigned)rd(scr + SCR_PC), (unsigned)question,
                (int)rd(scr + SCR_RETURN_VALUE));
    }
    if (seen[done][command]) {
        return 0;
    }
    seen[done][command] = 1;
    if (done) {
        fprintf(stderr, "[script] command %d done\n", command);
    } else {
        id = scriptId(scr);
        fprintf(stderr, "[script] command %d %08x/%u:%u\n", command, (unsigned)id.crc, (unsigned)id.instructions, (unsigned)rd(scr + SCR_PC));
    }
    return 0;
}

static int findProcedure(uint32_t header, const char *name)
{
    uint32_t count, table, i;

    if (memcmp(P4_G2H(header + HEADER_MAGIC), "FLW0", 4) != 0) {
        return -1;
    }
    count = rd(header + HEADER_ENTRIES + ENTRY_COUNT);
    table = header + rd(header + HEADER_ENTRIES + ENTRY_OFFSET);
    for (i = 0; i < count; i++) {
        if (strncmp((const char *)P4_G2H(table + PROCEDURE_SIZE * i), name, NAME_SIZE) == 0) {
            return (int)i;
        }
    }
    return -1;
}

const char *p4pc_script_start(const char *file, const char *procedure)
{
    const void *fp = K_Field_Get();
    const uint32_t field = fp != NULL ? P4_H2G(fp) : 0;
    uint32_t event, header = 0, size = 0;
    void *request = NULL, *task;
    int index;

    if (field == 0 || rd(field + FIELD_EVENT_TASK) == 0 || (event = rd(rd(field + FIELD_EVENT_TASK) + TASK_WORK)) == 0 || rd(event + EVENT_TYPE) != EVENT_TYPE_IDLE) {
        return "the area is not at rest";
    }
    if (strcmp(file, "area") == 0 || strcmp(file, "room") == 0) {
        const uint32_t at = field + (file[0] == 'a' ? FIELD_SCRIPT : FIELD_NS_SCRIPT);

        header = rd(at);
        size = rd(at + 4u);
    } else if (strcmp(file, "field") == 0 || strcmp(file, "npccomu") == 0) {
        const uint32_t at = file[0] == 'f' ? A_FIELD_BF : A_NPCCOMU_BF;

        header = rd(at);
        size = rd(at - 4u);
    } else if (strcmp(file, "siteibievent") == 0) {
        header = rd(A_COMU_SCRIPT);
    } else if (H_Cdvd_FileExists(file)) {
        request = H_Cdvd_Request(file, 0);
        H_Cdvd_ReadSync(request);
        header = rd(P4_H2G(request) + CDVD_MEMORY);
        size = rd(P4_H2G(request) + CDVD_SIZE);
    }
    index = header != 0 ? findProcedure(header, procedure) : -1;
    if (index < 0) {
        if (request != NULL) {
            H_Cdvd_Destroy(request);
        }
        return header == 0 ? "this script is not loaded" : "the script has no such procedure";
    }
    task = size != 0 ? scrCreateTaskFromScriptMemory(PRIO_GAME_ROOT, P4_G2H(header), size, (uint32_t)index)
                     : scrCreateTaskFromHeader(PRIO_GAME_ROOT, P4_G2H(header), (uint32_t)index);
    started.task = P4_H2G(task);
    started.scr = rd(started.task + TASK_WORK);
    if (request != NULL) {
        H_Cdvd_Destroy(request);
    }
    /* k_event.c, a hit box with a script */
    K_Encount_SetPaused(1);
    K_Support_SetPeriodicDisabled(P4_G2H(rd(field + FIELD_SUPPORTER_TASK)), 1);
    K_VPad_SetControlMode(P4_G2H(rd(field + FIELD_PAD_TASK)), 1);
    K_FldUnit_SetEnemyPopPaused(P4_G2H(rd(field + FIELD_REAPER_TASK)), 1);
    Y_StParts_SetEnemiesPaused(1);
    Y_Misc_SetFollowersPausedExcept(0, 1);
    if (rd(field + FIELD_MAP_TASK) != 0) {
        Y_Misc_SetSmapDrawVisible(P4_G2H(rd(field + FIELD_MAP_TASK)), 0);
    }
    if (rd(field + FIELD_PARTY_PANEL) != 0) {
        h_permixefcSetPartyPanelVisible(P4_G2H(rd(field + FIELD_PARTY_PANEL)), 0);
    }
    if (rd(field + FIELD_AREA_PANEL) != 0) {
        h_permixefcSetAreaPanelVisible(P4_G2H(rd(field + FIELD_AREA_PANEL)), 0);
    }
    Y_StParts_PauseKyotoNpcs();
    {
        const uint32_t words[2] = { P4_H2G(task), EVENT_TYPE_OBJ_INTERACT };

        memcpy(P4_G2H(event + EVENT_SCRIPT_TASK), &words[0], 4);
        memcpy(P4_G2H(event + EVENT_TYPE), &words[1], 4);
    }
    return NULL;
}
