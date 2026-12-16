/* Carried frame pacing (P4PC_PACING=carry, src/platform/kernel_thread.c) and a polled device wait: a disc read completes at the next frame
 * boundary alarm and the game spins on its status (p4pc_poll_devices), which advances the scheduler clock 1 us per poll. On the Vita a poll
 * pass takes ~150 us, so each 16.7 ms wait took 16,700 passes (2.5 s) and the boot reached its first flip after 13 minutes (issue #44).
 * A poll that finds the host past the alarm's anchored instant must serve the alarm; a host faster than 1 us a poll keeps the poll-advanced clock.
 *
 * Build and run (from the repository root):
 *   clang -m32 -DP4_PC=1 -O1 -Iinclude -Isrc/platform tools/p3/tests/kt_carry_poll_test.c src/platform/kernel_thread.c -o kt_carry_poll_test \
 *     && ./kt_carry_poll_test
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
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "kt_carry_poll_test: FAIL %s (line %d)\n", #c, __LINE__); fails++; } } while (0)

static uint64_t host_ns = 5000000000ull;
static uint64_t fake_now(void) { return host_ns; }
static void fake_sleep(uint64_t ns) { host_ns += ns; }

static int fired;
static uint32_t on_alarm(int32_t id, void *arg)
{
    (void)id;
    (void)arg;
    fired = 1;
    return 0;
}

/* Polls until the frame boundary alarm fires, the host taking `poll_ns` a poll; -> the number of polls. */
static unsigned polls_until_boundary(uint64_t poll_ns)
{
    unsigned polls = 0;
    fired = 0;
    if (p4pc_set_frame_boundary_alarm(on_alarm, NULL) < 0)
        return 0;
    while (!fired && polls < 1000000u) {
        host_ns += poll_ns;
        p4pc_poll_devices();
        polls++;
    }
    return polls;
}

int main(void)
{
    unsigned slow, fast;

    setenv("P4PC_PACING", "carry", 1);
    p4pc_kt_host_now = fake_now;
    p4pc_kt_host_sleep = fake_sleep;

    slow = polls_until_boundary(150000u); /* a Vita poll pass: the 16.7 ms boundary comes with the host's 16.7 ms */
    CHECK(slow >= 100u && slow <= 115u);

    fast = polls_until_boundary(100u); /* a fast host: the clock still advances 1 us a poll, well ahead of the host */
    CHECK(fast >= 16000u && fast <= 16700u);

    if (fails != 0)
        return 1;
    printf("kt_carry_poll_test: ok (boundary after %u polls at 150 us, %u at 0.1 us)\n", slow, fast);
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
int p4_os_virtual_clock(void) { return 0; }
int p4dt_sub_update(void) { return 0; }
void p4dt_work_note(void) {}
void p4pc_fpu_state_log(const char *where) { (void)where; }
int32_t p4pc_intc_is_enabled(int32_t cause) { (void)cause; return 0; }
void p4pc_intc_raise(int32_t cause) { (void)cause; }
int32_t func_0050d3a0(void) { return 0; }
int32_t func_0050d3f0(void) { return 0; }
