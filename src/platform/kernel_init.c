/* PS2 boot, EE side (Persona 3 FES). overrides/00197030.c replaces kwlnInitPS2Systems: the IOP reset, module loading and RPC
 * binding need an IOP the port does not have, and the retail retry loops in that code wait for IOP replies that never arrive.
 * The override keeps the EE side (the TIMER0 handler, the timer registers, the frame counters, the pad and memory-card
 * start-up, the main thread id) and calls p3_platform_init below for the host side (settings, audio hooks, the disc mount).
 *
 * What is not run: sceSifInitRpc, sceSifInitIopHeap, sceSifRebootIop, sceSifSyncIop and the fifteen LOAD_IOP_MODULE calls
 * (SIO2MAN, SIO2D, PADMAN, DBCMAN, MC2_S1, LIBSD, CRI_ADXI, SDRDRV, MODHSYN, MODMSIN, MODSESQ, SKSOUND, SKHSYNTH x2, SKSESQ).
 * Their owners (pad, memory card, sound) are native; see docs/p3/M2-REPORT.md.
 */
#include "p4pc/dt.h"
#include <stdint.h>
#include <stdio.h>
#if defined(__linux__) && !defined(__ANDROID__)   /* (bionic has backtrace only from API 33: the Android build leaves the caller out) */
#include <execinfo.h>
#endif
#include <stdlib.h>
#include <string.h>

#include "p4pc/gmem.h"
#include "p4pc/platform.h"
#include "p4pc/vblank_hook.h"
#include "p4pc/pace.h"
#include "config/p4cfg.h"
#include "pad/pad_sdl.h"
#include "p4pc/game_skills_native.h"
#include "p4pc/game_passive_grant.h"
#include "sound/p4snd.h"

/* TIMER0 callback that kwlnInitIop registers (overrides/00100310.c). */
extern int32_t kwlnHandleTimerInterrupt(int32_t arg0);

extern int func_00510460(int mode);
extern void memcardInitBackend(void);
extern void sdkPadInit(void);
extern int32_t (**chkmemInitRenderWareMemoryFunctions(void))(uint32_t);

/* kwln globals that kwlnInitIop clears (defined by the kwln unit, retail data). */
#define p4only_iGpffffb19c P4_GPDATA(int32_t, 0xb19c)
#define p4only_iGpffffb1a0 P4_GPDATA(int32_t, 0xb1a0)
#define p4only_iGpffffb214 P4_GPDATA(int32_t, 0xb214)

#define EE_T0_COUNT 0x10000000u
#define EE_T0_MODE 0x10000010u
#define EE_T0_COMP 0x10000020u
#define EE_T0_HOLD 0x10000030u
#define INTC_TIMER0 9

/* Boot has two COUNT reads separated by RpRandomSeed's 310 warmup draws.
 * The virtual scheduler cannot advance during that straight-line native work.
 * Retail's read-only trace observes 0x14bc -> 0x16c3 (519 TIMER0 ticks).
 * Fold that measured EE execution time into the second MMIO read, not either
 * RNG function. All normal boots use this; the differential harness is uninvolved.
 * The next kwlnRunFrame resets COUNT and changes MODE to 0x83 before its first
 * profiling read, so the boot progression must not repeat on later frames. */
static unsigned sTimer0BootReads;

void p4pc_timer0_boot_reset(uint32_t initial_count) {
    sTimer0BootReads=0;
    P4_G32(EE_T0_COUNT)=initial_count&0xffffu;
}

uint32_t p4pc_timer0_boot_count(void) {
    if (sTimer0BootReads==1) P4_G32(EE_T0_COUNT)=(P4_G32(EE_T0_COUNT)+0x207u)&0xffffu;
    if (sTimer0BootReads<2) sTimer0BootReads++;
    return P4_G32(EE_T0_COUNT);
}

/* P4PC_LOG_RANDOM=1: one line per RpRandomSeed (the boot seed, the floor builder's seed): the seed, the generator draws since the previous seed and the flip,
 * for comparing with retail's `p4hook --call-trace 003b6f00:FILE --call-count 003b7060` (draws=). */
uint32_t p4pc_rng_draws;
void p4pc_rng_note(int32_t seed) {
    static int on = -1;
    static uint32_t last;
    if (on < 0) on = getenv("P4PC_LOG_RANDOM") != NULL;
    if (on) fprintf(stderr, "p4pc: RngSeed seed=%08x draws=%u since_last=%u flip=%u\n", (uint32_t)seed, p4pc_rng_draws, p4pc_rng_draws - last, p4pc_flip_count());
    last = p4pc_rng_draws;
}

