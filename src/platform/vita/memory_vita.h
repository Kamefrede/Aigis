/* Memory high-water marks (#55): with P3VITA_DIAG=memory in env.txt (diag_vita.h) a thread samples every pool of the 256 MiB budget ten times a second and orpheus.log gets a
 * "p3vita: memory" line whenever a peak has grown by 1 MiB, once a minute, and at exit. Without it nothing runs. */
#ifndef P4PC_VITA_MEMORY_VITA_H
#define P4PC_VITA_MEMORY_VITA_H

void p3vita_memory_start(void);
/* One "p3vita: memory (why)" line now, when P3VITA_DIAG=memory is on. */
void p3vita_memory_mark(const char *why);

#endif
