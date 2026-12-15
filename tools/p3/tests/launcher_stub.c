/* The p3pc.exe stand-in of tools/p3/tests/launcher.sh: prints what the launcher handed it and exits 7, so the test can check the arguments,
 * the working directory, the environment, the standard output and the exit code of a start through src/platform/win32/pcsx2_orpheus.c
 * without the game (no disc image, no GPU). */
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    int i;
    const char *mark = getenv("LAUNCHER_STUB_MARK");
    FILE *marker = fopen("launcher-stub-cwd", "r"); /* the test makes this file in the folder it starts the launcher in */

    printf("argc %d\n", argc);
    for (i = 0; i < argc; i++) {
        printf("arg %d <%s>\n", i, argv[i]);
    }
    printf("cwd-marker %s\n", marker != NULL ? "found" : "missing");
    if (marker != NULL) {
        fclose(marker);
    }
    printf("mark <%s>\n", mark != NULL ? mark : "(unset)");
    fflush(stdout);
    return 7;
}
