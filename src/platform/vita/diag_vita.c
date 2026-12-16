/* P3VITA_DIAG (diag_vita.h). */
#include <stdlib.h>
#include <string.h>

#include "diag_vita.h"

int p3vita_diag(const char *name)
{
    const char *list = getenv("P3VITA_DIAG");
    const size_t length = strlen(name);

    for (const char *at = list; at != NULL && *at != '\0'; at = strchr(at, ',') != NULL ? strchr(at, ',') + 1 : NULL) {
        if (strncmp(at, name, length) == 0 && (at[length] == ',' || at[length] == '\0')) {
            return 1;
        }
    }
    return 0;
}
