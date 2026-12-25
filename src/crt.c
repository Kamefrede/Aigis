/* Port replacement for the PS2 start-up path and the exit glue (Persona 3 FES).
 *
 * The decomp's src/crt0.c `_start` (PS2 entry 0x100008) zeroes the BSS (0x7CDE80..0x9ACC80), calls func_0050d658 (the SDK C-runtime
 * init: heap end 0x9ACC80, stack size 0xA0000, the argument block at 0x95C280, the ExitThread stub) and then hands main's result to the
 * exit glue func_0051f6a0. The port keeps what changes game state: the BSS zeroing, the init call and the boot call. Gp is an absolute
 * constant in the generated tables and the stack is the native one. The retail `main` is built as p3_retail_main (tools/p3_mirror.py).
 *
 * M1 state (docs/p3/M1-REPORT.md): this links; func_0050d658 is a trap until M2 gives it a native body, and the exit glue's atexit
 * list is not modelled. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/guest.h"
#include "p4pc/image.h"
#include "p4pc/crt.h"
#include "p4pc/eefloat.h"
#include "p4pc/hostmath.h"
#include "p4pc/os.h"
#include "p4pc/tables.h"
#include "p4pc/vu0.h"

#include "p4pc/game_profile.h"

#define IMAGE_LO P4_GAME_IMAGE_LO
#define IMAGE_HI P4_GAME_IMAGE_HI /* end of the retail image; bss is inside it */
#define BSS_LO P4_GAME_BSS_LO
#define INIT_ARGS 0x0095C280u /* the argument block crt0 hands to main: argc, then argv[] */
#define INIT_STACK_SIZE 0x000A0000u

/* Decomp functions. Native when compiled, otherwise generated trap stubs. */
void func_0050d658();
void FUN_00100220_ExitThread(void);
int p3_retail_main(int argc, char **argv);

static void (*normal_exit_observer)(void);
int p4pc_on_normal_exit(void (*callback)(void))
{
    if(!callback||(normal_exit_observer&&normal_exit_observer!=callback))return -1;
    normal_exit_observer=callback;
    return 0;
}
void p4pc_notify_normal_exit(void)
{
    if(normal_exit_observer)normal_exit_observer();
}

/* The exit glue: exit(code). Retail walks an atexit list first; the port does not model it yet (M2). */
void func_0051f6a0(int code) {
    fprintf(stderr, "p3pc: game exited with code %d\n", code);
    if(code==0)p4pc_notify_normal_exit();
    exit(code);
}

extern void (*p4pc_ee_add_report)(uint32_t a, uint32_t b);   /* src/platform/ee_float.c; not declared in eefloat.h: a pointer-typed declaration there counts in the rewriter census of every unit that includes it */

/* P4PC_EE_ADD_HW=check: the host adder and the integer adder disagreed (src/platform/ee_float.c); the trap names the first operand as the PS2 address and the second as the caller */
static void ee_add_mismatch(uint32_t a, uint32_t b) {
    p4pc_trap("EE add: host adder differs from the integer adder (operands: PS2 address, caller)", a, (void *)(uintptr_t)b);
}

