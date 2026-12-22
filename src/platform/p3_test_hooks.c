/* Default-off proof hooks for the message text address-translation fix (docs/port64.md).
 *
 * P4PC_TEST_HOST_TEXT=1 makes p4pc_test_host_text return its argument's encoded message text copied into a static host buffer in the
 * executable image: a guest address in the image window (0x04000000 + its offset, above the guest block), the condition f1-input's
 * Navigator:Say static MSG1 buffer had. Without the variable the function returns text unchanged. The message mirror calls it at
 * itfMesBuildPageText and the two voice-tag scans of itfMesUpdateFrames (config/mirror_fixes_late.txt). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

unsigned char *p4pc_test_host_text(unsigned char *text)
{
    static unsigned char host_text[0x1000];
    static int enabled = -1;
    unsigned int i;

    if (enabled < 0) {
        const char *v = getenv("P4PC_TEST_HOST_TEXT");
        enabled = v != 0 && v[0] != 0 && !(v[0] == '0' && v[1] == 0);
        if (enabled) {
            fprintf(stderr, "p4pc: P4PC_TEST_HOST_TEXT=1: message text in a static host buffer\n");
        }
    }
    if (!enabled || text == 0) {
        return text;
    }
    for (i = 0; i + 1 < sizeof host_text && text[i] != 0; i++) {
        host_text[i] = text[i];
    }
    host_text[i] = 0;
    return host_text;
}

#define P3_ENCOUNTERS 1024 /* rows of the retail BATTLE/ENCOUNT_F.TBL (gEncountTbl) */

/* P4PC_TEST_ENCOUNTER=<id> (docs/platform/testing.md): the encounter of every Shadow a Tartarus floor creates, in place of the one the
 * floor picked. Only a scripted run reads it. K_FldUnit_CreateEnemy calls this when it makes a Shadow, never per frame. */
int p4pc_test_encounter(int id)
{
    static int forced = -1;

    if (forced < 0) {
        const char *v = getenv("P4PC_INPUT_SCRIPT") != NULL ? getenv("P4PC_TEST_ENCOUNTER") : NULL;
        char *end = NULL;
        long n = v != NULL ? strtol(v, &end, 0) : 0;

        forced = 0;
        if (v != NULL && (end == v || *end != 0 || n <= 0 || n >= P3_ENCOUNTERS)) {
            fprintf(stderr, "p4pc: P4PC_TEST_ENCOUNTER=%s: not an encounter number, ignored\n", v);
        } else if (n > 0) {
            forced = (int)n;
            fprintf(stderr, "p4pc: P4PC_TEST_ENCOUNTER: every Shadow is encounter 0x%x\n", forced);
        }
    }
    return forced > 0 ? forced : id;
}
