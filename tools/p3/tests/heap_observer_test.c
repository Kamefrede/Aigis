/* The heap's observers (p4pc_heap_observer_add in src/platform/kernel_heap.c) are what the renderer's geometry caches drop a freed block by: every way
 * the game and the port give a block back must report it once, before its bytes can be handed out again, with an extent that covers the whole block.
 * Checked on the plain heap, with the port arena (P4PC_PORT_ARENA) and with the heap check (P4PC_HEAP_CHECK).
 *
 * Build and run (from the repository root):
 *   clang -m32 -msse2 -DP4_GUEST_FIXED_BASE=0x98000000 -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/heap_observer_test.c \
 *     src/platform/kernel_heap.c src/platform/ee_heap.c src/platform/guest.c src/platform/os/os_posix.c -o heap_observer_test && ./heap_observer_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "p4pc/gmem.h"
#include "p4pc/guest.h"
#include "p4pc/platform.h"
#include "p4pc/ps2_libc.h"

enum { HEAP_START = 0x00A00000, HEAP_BYTES = 0x800000, REENT = 0x00700000, REENT_POINTER = 0x00782F30 };

extern uint8_t *func_00520728(int32_t n);
extern void func_00520748(uint8_t *p);
extern void *func_00522f98(void *pointer, uint32_t size);
extern uint8_t *func_005209c0(void *reent, int32_t n);
extern int32_t p4pc_heap_init(void *base, size_t capacity);

uint32_t QueryIntrContext(void) { return 0; }
int32_t func_0050d3a0(void) { return 0; }
int32_t func_0050d3f0(void) { return 0; }

static const uint8_t *sBlock;
static size_t sSize;
static int sCalls, sCovered, sFailed;

static void freed(const void *pointer, size_t size)
{
    const uint8_t *from = pointer;

    sCalls++;
    sCovered = from <= sBlock && from + size >= sBlock + sSize;
}
static void second(const void *pointer, size_t size) { (void)pointer; (void)size; }
static void third(const void *pointer, size_t size) { (void)pointer; (void)size; }

static void watch(const void *block, size_t size)
{
    sBlock = block;
    sSize = size;
    sCalls = sCovered = 0;
}

static void reported(const char *mode, const char *what)
{
    if (sBlock != NULL && sCalls == 1 && sCovered) return;
    fprintf(stderr, "heap_observer_test: FAIL %s, %s of %u bytes: %d reports, %s\n", mode, what, (unsigned)sSize, sCalls, sCovered ? "whole" : "not the whole block");
    sFailed = 1;
}

static int run(const char *mode)
{
    void *reent = P4_G2H(REENT);

    if (p4_guest_init() != 0) return 1;
    P4_G32(REENT_POINTER) = REENT;
    if (p4pc_heap_init(P4_G2H(HEAP_START), HEAP_BYTES) != 0) return 1;
    if (p4pc_heap_observer_add(freed) != 0 || p4pc_heap_observer_add(freed) != 0 || p4pc_heap_observer_add(second) != 0 || p4pc_heap_observer_add(third) == 0) {
        fputs("heap_observer_test: FAIL two observers, each once, and no third\n", stderr);
        return 1;
    }
    for (uint32_t size = 1; size < 70000; size = size * 3 / 2 + 1) {
        uint8_t *block = func_00520728((int32_t)size);
        watch(block, size);
        func_00520748(block);
        reported(mode, "free");

        block = func_005209c0(reent, (int32_t)size);
        watch(block, size);
        func_0051fbb0(reent, block);
        reported(mode, "_free_r");

        block = func_00520728((int32_t)size);
        watch(block, size);
        block = func_00522f98(block, size * 2);
        reported(mode, "realloc");
        func_00520748(block);

        block = p4pc_heap_malloc(size);
        watch(block, size);
        block = p4pc_heap_realloc(block, size * 2);
        reported(mode, "realloc by the port");
        watch(block, size * 2);
        p4pc_heap_free(block);
        reported(mode, "free by the port");
    }
    return sFailed;
}

int main(void)
{
    static const char *const kModes[][2] = {{"P4PC_HEAP_PAD", "0"}, {"P4PC_PORT_ARENA", "2"}, {"P4PC_HEAP_CHECK", "1"}};
    int failed = 0;

    for (int i = 0; i < 3; i++) {
        int status = 1;
        const pid_t child = fork();

        if (child == 0) {
            setenv(kModes[i][0], kModes[i][1], 1);
            _exit(run(kModes[i][0]));
        }
        if (child < 0 || waitpid(child, &status, 0) != child || status != 0) failed = 1;
    }
    puts(failed ? "heap_observer_test: FAILED" : "heap_observer_test: ok");
    return failed;
}
