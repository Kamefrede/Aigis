/* A player's disc whose boot program is not the US release's (a fan translation, a patch): src/platform/files/program_variant.c. */
#ifndef P4PC_PROGRAM_VARIANT_H
#define P4PC_PROGRAM_VARIANT_H

#include <stdint.h>

/* Once, after the boot ELF is loaded and before anything is patched or run: `image` is the host address of guest
 * 0x00100000, `top` the end of the highest loaded segment. Silent for the US release. */
void p3_program_scan(const uint8_t *image, uint32_t top);
/* What to tell the player, or NULL: only when something of the game would be missing. */
const char *p3_program_notice(void);

/* The message file to use where the program asks for `bmd` (one of the files the program carries). */
void *p3_program_message(void *bmd);
/* The calendar's event names: moved or extended by this disc's program. */
int p3_program_names_changed(void);
void p3_program_event_names(const void *first); /* after the program's own loop over the names */
const char *p3_program_event_name(int type);

/* A message record with no data: the question is skipped with the answer No. */
void p3_program_missing_record(int record);
void p3_program_prompt_begin(void);
int p3_program_prompt_skipped(void);

#endif
