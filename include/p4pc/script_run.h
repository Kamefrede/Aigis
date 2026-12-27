/* The game's scripts for a run that has to go through all of them (src/platform/p3_script_run.c). */
#ifndef P4PC_SCRIPT_RUN_H
#define P4PC_SCRIPT_RUN_H

#include <stdint.h>

/* The interpreter's hooks: SCR is its ScrData. They return at once without P4PC_SCRIPT_LOG=1. */
void p4pc_script_enter(const void *scr, int procedure);
void p4pc_script_command(const void *scr, int command, int done);
/* Starts a procedure as the game does when the hero uses a hit box. FILE: area (FNNN.BF of the area he is in), room (its NSNNN_NNN.BF), field,
 * npccomu, siteibievent, or a path on the disc such as field/script/lmap.bf. NULL when it runs, else what is wrong. */
const char *p4pc_script_start(const char *file, const char *procedure);

#endif
