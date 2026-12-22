/* PS2 kernel entry points, ported as platform code.
 *
 * func_0050d658 is libkernl's init (_InitSys). It sets up the PS2 kernel's
 * thread, exception and timer state. The port has no PS2 kernel, and that state
 * is not modelled, so the call does nothing.
 *
 * func_005033e0 is a bare `syscall 100` stub (asm/code1.s). The kernel call it
 * makes is not modelled, so it does nothing.
 *
 * The malloc family (func_00520728, func_00520748, func_005209c0, func_0051fbb0)
 * is in kernel_heap.c + ee_heap.c: retail guest-word newlib over the boot arena.
 *
 * DMAC (AddDmacHandler, RemoveDmacHandler, EnableDmac, DisableDmac and the raw syscall wrappers
 * around INTC enable/disable): the same one-callback-per-cause tables, DMAC causes 0..15. The port
 * emulates no DMA channel, so a DMAC handler is registered and masked but never raised.
 *
 * INTC (AddIntcHandler, EnableIntc): a chain of up to INTC_CHAIN callbacks per cause, 0..31, run in
 * order when the cause is raised until one returns negative. The thread model (kernel_thread.c)
 * raises VBLANK_START at 60 Hz through p4pc_intc_raise, which also flips GS CSR.FIELD; the game puts
 * two handlers on it: the shadow module's field gate (FldShadow_PollIntcBit13, first, negative on
 * one field) and the sound server's wake-up (kwlnEnableInterrupts, last), so the sound server runs
 * on every second VBLANK.
 *
 * All of these are defined here rather than generated as traps, so start-up runs
 * past them. None stands in for unported game logic. */
#include <stdint.h>

#include "p4pc/platform.h"
#include "p4pc/guest.h"
#include "p4pc/tables.h"

#define P4PC_INTC_CAUSES 32
#define P4PC_DMAC_CAUSES 16

#define INTC_CHAIN 8
static int32_t (*intc_handler[P4PC_INTC_CAUSES][INTC_CHAIN])(int32_t);
static uint32_t intc_enabled;
static int32_t (*dmac_handler[P4PC_DMAC_CAUSES])(int32_t);
static uint32_t dmac_enabled;
static uint64_t intc_stat;
#define GS_CSR_FIELD (1ull << 13)
static uint64_t gs_csr_field = GS_CSR_FIELD;

uint32_t p4pc_game_frame_count(void) {
    return *(const uint32_t *)P4_G2H(0x007CE108u);
}

void func_0050d658(void) {}

void func_005033e0(int arg0) {
    (void)arg0;
}

/* libkernl DIntr (0x42ba20) and EIntr (0x42ba70): the game brackets critical sections
 * with them. Retail masks SR bit 0x10000 and returns 1 if interrupts were enabled before
 * the call, else 0. DI clears the bit and EI sets it. The port runs one host thread with
 * no interrupt dispatch, so only this flag is modelled. It starts enabled, as the kernel
 * leaves it after boot [INFERENCE: the boot path sets no state, so enabled is the default]. */
uint32_t ps2_intr_enabled = 1;   /* H_ChkMem_* switch it in line (config/mirror_fixes.txt) */

int32_t func_0050d3a0(void) {
    int32_t was = ps2_intr_enabled != 0;
    ps2_intr_enabled = 0;
    return was;
}

int32_t func_0050d3f0(void) {
    int32_t was = ps2_intr_enabled != 0;
    ps2_intr_enabled = 1;
    return was;
}

/* A handler's id is cause + 32 * its slot in the chain, so the first handler of a cause has the cause as
 * its id. `next` is where the new handler goes: 0 first, -1 last (what func_004fa4b8 passes); any other
 * value would name an existing handler to insert before, which is not modelled. */
int32_t p4pc_intc_add_handler(int32_t cause, int32_t (*handler)(int32_t), int32_t next) {
    int32_t n = 0, i;
    if (cause < 0 || cause >= P4PC_INTC_CAUSES || handler == NULL || (next != 0 && next != -1))
        return -1;
    while (n < INTC_CHAIN && intc_handler[cause][n] != NULL)
        n++;
    if (n == INTC_CHAIN)
        return -1;
    if (next == 0) {
        for (i = n; i > 0; i--)
            intc_handler[cause][i] = intc_handler[cause][i - 1];
        intc_handler[cause][0] = handler;
        return cause;
    }
    intc_handler[cause][n] = handler;
    return cause + P4PC_INTC_CAUSES * n;
}

int32_t p4pc_intc_disable(int32_t cause) {
    if (cause < 0 || cause >= P4PC_INTC_CAUSES)
        return -1;
    intc_enabled &= ~(1u << cause);
    return 0;
}

