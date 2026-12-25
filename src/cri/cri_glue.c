/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* Platform names the decomp's re4 CRI units call that have no retail address.
 *
 * re4/sj_crs.c writes the stream-joint critical section with the GameCube names
 * OSDisableInterrupts/OSRestoreInterrupts; adx_fcch.c calls DCInvalidateRange. On the PS2 the
 * critical section is DIntr/EIntr (func_0050d3a0/func_0050d3f0: DIntr returns whether interrupts
 * were enabled, EIntr enables). The host has coherent caches, so the cache call does nothing.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "p4pc/dt.h"
#include "p4pc/os.h"

extern int32_t func_0050d3a0(void);
extern int32_t func_0050d3f0(void);
extern int32_t func_00540560(void); /* adxm.c: the ADXM is set up */

int32_t OSDisableInterrupts(void)
{
    return func_0050d3a0();
}

int32_t OSRestoreInterrupts(int32_t level)
{
    if (level != 0) {
        func_0050d3f0();
    }
    return level;
}

void DCInvalidateRange(void *addr, uint32_t nbytes)
{
    (void)addr;
    (void)nbytes;
}

/* ---- ADXM (retail 0x004cb4xx..0x004cc3a4, the rest is in adxm.c) -----------------------------
 * Names the re4 mwsfd units call. Retail ADXM keeps its thread-setup flag at 0x00788648 (written
 * by the ADXM thread setup/shutdown at 0x004ccff8 and 0x004cd0b8, read by the thread bodies at
 * 0x0053FBF0 and 0x0053FDE8). ADXM_WaitVsync (0x00540FE0) arms the handshake word 0x0078869C and
 * sleeps; the server thread wakes the caller on its next pass (0x00540F60 clears the word). */
extern void func_00540098(void);

int32_t ADXM_IsSetupThrd(void)
{
    return *(volatile int32_t *)P4_G2H(0x00788648);
}

void ADXM_WaitVsync(void)
{
    volatile int32_t *armed = (volatile int32_t *)P4_G2H(0x0078869C);
    static unsigned early;

    if (p4_dt_active) {
        return; /* the 60 Hz mode (src/platform/dt.c): the flip of each update paces it; the CRI server's passes go on without waking the game thread */
    }
    *armed = 1;
    func_00540098();
    /* The server pass clears the word when it wakes us (0x00540F60). Still armed: the sleep ended at once on a wakeup that was
     * queued before. Returning then hung every async load on a slow machine: this wait is where the async loader thread gets the
     * CPU; the port's frame flip is itself a thread wait (retail polls the GS), so a late frame let the server queue the next
     * wakeup during the flip, the next call returned at once again, and so on for ever. So wait for the pass. */
    while (*armed == 1 && func_00540560()) { /* ADXM set up: its server passes run */
        early++;
        if (early == 1u || early % 1000u == 0u) {
            fprintf(stderr, "p4pc: ADXM_WaitVsync: a queued wakeup ended the wait; waiting for the server pass (%u)\n", early);
        }
        func_00540098();
    }
}

/* 0x00539858 ADX_GetCoefficient: the two ADX predictor coefficients (Q12) of a low-pass at
 * `cutoff` Hz for sample rate `sfreq`. Retail runs this in single precision with its own libm
 * cos (0x0052E6D8, translated in ee_libm.c: 18 of 20000 coefficient pairs differed by one with the host cosf) and sqrt.s (the launcher's p4pc_ee_sqrt), and
 * with the constant 0x40c90fda: 6.2831855f is 0x40c90fdb, which made 1 pair in 20000 differ. ovdiff -Q checks the pair against the retail code. With
 * a = sqrt(2) - cos(2 pi cutoff / sfreq) and k = sqrt(2) - 1:
 *   b = (a - sqrt((a + k)(a - k))) / k, c1 = 2b * 4096, c2 = -b^2 * 4096. */
extern float p4c_retail_cosf(float x) P4_ASM_LABEL("func_0052e6d8");

void ADX_GetCoefficient(int32_t cutoff, int32_t sfreq, int16_t *c1, int16_t *c2)
{
    float s2 = sqrtf(2.0f);
    float a = s2 - p4c_retail_cosf(((float)cutoff * 0x1.921fb4p+2f) / (float)sfreq);
    float k = s2 - 1.0f;
    float b = (a - sqrtf((a + k) * (a - k))) / k;

    *c1 = (int16_t)(int32_t)((b + b) * 4096.0f);
    *c2 = (int16_t)(int32_t)(-b * b * 4096.0f);
}
