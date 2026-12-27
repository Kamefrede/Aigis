/* The game's scripts for a run that has to go through all of them (src/platform/p3_script_run.c). */
#ifndef P4PC_SCRIPT_RUN_H
#define P4PC_SCRIPT_RUN_H

#include <stdint.h>

/* The interpreter's hooks: SCR is its ScrData. They return at once without P4PC_SCRIPT_LOG=1 or a trace. */
void p4pc_script_enter(const void *scr, int procedure);
void p4pc_script_command(const void *scr, int command, int done);
/* Starts a procedure as the game does when the hero uses a hit box. FILE: area (FNNN.BF of the area he is in), room (its NSNNN_NNN.BF), field,
 * npccomu, siteibievent, or a path on the disc such as field/script/lmap.bf. NULL when it runs, else what is wrong. */
const char *p4pc_script_start(const char *file, const char *procedure);

/* A command that has finished. The last argument comes first. The original's stub writes the same row (tools/p3vita/pcsx2/script_stub.s). */
#define P4_SCRIPT_ARGUMENTS 8
typedef struct {
    uint32_t instructions, pc, command, result;
    uint8_t tags[P4_SCRIPT_ARGUMENTS];
    uint32_t sp, scr, values[P4_SCRIPT_ARGUMENTS];
} P4ScriptRow;
typedef struct { uint32_t seed, count, begun; } P4ScriptTrace;
extern P4ScriptTrace p4pc_script_trace_state;

/* From here on, logs each script command with its arguments, and makes its random numbers depend on SEED alone. 0 ends it. */
void p4pc_script_trace(uint32_t seed);
void p4pc_script_trace_row(const P4ScriptRow *row);
/* The lasting state of the game: keeps and logs all of it, puts the kept one back, logs what differs from it. 0 when none is kept. */
void p4pc_script_state_keep(void);
int p4pc_script_state_back(void);
int p4pc_script_state_write(const char *tag);

#endif