/* P4PC_LOG_RANDOM=N: also the value of every draw from draw number 311 on (after the boot seed's own 310) up to N, as `RngDraw n value flip=f`.
 * P4PC_LOG_RNG=1 (or the input script's `rnglog 1` .. `rnglog 0`, a window of a route) logs every draw of BOTH generators of the retail oracle (docs/p3/ORACLE.md "RNG-aligned battle
 * comparison"): `RngDraw n value flip=f` (RpRandom: the P4 RW library's function bound at 0x00488f30 calls this) and `EffRng n value flip=f` (effMiscRand, below). */
static int sRngLog = -1;
int p4pc_rng_log = 1;   /* RpRandom calls p4pc_rng_value while this is not 0: the first call clears it when neither log is asked for */
void p4pc_rng_log_set(int on) { sRngLog = on; p4pc_rng_log = 1; }
static int rngLogOn(void) {
    if (sRngLog < 0) sRngLog = getenv("P4PC_LOG_RNG") != NULL && atoi(getenv("P4PC_LOG_RNG")) > 0;
    return sRngLog;
}
void p4pc_rng_value(uint32_t draw, uint32_t value) {
    static long limit = -1;
    if (limit < 0) limit = getenv("P4PC_LOG_RANDOM") ? strtol(getenv("P4PC_LOG_RANDOM"), NULL, 0) : 0;
    if ((limit > 1 && draw > 310 && draw <= (uint32_t)limit) || rngLogOn()) fprintf(stderr, "p4pc: RngDraw %u %08x flip=%u\n", draw, value, p4pc_flip_count());
    p4pc_rng_log = limit > 1 || rngLogOn();
}

/* P4PC_LOG_EFFRNG=N: the first N values of the effect generator (effMiscRand, FUN_00357fd0, the global state seeded once in mdlEffect.c) as
 * `EffRng n value flip=f`: the effects' random positions and spawn times come from this one stream, so a build whose effects look different has
 * drawn a different number of values before. (config/mirror_fixes_late.txt calls this from effMiscRand.) */
static uint32_t sEffDraws;
void p4pc_effrng_value(uint32_t value) {
    static long limit = -1;
    sEffDraws++;
    if (limit < 0) limit = getenv("P4PC_LOG_EFFRNG") ? strtol(getenv("P4PC_LOG_EFFRNG"), NULL, 0) : 0;
    if ((long)sEffDraws <= limit || rngLogOn()) fprintf(stderr, "p4pc: EffRng %u %08x flip=%u\n", sEffDraws, value, p4pc_flip_count());
}

extern int32_t p4pc_dcr_inject(uint32_t max, uint32_t value);   /* src/platform/pad/input_script.c: the retail outcome of this roll, or -1 */
uint32_t p4pc_dcr_value(uint32_t max, uint32_t value) {   /* datCalcRand (the battle's rolls): called after its effMiscRand draws; returns the roll to use */
    const int32_t inj = p4pc_dcr_inject(max, value);
    if (rngLogOn()) {
        void *bt[3] = {0, 0, 0};
        unsigned long caller = 0;
#if defined(__linux__) && !defined(__ANDROID__)
        /* the host address of datCalcRand's caller (backtrace: bt[0] is this function, bt[1] datCalcRand): tools/p3/oracle/hostsym.py turns it into a function of the binary (llvm-nm) */
        if (backtrace(bt, 3) >= 3) caller = (unsigned long)bt[2];
#endif
        fprintf(stderr, "p4pc: DatRand %u %u %d eff=%u flip=%u caller=%08lx\n", max, value, inj, sEffDraws, p4pc_flip_count(), caller);
    }
    return inj >= 0 ? (uint32_t)inj : value;
}

/* Persona 3 FES: the host-side part of kwlnInitPS2Systems (overrides/00197030.c). The IOP reset, module loads and RPC binds
 * (sceSifRebootIop, sceSifSyncIop, LOAD_IOP_MODULE, sceSifInitRpc/IopHeap) need an IOP the port does not have and are not run; what they
 * set up is provided by the natives of each module's owner (pad, memory card, CRI/sound drivers). Retail also mounts the disc here:
 * sceCdInit (func_00510460, src/platform/files/sce_cdvd.c) mounts the image and the override directory for the host VFS. */
void p3_platform_init(void) {
    p4cfg_load();
    p4snd_set_user_volume((float)p4cfg_float("audio.volume", 100.0) / 100.0f);
    p4snd_set_latency(p4cfg_get("audio.latency")); /* before the device opens (the first sound) */
    /* On a virtual clock the SPU2's playing time is the kernel's VBLANK periods (kernel_thread.c). */
    p4pc_vblank_period_hook = p4snd_virtual_tick;
    /* Paced practice play (p4pc_pace_request): audio follows the VBLANK periods, muted. */
    p4pc_pace_audio_hook = p4snd_set_frame_driven;
    func_00510460(0);
    p4pc_pad_autopress_set_clock(p4dt_input_clock);
}
