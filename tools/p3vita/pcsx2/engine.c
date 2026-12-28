/* The port's input script player (src/platform/pad/input_script.c, unchanged) on the memory of the original game in PCSX2: play.py loads this as
 * a library, points it at PCSX2's EE RAM and calls engine_flip() once per game frame, while the game stands in the pad stub (play.py). */
#include <fcntl.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdnoreturn.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static jmp_buf leave;
static noreturn void engine_exit(int code) { longjmp(leave, code + 1); }
#define exit engine_exit
#include "../../../src/platform/pad/input_script.c"
#undef exit

uint8_t *p4_guest_base;
static unsigned flips;
static char shot_path[600];

void *p4_g2h_slow(uint32_t a) { (void)a; return p4_guest_base; }
uint32_t p4_h2g_slow(const void *p) { (void)p; return 0; }

/* The one caller is the request of the `event` and `area` steps: below the game, above the PS2's kernel, and before the words of play.py. */
#define SCENE_REQUEST 0x000fff40u
void *p4_guest_stack_alloc(size_t size) { (void)size; return P4_G2H(SCENE_REQUEST); }

uint32_t p4pc_flip_count(void) { return flips; }
void p4gl_context_capture_next(const char *path) { snprintf(shot_path, sizeof shot_path, "%s", path); }
int p4gl_context_capture_written(void) { return shot_path[0] == '\0'; }
void p4gl_context_draw_between(unsigned delay, unsigned count) { (void)delay; (void)count; }
void p4diag_restart_window(void) {}
/* The step `sound`: play.py's CALL_STUB calls the function at the end of the game's pad read. */
#define CALL_MAIL 0x000fe000u    /* the function, its result, then at +0x10 eight arguments and at +0x40 the text */
void p4pc_sound_call(int function, const uint32_t arguments[SOUND_CALL_ARGS], const char *text)
{
    static const uint32_t functions[] = { 0x001099d0, 0x0010a370, 0x0010a410, 0x0010a2e0, 0x0010a240, 0x0010a4e0, 0x00109e30, 0x0010a770, 0x0010a720,
                                          0x00100d80, 0x00109ae0, 0x00109df0, 0x00100ec0 };
    uint32_t *mail = (uint32_t *)P4_G2H(CALL_MAIL);

    snprintf((char *)P4_G2H(CALL_MAIL + 0x40u), 128, "%s", text);
    for (int i = 0; i < SOUND_CALL_ARGS; i++) {
        mail[4 + i] = arguments[i] == SOUND_CALL_TEXT ? CALL_MAIL + 0x40u : arguments[i];
    }
    mail[0] = functions[function];
}
uint32_t p4pc_sound_result(void) { return ((uint32_t *)P4_G2H(CALL_MAIL))[1]; }

void p4pc_rng_log_set(int on) { (void)on; }
void p4pc_state_dump_request(unsigned flip) { (void)flip; }
void p4pc_pace_from_measure(void) {}

Uint64 SDL_GetTicks(void) { return (Uint64)flips * 1001u / 30u; }
SDL_Scancode SDL_GetScancodeFromName(const char *name) { (void)name; return SDL_SCANCODE_UNKNOWN; }
SDL_Keycode SDL_GetKeyFromScancode(SDL_Scancode code, SDL_Keymod mod, bool event) { (void)code; (void)mod; (void)event; return 0; }
bool SDL_PushEvent(SDL_Event *event) { (void)event; return false; }

/* The readers and the one writer of the game's data that input_script.c calls (decomp/src/Main/g_data.c), on the original's memory. */
uint32_t datGetFlag(int32_t bit) { return rd32(0x0083a21cu + 4u * (uint32_t)(bit / 32)) >> (bit % 32) & 1u; }
void datSetFlag(int32_t bit, int32_t on)
{
    uint32_t *word = (uint32_t *)P4_G2H(0x0083a21cu + 4u * (uint32_t)(bit / 32));

    *word = on ? *word | 1u << (bit % 32) : *word & ~(1u << (bit % 32));
}
int16_t datGetDaysSinceApr5(void) { return (int16_t)rd16s(0x0083679cu); }
uint8_t datGetTime(void) { return (uint8_t)rd8s(0x0083679eu); }
uint32_t K_FldDungeon_GetCurrentFloor(void)
{
    const uint32_t task = rd32(0x007ce268u);   /* gDungeonTask, 0 outside Tartarus */

    return task != 0 ? rd32(rd32(task + 0x3cu) + 4u) : 0;
}
uint16_t datGetItemCount(int16_t pcId, int16_t index)
{
    return pcId == 1 ? (uint16_t)rd16s(rd32(0x00836798u) + 2u * (uint32_t)(index - 4000)) : 0;
}

