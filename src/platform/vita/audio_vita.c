/* The audio thread's core (audio_vita.h). */
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>

#include "audio_vita.h"

static atomic_uint sBegun[4];

static void pin(SceUID thread)
{
    static const int masks[] = {SCE_KERNEL_CPU_MASK_USER_0, SCE_KERNEL_CPU_MASK_USER_1, SCE_KERNEL_CPU_MASK_USER_2};
    const char *core = getenv("P3VITA_AUDIO_CORE");
    int before, result;

    if (core == NULL || core[0] == '\0') {
        return;
    }
    if (core[0] < '0' || core[0] > '2' || core[1] != '\0') {
        fprintf(stderr, "p3vita: audio thread: P3VITA_AUDIO_CORE=%s is not a user core (0, 1 or 2): not pinned\n", core);
        return;
    }
    before = sceKernelGetThreadCpuAffinityMask(thread);
    result = sceKernelChangeThreadCpuAffinityMask(thread, masks[core[0] - '0']);
    fprintf(stderr, "p3vita: audio thread: pin to core %s: result 0x%08x, mask 0x%08x -> 0x%08x\n", core, (unsigned)result, (unsigned)before,
            (unsigned)sceKernelGetThreadCpuAffinityMask(thread));
}

void p3vita_audio_callback(void)
{
    static SceUID sThread; /* SDL makes a new thread when it opens the device again */
    const SceUID thread = sceKernelGetThreadId();
    const int core = sceKernelGetCpuId();

    if (thread != sThread) {
        sThread = thread;
        pin(thread);
    }
    if (core >= 0 && core < 4) {
        atomic_fetch_add_explicit(&sBegun[core], 1, memory_order_relaxed);
    }
}

void p3vita_audio_cores(unsigned begun[4])
{
    for (int i = 0; i < 4; i++) {
        begun[i] = atomic_exchange_explicit(&sBegun[i], 0, memory_order_relaxed);
    }
}
