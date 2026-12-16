/* p3pmu.skprx (p3pmu.h): the Cortex-A9 performance monitor (PMU) for the game's development diagnostics (#79). The VPK carries it beside the eboot; the safe
 * eboot cannot load a kernel module itself (taiHEN's taihenUnsafe library refuses a safe self), so it is listed under *KERNEL in ux0:tai/config.txt, as
 * kubridge is, and pmu_vita.c only tries a load at run time when no resident plugin answers. Its syscalls read the calling core's PMU: user code never
 * executes a PMU instruction, so nothing depends on PMUSERENR, which the kernel may set per thread (SceLibKernel has sceKernelGetPMUSERENR).
 *
 * The PMU is per core and nothing here follows threads: a read gives the core it ran on and that core's arm epoch, and the reader keeps only spans that
 * stayed on one core (pmu_span.h). Each core is armed by its first read, and again by any read that finds the setup changed. Overflow interrupts stay off.
 *
 * Register encodings: ARMv7-A ARM, C12.8 (PMUv1, CP15 c9); the Cortex-A9 TRM r2p2, chapter 11. */
#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/sysroot.h>

#include "p3pmu.h"

#define ALL_COUNTERS (0x80000000u | ((1u << P3PMU_EVENTS) - 1u))
#define PMCR_E 0x1u
#define PMCR_P 0x2u
#define PMCR_C 0x4u
#define PMCR_D 0x8u

/* Cycles, then instructions through the rename stage, L1 data refills, L1 instruction refills, data-side and instruction-side stall cycles and branch
 * mispredicts (pmu_vita.h explains the choice); p3pmuConfigure replaces them. */
static uint32_t sEvents[P3PMU_EVENTS] = {0x68, 0x03, 0x01, 0x61, 0x60, 0x10};
static volatile uint32_t sGeneration = 1;
static uint32_t sCoreGeneration[P3PMU_CORES];
static uint32_t sEpoch[P3PMU_CORES];
static P3PmuCore sCores[P3PMU_CORES];
static uint32_t sMidr, sPmcr;
/* 0 until the first syscall looks, then 1 with a Cortex-A9 PMU of enough counters, -1 without. */
static volatile int sPresent;

static inline uint32_t read_midr(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c0, c0, 0" : "=r"(v));
    return v;
}

static inline uint32_t read_pmcr(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c9, c12, 0" : "=r"(v));
    return v;
}

static inline void write_pmcr(uint32_t v) { __asm__ volatile("mcr p15, 0, %0, c9, c12, 0" ::"r"(v)); }

static inline uint32_t read_cntenset(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c9, c12, 1" : "=r"(v));
    return v;
}

static inline void write_cntenset(uint32_t v) { __asm__ volatile("mcr p15, 0, %0, c9, c12, 1" ::"r"(v)); }
static inline void write_cntenclr(uint32_t v) { __asm__ volatile("mcr p15, 0, %0, c9, c12, 2" ::"r"(v)); }
static inline void write_ovsr(uint32_t v) { __asm__ volatile("mcr p15, 0, %0, c9, c12, 3" ::"r"(v)); }

static inline void select_counter(uint32_t i)
{
    __asm__ volatile("mcr p15, 0, %0, c9, c12, 5\n\tisb" ::"r"(i) : "memory");
}

static inline uint32_t read_ccnt(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c9, c13, 0" : "=r"(v));
    return v;
}

static inline uint32_t read_evtyper(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c9, c13, 1" : "=r"(v));
    return v;
}

static inline void write_evtyper(uint32_t v) { __asm__ volatile("mcr p15, 0, %0, c9, c13, 1" ::"r"(v)); }

static inline uint32_t read_evcntr(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c9, c13, 2" : "=r"(v));
    return v;
}

static inline uint32_t read_userenr(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c9, c14, 0" : "=r"(v));
    return v;
}

static inline uint32_t read_intenset(void)
{
    uint32_t v;
    __asm__ volatile("mrc p15, 0, %0, c9, c14, 1" : "=r"(v));
    return v;
}

static inline void write_intenclr(uint32_t v) { __asm__ volatile("mcr p15, 0, %0, c9, c14, 2" ::"r"(v)); }

/* With interrupts off on `core`. */
static void arm(int core)
{
    P3PmuCore *c = &sCores[core];

    if (!c->armed) {
        c->armed = 1;
        c->pmcr = read_pmcr();
        c->cntenset = read_cntenset();
        c->userenr = read_userenr();
        c->intenset = read_intenset();
    } else {
        c->rearms++;
    }
    write_cntenclr(ALL_COUNTERS);
    write_intenclr(ALL_COUNTERS);
    for (uint32_t i = 0; i < P3PMU_EVENTS; i++) {
        select_counter(i);
        write_evtyper(sEvents[i]);
    }
    write_ovsr(ALL_COUNTERS);
    write_pmcr(PMCR_E | PMCR_P | PMCR_C);
    write_cntenset(ALL_COUNTERS);
    __asm__ volatile("isb" ::: "memory");
    sCoreGeneration[core] = sGeneration;
    sEpoch[core]++;
}

