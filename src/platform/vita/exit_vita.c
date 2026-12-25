/* The process ends with newlib's heap, locks and streams in place. newlib closes every stream in exit() and frees its heap in _exit (_free_vita_newlib), just
 * before sceKernelExitProcess, while other threads still run: SDL's audio thread mixes from the heap (a data abort once in about twenty exits on hardware,
 * 2026-12-25), the disc thread reads through a stream. The kernel stops the threads and takes the memory and the files back by itself, so nothing here
 * waits for a thread, and none has to stop first. */
#include <stdio.h>
#include <stdlib.h>

#include <psp2/kernel/processmgr.h>

/* exit() and a return from main: the last exit handler, so newlib's closing of the streams is never reached. */
static void leave(int status, void *unused)
{
    (void)unused;
    fflush(NULL);
    sceKernelExitProcess(status);
}

/* A constructor registers it before main registers any other: exit handlers run last to first. */
static __attribute__((constructor)) void leave_last(void)
{
    on_exit(leave, NULL);
}

/* _exit(), which runs no exit handler, and an exit() on a second thread while the first is in leave (the link wraps newlib's own: cmake/vita-link.cmake).
 * abort() never comes here on hardware: newlib's raise stops the process on an undefined instruction, which leaves a crash dump. */
void __wrap__free_vita_newlib(void)
{
}
