/* The printf callers (src/platform/ee_printf.c, src/platform/ps2_libc.c) format a game line for the input script's ring only when
 * p4pc_input_script_wants_game_lines() says a step waits on one: a `proc=`, `proc_end=` or `log=` condition anywhere a COND goes.
 * A script without such waits pays what a player run pays. Each case parses its script in a child process, because the script is
 * read from the environment once per process. ROUTE arguments are flattened routes (tools/p3/routes/flatten.py): a plain path must not want
 * game lines, a path after a leading `+` must.
 *
 * Build and run (from the repository root):
 *   clang -m32 -DP4_PC=1 -O1 -Iinclude -Isrc/platform -Isrc/platform/pad tools/p3/tests/input_script_game_lines_test.c \
 *     src/platform/pad/input_script.c -o input_script_game_lines_test && ./input_script_game_lines_test [ROUTE...]
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "p4pc/input_script.h"

/* input_script.c's links to the game, SDL and the renderer: parsing a script calls none of them. */
uint32_t K_FldDungeon_GetCurrentFloor(void) { return 0; }
uint32_t datGetFlag(int32_t bit) { (void)bit; return 0; }
void datSetFlag(int32_t bit, int32_t on) { (void)bit; (void)on; }
const char *p4pc_script_start(const char *file, const char *procedure) { (void)file; (void)procedure; return NULL; }
void p4pc_script_trace(uint32_t seed) { (void)seed; }
void p4pc_script_state_keep(void) {}
int p4pc_script_state_back(void) { return 1; }
int p4pc_script_state_write(const char *tag) { (void)tag; return 1; }
int16_t datGetDaysSinceApr5(void) { return 0; }
uint8_t datGetTime(void) { return 0; }
uint16_t datGetItemCount(int16_t pcId, int16_t index) { (void)pcId; (void)index; return 0; }
void p4diag_restart_window(void) {}
int p4dt_sub_update(void) { return 0; }
void p4gl_context_capture_next(const char *path) { (void)path; }
int p4gl_context_capture_written(void) { return 0; }
void p4gl_context_draw_between(unsigned delay, unsigned count) { (void)delay; (void)count; }
uint32_t p4pc_flip_count(void) { return 0; }
void *p4_guest_stack_alloc(size_t size) { (void)size; return NULL; }
void p4pc_pace_from_measure(void) {}
void p4pc_rng_log_set(int on) { (void)on; }
void p4pc_state_dump_request(unsigned flip) { (void)flip; }
int SDL_GetKeyFromScancode(int s, int m, int k) { (void)s; (void)m; (void)k; return 0; }
int SDL_GetScancodeFromName(const char *name) { (void)name; return 0; }
uint64_t SDL_GetTicks(void) { return 0; }
int SDL_PushEvent(void *e) { (void)e; return 0; }

static int fails;

/* 1 or 0: what p4pc_input_script_wants_game_lines() returns for the script in PATH (NULL: no script), in a fresh process. */
static int wants(const char *path)
{
    pid_t pid = fork();
    int status;

    if (pid == 0) {
        if (path != NULL) {
            setenv("P4PC_INPUT_SCRIPT", path, 1);
        }
        fclose(stderr);
        _exit(p4pc_input_script_wants_game_lines());
    }
    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) > 1) {
        fprintf(stdout, "input_script_game_lines_test: %s did not parse\n", path != NULL ? path : "(no script)");
        return -1;
    }
    return WEXITSTATUS(status);
}

static void check(const char *name, const char *text, int expected)
{
    char path[] = "/tmp/input_script_game_lines_XXXXXX";
    int fd = mkstemp(path);
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    int got;

    if (f == NULL) {
        fprintf(stdout, "input_script_game_lines_test: FAIL %s: no temporary file\n", name);
        fails++;
        return;
    }
    fputs(text, f);
    fclose(f);
    got = wants(path);
    unlink(path);
    if (got != expected) {
        fprintf(stdout, "input_script_game_lines_test: FAIL %s: wants %d, expected %d\n", name, got, expected);
        fails++;
    }
}

int main(int argc, char **argv)
{
    int i;

    if (wants(NULL) != 0) {
        fprintf(stdout, "input_script_game_lines_test: FAIL no script: wants game lines\n");
        fails++;
    }
    check("no game-line wait", "wait control timeout=60\npress cross\nwait field=f007_009 or battle timeout=60\nlog done\nexit 0\n", 0);
    check("proc=", "wait proc=get_out_here timeout=60\nexit 0\n", 1);
    check("proc_end=", "wait proc_end=get_out_here timeout=60\nexit 0\n", 1);
    check("log=", "wait log=extract timeout=60\nexit 0\n", 1);
    check("log= after or", "wait control or log=extract timeout=60\nexit 0\n", 1);
    check("negated", "wait !proc=get_out_here timeout=60\nexit 0\n", 1);
    check("assert", "assert log=extract\nexit 0\n", 1);
    check("goto if", "goto end if proc=get_out_here\nlabel end\nexit 0\n", 1);
    for (i = 1; i < argc; i++) {
        int expected = argv[i][0] == '+';
        const char *route = argv[i] + expected;
        int got = wants(route);

        if (got != expected) {
            fprintf(stdout, "input_script_game_lines_test: FAIL %s: wants %d, expected %d\n", route, got, expected);
            fails++;
        }
    }
    fprintf(stdout, "input_script_game_lines_test: %s\n", fails == 0 ? "pass" : "FAIL");
    return fails != 0;
}