int p4dt_sub_update(void) { return 0; }

/* The functions of the game that p3_script_run.c calls: the pad stub runs them on the game's own thread while the game stands (script_stub.s). */
#define CALL 0x000fff8cu
#define CALL_ARGUMENTS 0x000fffc0u
#define CALL_RESULT 0x000fffd0u
#define CALL_TEXT 0x000ff800u
#define CALL_SECONDS 20
#define TRACE_NEXT 0x000f0000u
#define TRACE_SEED 0x000f0004u
#define TRACE_COUNT 0x000f0008u
#define TRACE_ASKS 0x000f000cu
#define TRACE_REQUESTS 0x000f8200u   /* a byte for each command */
#define TRACE_RING 0x000f0100u
#define TRACE_ROWS 512u

static uint32_t mailbox(uint32_t a) { return __atomic_load_n((const uint32_t *)P4_G2H(a), __ATOMIC_SEQ_CST); }   /* rd32 refuses what is below the game */

static int can_call;
void engine_can_call(int yes) { can_call = yes; }

static uint32_t call(uint32_t function, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    const uint32_t arguments[4] = { a, b, c, d };
    const time_t from = time(NULL);

    if (!can_call) {
        fprintf(stderr, "[input_script] INPUT_SCRIPT FAIL: this step calls a function of the game: play.py needs --scripts\n");
        engine_exit(4);
    }
    memcpy(P4_G2H(CALL_ARGUMENTS), arguments, sizeof arguments);
    __atomic_store_n((uint32_t *)P4_G2H(CALL), function, __ATOMIC_SEQ_CST);
    while (mailbox(CALL) != 0) {
        if (time(NULL) - from > CALL_SECONDS) {
            fprintf(stderr, "[input_script] INPUT_SCRIPT FAIL: the game's function %08x did not return\n", (unsigned)function);
            engine_exit(4);
        }
        usleep(20);
    }
    return mailbox(CALL_RESULT);
}

static void *pointer(uint32_t a) { return a != 0 ? P4_G2H(a) : NULL; }
static uint32_t text(const char *s)
{
    snprintf(P4_G2H(CALL_TEXT), 256, "%s", s);
    return CALL_TEXT;
}

void *K_Field_Get(void) { return P4_G2H(0x00869f60u); }
void *scrCreateTaskFromScriptMemory(uint32_t priority, void *memory, uint32_t size, uint32_t procedure) { return pointer(call(0x0035bc00u, priority, P4_H2G(memory), size, procedure)); }
void *scrCreateTaskFromHeader(uint32_t priority, void *header, uint32_t procedure) { return pointer(call(0x0035bb40u, priority, P4_H2G(header), procedure, 0)); }
void K_Encount_SetPaused(uint32_t paused) { call(0x001d8c60u, paused, 0, 0, 0); }
void K_Support_SetPeriodicDisabled(void *task, uint32_t disabled) { call(0x001da000u, P4_H2G(task), disabled, 0, 0); }
void K_VPad_SetControlMode(void *task, int32_t mode) { call(0x001e1300u, P4_H2G(task), (uint32_t)mode, 0, 0); }
void K_FldUnit_SetEnemyPopPaused(void *task, uint32_t value) { call(0x001d37f0u, P4_H2G(task), value, 0, 0); }
void Y_StParts_SetEnemiesPaused(uint8_t value) { call(0x004532d0u, value, 0, 0, 0); }
void Y_Misc_SetFollowersPausedExcept(char exclude, int32_t value) { call(0x004350e0u, (uint32_t)exclude, (uint32_t)value, 0, 0); }
void Y_Misc_SetSmapDrawVisible(void *task, uint8_t value) { call(0x00429e80u, P4_H2G(task), value, 0, 0); }
void h_permixefcSetPartyPanelVisible(void *task, int32_t visible) { call(0x0018c0c0u, P4_H2G(task), (uint32_t)visible, 0, 0); }
void h_permixefcSetAreaPanelVisible(void *task, uint32_t visible) { call(0x0018eb30u, P4_H2G(task), visible, 0, 0); }
void Y_StParts_PauseKyotoNpcs(void) { call(0x00458890u, 0, 0, 0, 0); }
uint32_t H_Cdvd_FileExists(const char *path) { return call(0x001008b0u, text(path), 0, 0, 0); }
void *H_Cdvd_Request(const char *path, uint32_t mode) { return pointer(call(0x00100d80u, text(path), mode, 0, 0)); }
void H_Cdvd_ReadSync(void *request) { call(0x001023a0u, P4_H2G(request), 0, 0, 0); }
uint32_t H_Cdvd_Destroy(void *request) { return call(0x00100ec0u, P4_H2G(request), 0, 0, 0); }

