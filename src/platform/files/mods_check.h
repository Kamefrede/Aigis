/* A mod's sound archives, checked before the game reads them: the game retries a damaged AFS for ever and copies the sizes an archive states. */
#ifndef P4PC_PLATFORM_FILES_MODS_CHECK_H
#define P4PC_PLATFORM_FILES_MODS_CHECK_H

#include <stddef.h>

typedef struct {
    int files;       /* files opened */
    long long bytes; /* bytes asked for */
} P4ModsCheckCost;

/* Checks the .AFS, .ACX, .PAC, .PAK, .BD, .HD or .SQ file `host`, whose disc path is `key` (upper case), from its headers and tables; other files pass unopened.
 * 0, or -1 with what is wrong in `why`. */
int p4mods_check_file(const char *host, const char *key, char *why, size_t cap, P4ModsCheckCost *cost);

#endif