static int setup_intact(int core)
{
    const uint32_t pmcr = read_pmcr();

    return sCoreGeneration[core] == sGeneration && (pmcr & (PMCR_E | PMCR_D)) == PMCR_E && (read_cntenset() & ALL_COUNTERS) == ALL_COUNTERS;
}

/* 1 when every counter still counts its event. */
static int read_counters(P3PmuSample *s)
{
    int intact = 1;

    s->cycles = read_ccnt();
    for (uint32_t i = 0; i < P3PMU_EVENTS; i++) {
        select_counter(i);
        intact &= (read_evtyper() & 0xffu) == sEvents[i];
        s->events[i] = read_evcntr();
    }
    return intact;
}

/* Not in module_start: under enso, taiHEN starts the *KERNEL plugins of ux0:tai/config.txt before the shell exists. Vita3K loads and starts kernel modules too,
 * but its CPU raises an undefined instruction for the PMU registers and MIDR (vita3k/cpu/src/dynarmic_cpu.cpp, ArmDynarmicCP15), so CP15 is touched only
 * where the shell runs: always on a Vita while an app calls in, never in Vita3K, which answers 0 for a kernel function it lacks, this one included. Two
 * cores that look at once both read the same registers. */
static int present(void)
{
    if (sPresent == 0) {
        if (ksceKernelSysrootGetShellPid() <= 0) {
            sPresent = -1;
        } else {
            sMidr = read_midr();
            sPmcr = read_pmcr();
            sPresent = (sMidr & 0xff00fff0u) == 0x4100c090u && ((sPmcr >> 11) & 0x1fu) >= P3PMU_EVENTS ? 1 : -1;
        }
    }
    return sPresent > 0;
}

int p3pmuRead(P3PmuSample *out)
{
    P3PmuSample s;
    uint32_t state;
    int core, result;
    SceKernelIntrStatus intr;

    ENTER_SYSCALL(state);
    if (!present()) {
        EXIT_SYSCALL(state);
        return P3PMU_ERROR_NO_PMU;
    }
    intr = ksceKernelCpuSuspendIntr();
    core = ksceKernelCpuId();
    if (core < 0 || core >= P3PMU_CORES) {
        ksceKernelCpuResumeIntr(intr);
        EXIT_SYSCALL(state);
        return -1;
    }
    if (!setup_intact(core)) {
        arm(core);
    }
    if (!read_counters(&s)) {
        arm(core);
        read_counters(&s);
    }
    s.cpu = (uint32_t)core;
    s.epoch = sEpoch[core];
    ksceKernelCpuResumeIntr(intr);
    result = ksceKernelCopyToUser(out, &s, sizeof s);
    EXIT_SYSCALL(state);
    return result;
}

int p3pmuConfigure(const uint32_t *events)
{
    uint32_t chosen[P3PMU_EVENTS];
    uint32_t state;
    int result;

    ENTER_SYSCALL(state);
    if (!present()) {
        EXIT_SYSCALL(state);
        return P3PMU_ERROR_NO_PMU;
    }
    result = ksceKernelCopyFromUser(chosen, events, sizeof chosen);
    if (result >= 0) {
        for (int i = 0; i < P3PMU_EVENTS; i++) {
            sEvents[i] = chosen[i] & 0xffu;
        }
        __asm__ volatile("dmb" ::: "memory");
        sGeneration++;
    }
    EXIT_SYSCALL(state);
    return result;
}

int p3pmuInfo(P3PmuInfo *out)
{
    P3PmuInfo info;
    uint32_t state;
    int result;

    ENTER_SYSCALL(state);
    if (!present()) {
        EXIT_SYSCALL(state);
        return P3PMU_ERROR_NO_PMU;
    }
    info.magic = P3PMU_MAGIC;
    info.midr = sMidr;
    info.pmcr = sPmcr;
    for (int i = 0; i < P3PMU_EVENTS; i++) {
        info.events[i] = sEvents[i];
    }
    for (int i = 0; i < P3PMU_CORES; i++) {
        info.cores[i] = sCores[i];
    }
    result = ksceKernelCopyToUser(out, &info, sizeof info);
    EXIT_SYSCALL(state);
    return result;
}

int module_start(SceSize args, void *argp);
int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start")));
int module_start(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    return SCE_KERNEL_STOP_SUCCESS;
}
