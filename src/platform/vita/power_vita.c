/* Clocks and power (power_vita.h). */
#include <stdio.h>
#include <stdlib.h>

#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include "diag_vita.h"
#include "power_vita.h"

void p3vita_power_context(char *out, size_t size)
{
    const int temp = scePowerGetBatteryTemp();

    snprintf(out, size, "arm=%d bus=%d gpu=%d xbar=%d battery=%d%% battery-temp=%d.%02dC", scePowerGetArmClockFrequency(), scePowerGetBusClockFrequency(),
             scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency(), scePowerGetBatteryLifePercent(), temp / 100, abs(temp % 100));
}

static void set_clocks(const char *wanted)
{
    int mhz[4] = {0, 0, 0, 0};
    int result[4] = {0, 0, 0, 0};
    char before[160], after[160];

    if (sscanf(wanted, "%d,%d,%d,%d", &mhz[0], &mhz[1], &mhz[2], &mhz[3]) < 1) {
        fprintf(stderr, "p3vita: clocks: P3VITA_CLOCKS=%s is not arm,bus,gpu,xbar in MHz: left as they are\n", wanted);
        return;
    }
    p3vita_power_context(before, sizeof before);
    if (mhz[0] > 0) {
        result[0] = scePowerSetArmClockFrequency(mhz[0]);
    }
    if (mhz[1] > 0) {
        result[1] = scePowerSetBusClockFrequency(mhz[1]);
    }
    if (mhz[2] > 0) {
        result[2] = scePowerSetGpuClockFrequency(mhz[2]);
    }
    if (mhz[3] > 0) {
        result[3] = scePowerSetGpuXbarClockFrequency(mhz[3]);
    }
    p3vita_power_context(after, sizeof after);
    fprintf(stderr, "p3vita: clocks: asked arm=%d bus=%d gpu=%d xbar=%d (0 leaves one), results 0x%x 0x%x 0x%x 0x%x; before %s; after %s\n", mhz[0], mhz[1], mhz[2], mhz[3],
            (unsigned)result[0], (unsigned)result[1], (unsigned)result[2], (unsigned)result[3], before, after);
}

void p3vita_power_movie_tick(void)
{
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
}

static int powertick_thread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    for (;;) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        sceKernelDelayThread(1000000);
    }
    return 0;
}

/* The game thread is the main thread, which the kernel may run on any user core. */
static void pin_game_thread(const char *core)
{
    static const int masks[] = {SCE_KERNEL_CPU_MASK_USER_0, SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2};
    const SceUID thread = sceKernelGetThreadId();
    const int before = sceKernelGetThreadCpuAffinityMask(thread);
    int mask = 0, result;

    for (const char *c = core; *c != '\0'; c++) {
        if (*c < '0' || *c > '2') {
            fprintf(stderr, "p3vita: game thread: P3VITA_GAME_CORE=%s is not user cores (0, 1, 2 or several, as 02): not pinned\n", core);
            return;
        }
        mask |= masks[*c - '0'];
    }
    result = sceKernelChangeThreadCpuAffinityMask(thread, mask);
    fprintf(stderr, "p3vita: game thread: cores %s: result 0x%08x, mask 0x%08x -> 0x%08x\n", core, (unsigned)result, (unsigned)before,
            (unsigned)sceKernelGetThreadCpuAffinityMask(thread));
}

void p3vita_power_start(void)
{
    const char *clocks = getenv("P3VITA_CLOCKS");
    const char *core = getenv("P3VITA_GAME_CORE");

    if (core != NULL && core[0] != '\0') {
        pin_game_thread(core);
    }

    if (clocks != NULL && clocks[0] != '\0') {
        set_clocks(clocks);
    }
    if (p3vita_diag("powertick")) {
        /* Above the game's threads, as the heartbeat's: a busy game thread must not hold the tick back. */
        const SceUID thread = sceKernelCreateThread("p3vita powertick", powertick_thread, 0x10000100 - 32, 16 * 1024, 0, SCE_KERNEL_THREAD_CPU_AFFINITY_MASK_DEFAULT, NULL);

        if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
            fprintf(stderr, "p3vita: powertick: cannot start its thread: 0x%08x\n", (unsigned)thread);
            return;
        }
        fprintf(stderr, "p3vita: powertick: sceKernelPowerTick once a second\n");
    }
}