void p4pc_kernel_pre_init(void) {
#if defined(P4_GUEST64)
    {
        /* the cache of indirect-call answers (src/platform/guest.c); P4PC_FN_CACHE=0 keeps the table lookups on every call */
        const char *fnc = getenv("P4PC_FN_CACHE");

        p4_fn_cache_enable(!(fnc != NULL && fnc[0] == '0'));
    }
#endif
    /* Game code runs with the EE's scalar rounding (include/p4pc/hostmath.h), native floats (P4_EE_FLOAT=OFF) included: with round to nearest, timing and battle
     * outcomes differ from the PS2's. */
    if (p4pc_fpu_ee_mode()) {
#if defined(__aarch64__)
        fprintf(stderr, "p4pc: EE float mode (FPCR round toward zero, FZ)\n");
#elif defined(__arm__)
        fprintf(stderr, "p4pc: EE float mode (FPSCR round toward zero, FZ)\n");
#else
        fprintf(stderr, "p4pc: EE float mode (MXCSR round toward zero, FTZ, DAZ)\n");
#endif
    }
#if defined(__SSE2__) || defined(__aarch64__) || (defined(P4PC_NATIVE_FLOAT) && defined(__ARM_NEON))
    {
        /* the packed VU0 operations (src/vu0.c; with the EE float rules the thread must be in the EE mode, which p4pc_vu0_simd_init checks); P4PC_VU0_SIMD=0 keeps the lane-by-lane helpers */
        const char *simd = getenv("P4PC_VU0_SIMD");

        p4pc_vu0_simd_init(!(simd != NULL && simd[0] == '0'));
    }
#endif
    if (getenv("P4PC_FPU_LOG") != NULL) {
        p4pc_fpu_state_log("in pre-init");
    }
    {
        /* the EE adder through the host adder (include/p4pc/eefloat.h; it checks that the thread is in the EE mode): P4PC_EE_ADD_HW=0 keeps the integer one, =check compares the two */
        const char *hw = getenv("P4PC_EE_ADD_HW");

        p4pc_ee_add_report = ee_add_mismatch;
        p4pc_ee_float_init(hw != NULL && hw[0] == '0' ? 0 : (hw != NULL && strcmp(hw, "check") == 0) ? 2 : 1);
    }
    memset(P4_G2H(BSS_LO), 0, IMAGE_HI - BSS_LO);
    /* crt0's syscall 0x3D (SetupHeap(0x9ACC80, -1)): the heap runs from the end of the image to the bottom of the main stack
     * (SetupThread's stack top 0x1F60000 less its 0xA0000). The retail newlib allocator (ee_heap.c) works on guest memory.
     * A patched boot program may load a segment above the image (a translation's texts): the heap starts after it, or the
     * first allocations would overwrite it. */
    {
        extern int32_t p4pc_heap_init(void *base, size_t capacity);
        const uint32_t heap_lo = p4pc_image_top() > IMAGE_HI ? (p4pc_image_top() + 0x7Fu) & ~0x7Fu : IMAGE_HI;

        p4pc_heap_init(P4_G2H(heap_lo), 0x01F60000u - INIT_STACK_SIZE - heap_lo);
    }
    /* crt0's own call: func_0050d658(0, 0, 0, 0, 0, 0, heap end, -1, stack size, args, ExitThread, 0, 0, 0, 0) */
    func_0050d658(0, 0, 0, 0, 0, 0, (void *)(uintptr_t)IMAGE_HI, (void *)(intptr_t)-1, (void *)(uintptr_t)INIT_STACK_SIZE,
                  (void *)(uintptr_t)INIT_ARGS, (void *)FUN_00100220_ExitThread, 0, 0, 0, 0);
}

static void game_main(void) {
    p4pc_kernel_pre_init();
    uint32_t *args = (uint32_t *)P4_G2H(INIT_ARGS);
    func_0051f6a0(p3_retail_main((int)args[0], (char **)&args[1]));
}

#ifdef P4_GUEST64
/* 64-bit host: the game runs on a stack in guest memory (guest.h), so the address of a local is a guest address. The boot thread's own
 * stack only hosts main() until the switch. The game never returns here: its exit glue calls exit(). */
#define BOOT_STACK_SIZE (4u << 20)

static void game_entry(void) {
    game_main();
    p4pc_notify_normal_exit();
    exit(0);
}

void p4pc_start(int argc, char **argv) {
    /* kwlnBoot takes no arguments; argc and argv are not used by the boot path. */
    (void)argc;
    (void)argv;
    void *stack = p4_guest_stack_alloc(BOOT_STACK_SIZE);
    if (stack == NULL) {
        fprintf(stderr, "p4pc: no guest memory for the boot stack\n");
        exit(2);
    }
    p4_coro *boot = p4_coro_adopt();
    p4_coro *game = p4_coro_create(stack, BOOT_STACK_SIZE, game_entry);
    p4_coro_switch(boot, game);
}
#else
void p4pc_start(int argc, char **argv) {
    (void)argc;
    (void)argv;
    game_main();
    p4pc_notify_normal_exit();
}
#endif
