#ifndef P4PC_KEPT_SAVE_H
#define P4PC_KEPT_SAVE_H
/* Writes to the memory card's files that never lose the last good one, whatever stops them (a flat battery, sleep, the game closed, a full card). The bytes go to
 * <file>.part, are flushed to the card, and only then does the file become <file>.new and take the old one's place. So a .part is never whole and a .new always is:
 * p4_kept_save_recover removes the first and puts the second in place. */
#include <stdint.h>

/* Writes `size` bytes at `offset` of the file `path`, keeping its other bytes; creates the file when there is none. 0, or an errno (ENOSPC: the card is full) with the
 * old file as it was. */
int p4_kept_save_write(const char *path, const void *data, uint32_t offset, uint32_t size);

/* Finishes or undoes what an interrupted write left in the save folders of `card`. Call it before the card is read. 0, or -1 when a whole save could not be put in place. */
int p4_kept_save_recover(const char *card);
#endif
