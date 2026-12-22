/* H_ChkMem_RwMalloc as the port builds it against the decomp's: the same block and the same debug line for every size, whichever task runs, with
 * the allocation refused and interrupts off now and then. Built by fix_rows_test.py, which writes retail.inc and port.inc. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef u32 RwUInt32;
typedef struct { u32 size, serial, hint, alignment; } HPadRwAllocation;

static const char *task;
static int refuse, interrupts, count;
static u32 noted_size;
static void *noted;
static char events[64];
static _Alignas(16) u8 memory[0x4000];

static void event(char kind) { events[count++] = kind; }
static const void *kwlnTaskGetUpdating(void) { return task; }
static s32 func_0050d3a0(void) { const s32 was = interrupts; interrupts = 0; event('d'); return was; }
static s32 func_0050d3f0(void) { interrupts = 1; event('e'); return 0; }
static void *H_ChkMem_RwAllocateRaw(u32 size, u32 hint)
{
    event('a');
    memset(memory, (int)(size + hint), sizeof memory);
    return refuse ? NULL : memory + 16;
}
static void p3_maestro_note_alloc(void *block, u32 size) { noted = block; noted_size = size; }
static int print(const char *format, ...) { event(format[0]); return 0; }
#define printf print
#include "retail.inc"
#include "port.inc"
#undef printf

int main(void)
{
    static const char *const tasks[] = {NULL, "", "H_CutInDraw", "H_CutInDraw2", "psModel", "field"};
    static u8 expected[sizeof memory];
    unsigned printed = 0;

    for (u32 size = 0; size < 0x3000; size++) {
        for (unsigned run = 0; run < 24; run++) {
            char expected_events[sizeof events];
            task = tasks[run % 6];
            refuse = run >= 18;
            memset(events, 0, sizeof events);
            interrupts = run & 1;
            count = 0;
            const void *const want = retail_malloc(size, run);
            const int want_interrupts = interrupts;
            memcpy(expected, memory, sizeof memory);
            memcpy(expected_events, events, sizeof events);
            printed += strchr(events, 'h') != NULL;

            memset(events, 0, sizeof events);
            interrupts = run & 1;
            count = 0;
            noted = NULL;
            const void *const got = port_malloc(size, run);
            if (got != want || interrupts != want_interrupts || memcmp(expected, memory, sizeof memory) != 0 || memcmp(expected_events, events, sizeof events) != 0
                || noted != want || (want != NULL && noted_size != size)) {
                fprintf(stderr, "rwmalloc_sizes_test: FAIL size %x task %s: events %s, not %s\n", (unsigned)size, task ? task : "none", events, expected_events);
                return 1;
            }
        }
    }
    if (printed != 2 * 4) {
        fprintf(stderr, "rwmalloc_sizes_test: FAIL the debug line came %u times\n", printed);
        return 1;
    }
    puts("rwmalloc_sizes_test: all checks passed");
    return 0;
}
