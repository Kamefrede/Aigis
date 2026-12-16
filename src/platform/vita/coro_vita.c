/* The p4_coro_* switch of include/p4pc/os.h on the Vita. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/threadmgr.h>

#include "p4pc/os.h"

/* ARM (AAPCS): the AArch64 scheme of os_posix.c. A suspended coroutine is its stack pointer; d8..d15, r4..r11 and lr (the callee-saved set; r12 keeps the frame 8-byte
 * aligned) sit in a 104-byte frame at it. Written in the instructions ARM and Thumb-2 share, so the switch works in whichever state GCC compiles this file.
 * The kernel stops the process (0x10006) when SP at a syscall, sleep or preemption leaves [TLS[3], TLS[2]), the thread's stack bounds in user-writable TLS, so
 * each coroutine carries its stack's bounds and a switch loads them, as SceFiber does (research/vita-port-lessons.md). The bounds are wide while SP moves: a
 * preemption between the SP write and the bounds write would otherwise stop the process. All coroutines run on one host thread. */
struct p4_coro {
    void *sp;
    uint32_t lo, hi;
};

static volatile uint32_t *tls_hi, *tls_lo;

static void p4_coro_set_bounds(const p4_coro *c)
{
    *tls_lo = c->lo;
    *tls_hi = c->hi;
}

static void p4_coro_widen_bounds(void)
{
    *tls_hi = 0xFFFFFFFFu;
    *tls_lo = 0;
}

__attribute__((naked, noinline)) static void p4_coro_swap(void **save_sp, void *load_sp)
{
    (void)save_sp;
    (void)load_sp;
    __asm__ volatile("push {r4-r12, lr}\n\t"
                     "vpush {d8-d15}\n\t"
                     "mov r2, sp\n\t"
                     "str r2, [r0]\n\t"
                     "mov sp, r1\n\t"
                     "vpop {d8-d15}\n\t"
                     "pop {r4-r12, lr}\n\t"
                     "bx lr\n");
}

static void p4_coro_start(p4_coro *c, void (*entry)(void))
{
    p4_coro_set_bounds(c);
    entry();
}

/* A new coroutine's first resume returns here with its p4_coro in r4, its entry in r5 and p4_coro_start in r6. */
__attribute__((naked, noinline)) static void p4_coro_first_entry(void)
{
    __asm__ volatile("mov r0, r4\n\t"
                     "mov r1, r5\n\t"
                     "bx r6\n");
}

p4_coro *p4_coro_adopt(void) {
    p4_coro *c = calloc(1, sizeof *c);
    if (c == NULL) return NULL;
    tls_hi = sceKernelGetTLSAddr(2);
    tls_lo = sceKernelGetTLSAddr(3);
    c->lo = *tls_lo;
    c->hi = *tls_hi;
    return c;
}

p4_coro *p4_coro_create(void *stack, size_t stack_size, void (*entry)(void)) {
    p4_coro *c = calloc(1, sizeof *c);
    if (c == NULL) return NULL;
    /* the first resume loads a zeroed frame whose lr is the first entry, and returns into it with sp = top (8-byte aligned) */
    uintptr_t top = ((uintptr_t)stack + stack_size) & ~(uintptr_t)7;
    uint32_t *frame = (uint32_t *)(top - 104);
    memset(frame, 0, 104);
    frame[16] = (uint32_t)(uintptr_t)c;            /* r4, above d8..d15 (16 words) */
    frame[17] = (uint32_t)(uintptr_t)entry;        /* r5 */
    frame[18] = (uint32_t)(uintptr_t)p4_coro_start; /* r6 */
    frame[25] = (uint32_t)(uintptr_t)p4_coro_first_entry; /* lr above r4..r12 (9 words) */
    c->sp = frame;
    c->lo = (uint32_t)(uintptr_t)stack;
    c->hi = (uint32_t)top;
    return c;
}

void p4_coro_switch(p4_coro *from, p4_coro *to) {
    p4_coro_widen_bounds();
    p4_coro_swap(&from->sp, to->sp);
    p4_coro_set_bounds(from);
}

void p4_coro_destroy(p4_coro *c) { free(c); }
