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
const char *p4pc_script_start(const char *file, const char *procedure) { (void)file, (void)procedure; return "only the port starts a script by its name"; }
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
    move_party();
    buttons = p4pc_input_script_buttons(flips);
    move_party();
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
