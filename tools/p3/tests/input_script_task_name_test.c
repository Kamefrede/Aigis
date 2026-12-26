/* The game keeps 23 characters of a task's name (kwlnTaskInit), so the script player must find a task by a longer name too: the `event` step waits for
 * the event viewer, whose name has 26. Runs the player on a guest block of its own, with one task in the running list, through the PS2 side's engine.c.
 *
 * Build and run (from the repository root):
 *   cc -w -DP4_GUEST64 -Iinclude -Isrc/platform -Isrc/platform/pad tools/p3/tests/input_script_task_name_test.c -o input_script_task_name_test -lm \
 *     && ./input_script_task_name_test
 * Exit 0 = passes, 1 = a check failed. */
#include <stdio.h>
#include <stdlib.h>

#include "../../p3vita/pcsx2/engine.c"

#define TASK 0x01000000u

static int failed;

static void check(int ok, const char *what)
{
    if (!ok) {
        fprintf(stderr, "FAILED: %s\n", what);
        failed = 1;
    }
}

int main(void)
{
    static const char kept[24] = "(ZikkiPlayMode)EventVie";

    p4_guest_base = calloc(1, P4_GUEST_SIZE);
    memcpy(P4_G2H(TASK), kept, sizeof kept);
    wr32(A_TASK_RUNNING, TASK);
    collectTasks();
    check(findTask(EVENT_VIEWER) == TASK, "the full name finds the task");
    check(findTask("(ZikkiPlayMode)EventVie") == TASK, "the kept name finds the task");
    check(findTask("(ZikkiPlayMode)Event") == 0, "a shorter name finds nothing");
    return failed;
}