int32_t p4pc_intc_enable(int32_t cause) {
    if (cause < 0 || cause >= P4PC_INTC_CAUSES || intc_handler[cause][0] == NULL)
        return -1;
    intc_enabled |= 1u << cause;
    return 0;
}

/* Delivers an enabled cause through its ordered handler chain until a handler returns negative
 * (the EE kernel's rule). VBLANK_START also flips the GS display field (CSR.FIELD), even while
 * its interrupt is masked: the game's first VBLANK handler (FldShadow_PollIntcBit13) returns
 * negative on one field, so the handlers behind it (kwlnEnableInterrupts -> ADXM_ExecVint, the
 * CRI server wake-up) run on every second VBLANK, as on the console.
 * The INTC cause bit is set during delivery and cleared when the chain finishes. */
void p4pc_intc_raise(int32_t cause) {
    int32_t i;
    if (cause == 2)
        gs_csr_field ^= GS_CSR_FIELD;
    if (cause < 0 || cause >= P4PC_INTC_CAUSES || !(intc_enabled & (1u << cause)))
        return;
    intc_stat |= 1ull << cause;
    for (i = 0; i < INTC_CHAIN && intc_handler[cause][i] != NULL; i++) {
        if (intc_handler[cause][i](cause) < 0)
            break;
    }
    intc_stat &= ~(1ull << cause);
}

int32_t p4pc_intc_is_enabled(int32_t cause) {
    return cause >= 0 && cause < P4PC_INTC_CAUSES && (intc_enabled & (1u << cause)) != 0;
}

/* INTC_STAT is at 0x1000f000, distinct from GS CSR at 0x12001000. */
uint64_t p4pc_intc_stat_read(void) {
    return intc_stat;
}

/* GS CSR (0x12001000): only FIELD (bit 13) is modelled. */
uint64_t p4pc_gs_csr_read(void) {
    return gs_csr_field;
}

/* INTC syscall wrappers at their retail addresses. AddIntcHandler (0x4214c0, syscall 0x10)
 * returns the handler's id on success (the cause for the first handler of a cause). RemoveIntcHandler
 * (0x4214e0, syscall 0x11) takes that id and unlinks the handler; an id that does not name a live
 * handler of the cause is refused. EnableIntc
 * (0x422328) brackets the enable with DIntr/EIntr only when interrupts were enabled, as the
 * retail wrapper does. Failures return -1. */
int32_t func_00502e40(int32_t cause, int32_t (*handler)(int32_t), int32_t next) {
    return p4pc_intc_add_handler(cause, handler, next);
}

int32_t RemoveIntcHandler(int32_t cause, int32_t handle) {
    int32_t slot, i;
    if (cause < 0 || cause >= P4PC_INTC_CAUSES || handle < 0 || handle % P4PC_INTC_CAUSES != cause)
        return -1;
    slot = handle / P4PC_INTC_CAUSES;
    if (slot >= INTC_CHAIN || intc_handler[cause][slot] == NULL)
        return -1;
    for (i = slot; i < INTC_CHAIN - 1; i++)
        intc_handler[cause][i] = intc_handler[cause][i + 1];
    intc_handler[cause][INTC_CHAIN - 1] = NULL;
    if (intc_handler[cause][0] == NULL)
        intc_enabled &= ~(1u << cause);
    return 0;
}

int32_t func_00503ca8(int32_t cause) {
    int32_t was = ps2_intr_enabled != 0;
    int32_t r;

    if (was)
        func_0050d3a0();
    r = p4pc_intc_enable(cause);
    if (was)
        func_0050d3f0();
    return r;
}

/* DMAC enable mask. The kernel's EnableDmac/DisableDmac syscalls (0x421540/0x421550) switch a
 * DMA channel cause on or off; the port has no DMA interrupt delivery, so only the mask is
 * modelled. */
static uint32_t dmac_enabled;

/* func_00503c40 is the DisableIntc wrapper: DIntr when interrupts are enabled, the syscall
 * (0x421530), then EIntr again. The syscall clears the cause's enable bit; a cause outside
 * 0..31 is refused with -1, as EnableIntc does. */
int32_t func_00503c40(int32_t cause) {
    int32_t was = ps2_intr_enabled != 0;
    int32_t r = 0;

    if (was)
        func_0050d3a0();
    if (cause < 0 || cause >= P4PC_INTC_CAUSES)
        r = -1;
    else
        intc_enabled &= ~(1u << cause);
    if (was)
        func_0050d3f0();
    return r;
}

/* func_00503d10 is the DisableDmac wrapper around syscall 0x421550, bracketed like
 * func_00503c40. */
