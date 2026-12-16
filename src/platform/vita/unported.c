#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>

#include "unported.h"

void p4_vita_unported(const char *subsystem, const char *function)
{
    const struct mallinfo heap = mallinfo();

    fprintf(stderr, "p3vita: %s is not ported to the Vita yet (%s)\n", subsystem, function);
    fprintf(stderr, "p3vita: memory: newlib heap in use %u KiB, peak %u KiB\n", (unsigned)heap.uordblks / 1024u, (unsigned)heap.arena / 1024u);
    exit(1);
}
