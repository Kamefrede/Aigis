/* POSIX calls of the platform layer that VitaSDK's newlib does not have. Each belongs to a subsystem not ported to the Vita yet and stops there (unported.c): the update
 * check (p4update_net.c spawns curl), the file system (vfs.c and p4iso.c share descriptors), diagnostics (p4diag.c reads /proc/self/exe) and the sampling profiler (profile.c). */
#include <stdio.h>
#include <sys/types.h>

#include "unported.h"

struct posix_spawn_file_actions;
struct posix_spawnattr;

int posix_spawn_file_actions_init(void *actions) { (void)actions; p4_vita_unported("the update check (spawning curl)", __func__); }
int posix_spawn_file_actions_destroy(void *actions) { (void)actions; p4_vita_unported("the update check (spawning curl)", __func__); }
int posix_spawn_file_actions_adddup2(void *actions, int fd, int target) { (void)actions; (void)fd; (void)target; p4_vita_unported("the update check (spawning curl)", __func__); }
int posix_spawn_file_actions_addopen(void *actions, int fd, const char *path, int flags, mode_t mode)
{
    (void)actions; (void)fd; (void)path; (void)flags; (void)mode;
    p4_vita_unported("the update check (spawning curl)", __func__);
}
int posix_spawnp(pid_t *pid, const char *file, const void *actions, const void *attr, char *const argv[], char *const envp[])
{
    (void)pid; (void)file; (void)actions; (void)attr; (void)argv; (void)envp;
    p4_vita_unported("the update check (spawning curl)", __func__);
}
pid_t waitpid(pid_t pid, int *status, int options) { (void)pid; (void)status; (void)options; p4_vita_unported("the update check (spawning curl)", __func__); }
int dup2(int fd, int target) { (void)fd; (void)target; p4_vita_unported("the host file system (ux0:)", __func__); }
ssize_t readlink(const char *path, char *out, size_t capacity) { (void)path; (void)out; (void)capacity; p4_vita_unported("diagnostics (the executable's path)", __func__); }
void flockfile(FILE *stream) { (void)stream; p4_vita_unported("the sampling profiler", __func__); }
void funlockfile(FILE *stream) { (void)stream; p4_vita_unported("the sampling profiler", __func__); }
