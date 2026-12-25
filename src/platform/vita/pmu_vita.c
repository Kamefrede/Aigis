/* p3pmu.skprx from user code (pmu_vita.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/appmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <taihen.h>

#include "import_vita.h"
#include "pmu_vita.h"

/* taiHEN's own error codes (taiHEN's taihen.h; VitaSDK's copy lacks them). */
#define TAI_ERROR_NOT_ALLOWED ((int)0x90010009)

#define LOOP_ITERATIONS 1000000u
#define LOOP_INSTRUCTIONS (LOOP_ITERATIONS * 10u)
#define WALK_BYTES (1024u * 1024u)
#define WALK_LINE 32u
#define WALK_PASSES 4u
#define TRIES 5

static P3PmuInfo sInfo;

/* The plugin's answer: 1 with its info, 0 when it reports no PMU (`*result` P3PMU_ERROR_NO_PMU), -1 when nothing answered. Without the
 * plugin a call would jump to address 0 on a Vita (import_vita.h); in Vita3K it answers 0 and leaves the info untouched. */
static int ask(int *result)
{
    memset(&sInfo, 0, sizeof sInfo);
    *result = p3vita_import_missing((const uint32_t *)(uintptr_t)p3pmuInfo) ? -1 : p3pmuInfo(&sInfo);
    if (*result == 0 && sInfo.magic == P3PMU_MAGIC) {
        return 1;
    }
    return *result == P3PMU_ERROR_NO_PMU ? 0 : -1;
}

/* The six events of P3VITA_PMU_EVENTS=68,03,05,... (hexadecimal), else the plugin's own six: the resident plugin keeps an earlier run's choice. */
static void choose_events(void)
{
    static const uint32_t own[P3PMU_EVENTS] = {0x68, 0x03, 0x01, 0x61, 0x60, 0x10};
    const char *wanted = getenv("P3VITA_PMU_EVENTS");
    unsigned e[P3PMU_EVENTS];
    uint32_t chosen[P3PMU_EVENTS];
    int result;

    memcpy(chosen, own, sizeof chosen);
    if (wanted != NULL && sscanf(wanted, "%x,%x,%x,%x,%x,%x", &e[0], &e[1], &e[2], &e[3], &e[4], &e[5]) == P3PMU_EVENTS) {
        for (int i = 0; i < P3PMU_EVENTS; i++) {
            chosen[i] = e[i];
        }
    }
    if (memcmp(chosen, sInfo.events, sizeof chosen) != 0) {
        p3pmuConfigure(chosen);
        ask(&result);
    }
}

int p3vita_pmu_open(char *why, size_t capacity)
{
    char title[16] = "", path[64];
    int result, answer;
    SceUID module;

    answer = ask(&result);
    if (answer > 0) {
        choose_events();
        return 1;
    }
    if (answer == 0) {
        snprintf(why, capacity, "p3pmu.skprx is loaded but finds no Cortex-A9 PMU (an emulator)");
        return 0;
    }
    sceAppMgrAppParamGetString(0, 12, title, sizeof title);
    snprintf(path, sizeof path, "ux0:app/%s/p3pmu.skprx", title);
    module = taiLoadStartKernelModule(path, 0, NULL, 0);
    if (module < 0) {
        snprintf(why, capacity, "cannot load %s: 0x%08x%s; list it under *KERNEL in ux0:tai/config.txt and reboot", path, (unsigned)module,
                 module == TAI_ERROR_NOT_ALLOWED ? " (a safe self may not load kernel modules)" : "");
        return 0;
    }
    answer = ask(&result);
    if (answer > 0) {
        choose_events();
        return 1;
    }
    if (answer == 0) {
        snprintf(why, capacity, "loaded %s (0x%08x) but it finds no Cortex-A9 PMU (an emulator)", path, (unsigned)module);
    } else {
        snprintf(why, capacity, "loaded %s (0x%08x) but its syscalls stay unbound (0x%08x): the next launch finds it resident", path, (unsigned)module,
                 (unsigned)result);
    }
    return 0;
}

const uint32_t *p3vita_pmu_events(void)
{
    return sInfo.events;
}

int p3vita_pmu_point(P3PmuPoint *out)
{
    SceKernelThreadInfo info = {.size = sizeof info};
    int result;

    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) {
        return -1;
    }
    result = p3pmuRead(&out->pmu);
    if (result < 0) {
        return result;
    }
    out->runUs = info.runClocks;
    out->moves = (uint32_t)info.changeCpuCount;
    out->mhz = (uint32_t)scePowerGetArmClockFrequency();
    out->wallUs = sceKernelGetProcessTimeWide();
    return 0;
}

/* Ten instructions an iteration: eight dependent adds, the count and the branch back. */
static void known_loop(void)
{
    uint32_t n = LOOP_ITERATIONS, x = 0;

    __asm__ volatile(".syntax unified\n"
                     "1:\n\t"
                     "add %1, %1, #1\n\tadd %1, %1, #1\n\tadd %1, %1, #1\n\tadd %1, %1, #1\n\t"
                     "add %1, %1, #1\n\tadd %1, %1, #1\n\tadd %1, %1, #1\n\tadd %1, %1, #1\n\t"
                     "subs %0, %0, #1\n\t"
                     "bne 1b"
                     : "+r"(n), "+r"(x)
                     :
                     : "cc");
}

