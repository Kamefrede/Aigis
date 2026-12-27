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
 * p4pc_script_start is the step `script` of input_script.c. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/guest.h"
#include "p4pc/script_run.h"

/* ScrData (decomp/include/Script/scr.h) */
#define SCR_PC 0x18u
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
#define COMMANDS 502u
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
/* FldEvent (k_event.h) */
#define EVENT_TYPE 0x00u
#define EVENT_SCRIPT_TASK 0x60u
#define EVENT_TYPE_IDLE 1u
#define EVENT_TYPE_OBJ_INTERACT 2u

#define A_FIELD_BF 0x007ce228u     /* gFldScrMemory; its size is the word before */
#define A_NPCCOMU_BF 0x007ce23cu   /* gFldObjScrMemory; its size is the word before */
#define A_COMU_SCRIPT 0x0095b074u  /* gComuTable.scriptHeader: SITEIBIEVENT.BF */
#define PRIO_GAME_ROOT 10u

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

void p4pc_script_command(const void *host, int command, int done)
{
    static uint8_t seen[2][COMMANDS];
    static uint32_t question;
    uint32_t scr;
    ScriptId id;

    if (!logging() || command < 0 || (unsigned)command >= COMMANDS) {
        return;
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
        return;
    }
    seen[done][command] = 1;
    if (done) {
        fprintf(stderr, "[script] command %d done\n", command);
    } else {
        id = scriptId(scr);
        fprintf(stderr, "[script] command %d %08x/%u:%u\n", command, (unsigned)id.crc, (unsigned)id.instructions, (unsigned)rd(scr + SCR_PC));
    }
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
