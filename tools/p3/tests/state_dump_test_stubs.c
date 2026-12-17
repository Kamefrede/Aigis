/* FPU/kernel-only tests do not link the game or enable field-entry capture.
 * Fail if they unexpectedly enter that path; never fabricate a game snapshot. */
#include <stdint.h>
#include <stdlib.h>
int64_t calGetDayEntryByPhase(int32_t day, uint32_t phase)
{
    (void)day; (void)phase;
    abort();
}

#if defined(__APPLE__)
/* Mach-O has no undefined weak symbols, and Zig's linker (luau-zig/build.zig) has no -Wl,-U: kernel_thread.c's weak references to
 * p4cfg_player_run (the platform config, not linked here: a test run keeps the host clock) and kwlnTaskDumpAll (the decomp's task
 * dump, absent from the platform unit tests) would fail the link of every executable that takes this file. Weak definitions with the
 * answers an absent symbol gives; a build that links the real one (strong) wins. */
__attribute__((weak)) int p4cfg_player_run(void) { return 0; }
__attribute__((weak)) void kwlnTaskDumpAll(void) {}
#endif