/* Every line of the buffer once a pass, 7919 lines apart (an odd step modulo a power of two visits all 32768 lines of 1 MiB): 253 KiB jumps leave the A9's prefetcher, which
 * follows strides within a page, nothing to fetch ahead, so each load is a demand miss of the 32 KiB L1. */
static uint32_t walk(const volatile uint8_t *buffer)
{
    const uint32_t lines = WALK_BYTES / WALK_LINE;
    uint32_t sum = 0;

    for (uint32_t pass = 0; pass < WALK_PASSES; pass++) {
        for (uint32_t i = 0, line = 0; i < lines; i++, line = (line + 7919u) & (lines - 1u)) {
            sum += buffer[line * WALK_LINE];
        }
    }
    return sum;
}

/* `run` between two points of the calling thread until the span is clean: 1 with its totals, 0 when no try was. */
static int measure(void (*run)(void *), void *arg, P3PmuTotals *out)
{
    for (int i = 0; i < TRIES; i++) {
        P3PmuPoint a, b;

        memset(out, 0, sizeof *out);
        if (p3vita_pmu_point(&a) < 0) {
            return 0;
        }
        run(arg);
        if (p3vita_pmu_point(&b) < 0) {
            return 0;
        }
        if (p3pmu_span_add(out, &a, &b) == P3PMU_CLEAN) {
            return 1;
        }
    }
    return 0;
}

static void run_loop(void *arg)
{
    (void)arg;
    known_loop();
}

static void run_walk(void *arg)
{
    volatile uint32_t sink = walk(arg);

    (void)sink;
}

static int event_index(uint32_t event)
{
    for (int i = 0; i < P3PMU_EVENTS; i++) {
        if (sInfo.events[i] == event) {
            return i;
        }
    }
    return -1;
}

/* What each core's PMU held before the plugin first armed it, and how often it found its setup gone since. */
static void say_cores(void (*say)(const char *line))
{
    char line[512];
    int result, n;

    if (ask(&result) <= 0) {
        say("pmu: the plugin stopped answering");
        return;
    }
    n = snprintf(line, sizeof line, "pmu: midr=0x%08x pmcr=0x%08x", (unsigned)sInfo.midr, (unsigned)sInfo.pmcr);
    for (int i = 0; i < P3PMU_CORES && n > 0 && (size_t)n < sizeof line; i++) {
        const P3PmuCore *c = &sInfo.cores[i];

        n += snprintf(line + n, sizeof line - (size_t)n, " core%d=%s/pmcr=0x%x/cnten=0x%x/userenr=0x%x/inten=0x%x/rearms=%u", i, c->armed ? "armed" : "unused",
                      (unsigned)c->pmcr, (unsigned)c->cntenset, (unsigned)c->userenr, (unsigned)c->intenset, (unsigned)c->rearms);
    }
    say(line);
}

void p3vita_pmu_self_test(void (*say)(const char *line))
{
    const int instructions = event_index(0x68), refills = event_index(0x03);
    char line[512];
    uint8_t *buffer;
    P3PmuTotals t;

    if (instructions < 0 || refills < 0) {
        say("pmu self-test: skipped, the counters do not count 0x68 and 0x03");
        return;
    }
    if (!measure(run_loop, NULL, &t)) {
        say("pmu self-test loop: no clean span in 5 tries");
    } else {
        snprintf(line, sizeof line, "pmu self-test loop: expect ev68=%u got ev68=%llu cycles=%llu cpi=%.3f ratio=%.3f", (unsigned)LOOP_INSTRUCTIONS,
                 (unsigned long long)t.events[instructions], (unsigned long long)t.cycles,
                 t.events[instructions] != 0 ? (double)t.cycles / (double)t.events[instructions] : 0.0,
                 t.ownCycles != 0 ? (double)t.cycles / (double)t.ownCycles : 0.0);
        say(line);
    }
    buffer = malloc(WALK_BYTES);
    if (buffer == NULL) {
        say("pmu self-test walk: no 1 MiB buffer");
        say_cores(say);
        return;
    }
    memset(buffer, 1, WALK_BYTES);
    if (!measure(run_walk, buffer, &t)) {
        say("pmu self-test walk: no clean span in 5 tries");
    } else {
        snprintf(line, sizeof line, "pmu self-test walk: expect ev03=%u got ev03=%llu cycles=%llu cycles/refill=%.1f ratio=%.3f",
                 (unsigned)(WALK_BYTES / WALK_LINE * WALK_PASSES), (unsigned long long)t.events[refills], (unsigned long long)t.cycles,
                 t.events[refills] != 0 ? (double)t.cycles / (double)t.events[refills] : 0.0, t.ownCycles != 0 ? (double)t.cycles / (double)t.ownCycles : 0.0);
        say(line);
    }
    free(buffer);
    say_cores(say);
}
