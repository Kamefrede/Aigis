/* Host-test stubs for platform hooks that sdr_test links but never exercises:
 * the P3 address diagnostic seam (state_dump.c) and the delta-time hooks (kernel_thread.c). */
#include <stdint.h>

uint32_t p3_no_counterpart_soft(uint32_t p4_addr, const char *site)
{
    (void)p4_addr;
    (void)site;
    return 0;
}

void p4dt_work_note(void)
{
}

int p4dt_sub_update(void)
{
    return 0;
}
