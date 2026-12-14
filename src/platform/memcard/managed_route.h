/* The game's memory-card operations routed into the managed namespace (managed_route.c; docs/p3/MANAGED-SAVES.md).
 * Only with -DP3_MODSAVE_INTERNAL=ON. Each returns the libmc2 result the operation completes with (>= 0, or a failure word). */
#ifndef P4PC_MANAGED_ROUTE_H
#define P4PC_MANAGED_ROUTE_H
#include <stddef.h>
#include <stdint.h>
int p4_mcm_active(void);
int p4_mcm_open(int port);
int32_t p4_mcm_search(const char *cwd, const char *name, void *result);
int32_t p4_mcm_chdir(const char *cwd, const char *name, char *newCwd, size_t cap);
int32_t p4_mcm_read(const char *cwd, const char *name, void *buf, uint32_t offset, uint32_t size);
int32_t p4_mcm_mkdir(const char *cwd, const char *name);
int32_t p4_mcm_create(const char *cwd, const char *name);
int32_t p4_mcm_write(const char *cwd, const char *name, const void *data, uint32_t offset, uint32_t size);
int32_t p4_mcm_format(void);
void p4_mcm_report(void);
#endif