int32_t func_00503d10(int32_t cause) {
    int32_t was = ps2_intr_enabled != 0;
    int32_t r = 0;

    if (was)
        func_0050d3a0();
    if (cause < 0 || cause >= 32)
        r = -1;
    else
        dmac_enabled &= ~(1u << cause);
    if (was)
        func_0050d3f0();
    return r;
}

/* Raw EE kernel syscall wrappers at their retail addresses (libkernl, each `li v1,N; syscall`).
 * Failures return -1; success returns 0 (AddDmacHandler returns the cause as its handle), the
 * convention of the INTC wrappers above. */

/* AddDmacHandler (0x12). One handler per cause; chaining (next != 0) is not modelled. */
int32_t func_00502e80(int32_t cause, int32_t (*handler)(int32_t), int32_t next) {
    if (cause < 0 || cause >= P4PC_DMAC_CAUSES || handler == NULL || next != 0)
        return -1;
    if (dmac_handler[cause] != NULL)
        return -1;
    dmac_handler[cause] = handler;
    return cause;
}

/* RemoveDmacHandler (0x13) takes the handle AddDmacHandler returned (the cause). */
int32_t func_00502e90(int32_t cause, int32_t handle) {
    if (handle != cause || cause < 0 || cause >= P4PC_DMAC_CAUSES || dmac_handler[cause] == NULL)
        return -1;
    dmac_handler[cause] = NULL;
    dmac_enabled &= ~(1u << cause);
    return 0;
}

/* EnableIntc (0x14) and DisableIntc (0x15), the unbracketed syscalls; func_00503ca8 above is the
 * libkernl EnableIntc that wraps the enable in DIntr/EIntr. The i-variants (-26, -27) are the
 * same operation from interrupt context. */
int32_t func_00502ea0(int32_t cause) { return p4pc_intc_enable(cause); }
int32_t func_00502eb0(int32_t cause) { return p4pc_intc_disable(cause); }
int32_t func_00502f00(int32_t cause) { return p4pc_intc_enable(cause); }
int32_t func_00502f10(int32_t cause) { return p4pc_intc_disable(cause); }

/* EnableDmac (0x16), DisableDmac (0x17) and their i-variants (-28, -29). Enabling needs a
 * handler, as for INTC. */
static int32_t dmac_enable(int32_t cause) {
    if (cause < 0 || cause >= P4PC_DMAC_CAUSES || dmac_handler[cause] == NULL)
        return -1;
    dmac_enabled |= 1u << cause;
    return 0;
}

static int32_t dmac_disable(int32_t cause) {
    if (cause < 0 || cause >= P4PC_DMAC_CAUSES)
        return -1;
    dmac_enabled &= ~(1u << cause);
    return 0;
}

int32_t func_00502ec0(int32_t cause) { return dmac_enable(cause); }
int32_t func_00502ed0(int32_t cause) { return dmac_disable(cause); }
int32_t func_00502f20(int32_t cause) { return dmac_enable(cause); }
int32_t func_00502f30(int32_t cause) { return dmac_disable(cause); }

/* SifDmaStat (0x76): the state of a SIF DMA transfer id. SifSetDma (func_00506088,
 * src/platform/sound/sdr_mem.c) copies in the call and queues nothing, so every id is already
 * complete, which the callers (the sound command loop in sdkSndcom) read as a negative result. */
int32_t func_00503500(int32_t id) {
    (void)id;
    return -1;
}

/* Syscall 0x56 (func_0050cd70 range-checks its argument to 13..47 and forwards it). Nothing
 * reaches it and the call is not identified, so it reports failure. */
int32_t func_0050cd60(int32_t arg) {
    (void)arg;
    return -1;
}

/* func_00503a58 (retail 0x00503A58): SyncDCache(start, end). It rounds both addresses down to 64 bytes and
 * writes the data cache lines back (func_00503af0, syscall), with interrupts off around it. The host has
 * one coherent cache and no DMA reading stale lines, so there is nothing to write back. */
void func_00503a58(uint32_t start, uint32_t end) {   /* a range of guest addresses: integers, nothing dereferences them */
    (void)start;
    (void)end;
}

/* func_00503b98 (retail 0x00503B98): the sibling of SyncDCache for the range that writes the data cache lines back and invalidates them
 * (func_005039b0 instead of func_00503af0): it rounds both addresses down to 64 bytes and runs the cache operation with interrupts
 * off around it. The host has one coherent cache, so there is nothing to do (the geometry and sector native reads call it after
 * filling a mesh block). */
void func_00503b98(uint32_t start, uint32_t end) {
    (void)start;
    (void)end;
}
