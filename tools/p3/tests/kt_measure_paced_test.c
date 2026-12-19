/* A measured run (P4PC_MEASURE_PACED=1, the input script's `measure` step, src/platform/kernel_thread.c p4pc_pace_from_measure): the scheduler
 * reaches the scene on the virtual clock, where a timer wait costs no host time, and from the switch on serves each timer at its carried host
 * instant, as a player run does. The switch must not move the scheduler clock: the game's timeline goes on from where it was.
 *
 * Build and run (from the repository root):
 *   clang -m32 -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/kt_measure_paced_test.c src/platform/kernel_thread.c -o kt_measure_paced_test \
 *     && ./kt_measure_paced_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "p4pc/os.h"
#include "p4pc/pace.h"
#include "p4pc/platform.h"

int32_t p4pc_set_frame_boundary_alarm(uint32_t (*handler)(int32_t, void *), void *arg);

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "kt_measure_paced_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

static uint64_t host_ns = 5000000000ull;
static uint64_t fake_now(void) { return host_ns += 1000u; } /* each read takes 1 us, so a spin to the instant ends */
static void fake_sleep(uint64_t ns) { host_ns += ns; }

static int fired;
static uint32_t on_alarm(int32_t id, void *arg)
{
    (void)id;
    (void)arg;
    fired = 1;
    return 0;
}

/* Waits for the frame boundary alarm the way a game thread with nothing to run does; -> the host time it took. */
static uint64_t host_ns_until_boundary(void)
{
    const uint64_t from = host_ns;
    unsigned waits = 0;
    fired = 0;
    if (p4pc_set_frame_boundary_alarm(on_alarm, NULL) < 0)
        return UINT64_MAX;
    while (!fired && waits++ < 100u)
        p4pc_poll_until_next_timer();
    return fired ? host_ns - from : UINT64_MAX;
}

int main(void)
{
    uint64_t virtual_wait, paced_first, paced_wait;

    p4pc_kt_host_now = fake_now;
    p4pc_kt_host_sleep = fake_sleep;

    virtual_wait = host_ns_until_boundary(); /* the reach: the virtual clock jumps to the timer */
    CHECK(virtual_wait == 0);

    p4pc_pace_from_measure();
    paced_first = host_ns_until_boundary(); /* the switch anchors carried time at the host's now */
    paced_wait = host_ns_until_boundary(); /* then a 16.7 ms tick takes 16.7 ms of host time */
    CHECK(paced_first <= 16700000u);
    CHECK(paced_wait >= 16600000u && paced_wait <= 16700000u);

    if (fails != 0)
        return 1;
    printf("kt_measure_paced_test: ok (boundary wait: %llu ns virtual, %llu ns at the switch, %llu ns paced)\n", (unsigned long long)virtual_wait,
           (unsigned long long)paced_first, (unsigned long long)paced_wait);
    return 0;
}

/* The platform the scheduler links against, reduced to what a single-thread poll loop reaches. */
struct p4_coro { int unused; };
static struct p4_coro boot_coro;
p4_coro *p4_coro_adopt(void) { return &boot_coro; }
p4_coro *p4_coro_create(void *stack, size_t stack_size, void (*entry)(void)) { (void)stack; (void)stack_size; (void)entry; return NULL; }
void p4_coro_switch(p4_coro *from, p4_coro *to) { (void)from; (void)to; abort(); }
void p4_coro_destroy(p4_coro *c) { (void)c; }
void *p4_guest_stack_alloc(size_t size) { (void)size; return NULL; }
void p4_guest_stack_free(void *p) { (void)p; }
uint64_t p4_os_now_ns(void) { return host_ns; }
void p4_os_sleep_ns(uint64_t ns) { host_ns += ns; }
int p4_os_thread_cpu_ns(uint64_t *out) { (void)out; return -1; }
int p4_os_thread_cpu_resolution_ns(uint64_t *out) { (void)out; return -1; }
int p4_os_thread_cycles(uint64_t *cycles, uint64_t *tsc) { (void)cycles; (void)tsc; return -1; }
int p4_os_virtual_clock(void) { return 1; } /* P4PC_TURBO */
int p4dt_sub_update(void) { return 0; }
void p4dt_work_note(void) {}
void p4pc_fpu_state_log(const char *where) { (void)where; }
int32_t p4pc_intc_is_enabled(int32_t cause) { (void)cause; return 0; }
void p4pc_intc_raise(int32_t cause) { (void)cause; }
int32_t func_0050d3a0(void) { return 0; }
int32_t func_0050d3f0(void) { return 0; }
