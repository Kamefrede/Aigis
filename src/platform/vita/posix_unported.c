/* POSIX calls of the platform layer that VitaSDK's newlib does not have. Each belongs to a subsystem not ported to the Vita yet and stops there (unported.c): the
 * file system (vfs.c and p4iso.c share descriptors), diagnostics (p4diag.c reads /proc/self/exe) and the sampling profiler (profile.c). */
#include <stdio.h>
#include <sys/types.h>

#include "unported.h"

int dup2(int fd, int target) { (void)fd; (void)target; p4_vita_unported("the host file system (ux0:)", __func__); }
ssize_t readlink(const char *path, char *out, size_t capacity) { (void)path; (void)out; (void)capacity; p4_vita_unported("diagnostics (the executable's path)", __func__); }
void flockfile(FILE *stream) { (void)stream; p4_vita_unported("the sampling profiler", __func__); }
void funlockfile(FILE *stream) { (void)stream; p4_vita_unported("the sampling profiler", __func__); }