/* The commands that finished since the last frame, and the seed of a trace that a step has just begun. */
static uint32_t rows_read;
static void read_trace(void)
{
    const uint32_t written = mailbox(TRACE_NEXT);

    if (p4pc_script_trace_state.seed != 0) {
        if (written - rows_read > TRACE_ROWS) {
            fprintf(stderr, "[script] lost %u commands\n", (unsigned)(written - rows_read - TRACE_ROWS));
            rows_read = written - TRACE_ROWS;
        }
        for (; rows_read != written; rows_read++) {
            P4ScriptRow row;

            memcpy(&row, P4_G2H(TRACE_RING + rows_read % TRACE_ROWS * sizeof row), sizeof row);
            p4pc_script_trace_row(&row);
        }
    }
    rows_read = written;
    if (p4pc_script_trace_state.seed != 0 && p4pc_script_trace_state.asks == 0 && mailbox(TRACE_ASKS) != 0) {
        p4pc_script_asks(mailbox(TRACE_ASKS));
    }
}

static void begin_trace(void)
{
    static uint32_t begun;

    if (begun != p4pc_script_trace_state.begun) {
        const uint32_t words[3] = { p4pc_script_trace_state.seed, 0, 0 };
        uint32_t command;

        begun = p4pc_script_trace_state.begun;
        for (command = 0; command < P4_SCRIPT_COMMANDS; command++) {
            *(uint8_t *)P4_G2H(TRACE_REQUESTS + command) = (uint8_t)p4pc_script_is_request(command);
        }
        memcpy(P4_G2H(TRACE_SEED), words, sizeof words);
    }
}

/* Maps the 32 MB of EE RAM at `offset` of the shared memory `path`. The guest block of the port is 64 MB: the rest reads as zeros. */
uint8_t *engine_map(const char *path, long offset)
{
    const int fd = open(path, O_RDWR);
    uint8_t *block = mmap(NULL, P4_GUEST_SIZE, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (fd < 0 || block == MAP_FAILED ||
        mmap(block, 0x02000000, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, offset) == MAP_FAILED) {
        return NULL;
    }
    close(fd);
    p4_guest_base = block;
    return block;
}

/* The hero's position and his teleport: the port asks from the collision controller, here its work is found through the task list. */
static void move_party(void)
{
    uint32_t task = rd32(A_TASK_RUNNING);

    for (int guard = 0; task != 0 && guard < 4096; guard++, task = rd32(task + 0x40u)) {
        uint32_t work, model;
        unsigned id;

        if (task > IS_TOP) {
            return;
        }
        if (strcmp((const char *)P4_G2H(task), "collision controler") != 0 || (work = rd32(task + 0x3cu)) == 0 || rd32(work + 0xcu) == 0) {
            continue;   /* a person of the scene has no FldUnit */
        }
        id = (unsigned)rd16s(work + 8u) & 0x3ffu;
        model = rd32(work + 0x10u);
        if (id < 3 && model >= 0x00100000u && model < IS_TOP) {
            p4pc_input_script_hero(id, (float *)P4_G2H(model + 0x30u));
        }
    }
}

/* Runs the script for one game frame. Returns the buttons held, or -1 - CODE when the script leaves. */
int engine_flip(void)
{
    int code = setjmp(leave);
    uint16_t buttons;

    if (code != 0) {
        return -code;
    }
    flips++;
    if (can_call) {
        read_trace();
    }
    move_party();
    buttons = p4pc_input_script_buttons(flips);
    move_party();
    if (can_call) {
        begin_trace();
    }
    return buttons;
}

unsigned engine_flips(void) { return flips; }
const char *engine_shot(void) { return shot_path; }
void engine_shot_done(void) { shot_path[0] = '\0'; }
void engine_log(const char *line) { p4pc_input_script_log_line(line); }

/* Waits until the word at `a` differs from `old`: 1, or 0 after `ms`. */
int engine_wait(volatile uint32_t *a, uint32_t old, unsigned ms)
{
    struct timespec from, now;

    clock_gettime(CLOCK_MONOTONIC, &from);
    for (unsigned spins = 0; *a == old; spins++) {
        usleep(20);
        clock_gettime(CLOCK_MONOTONIC, &now);
        if ((now.tv_sec - from.tv_sec) * 1000 + (now.tv_nsec - from.tv_nsec) / 1000000 > (long)ms) {
            return 0;
        }
    }
    return 1;
}

/* The movie's own count of the picture the game got last, or -1. */
int engine_movie_frame(void)
{
    const uint32_t w = moviePlayer();
    return w == 0 || movieOver() ? -1 : (int)rd32(w + MOVIE_FRAME);
}
