/* One side of the floor generator test, or its driver. floor_generator_test.py writes the includes from the decompilation, the overrides and the
 * fix rows, builds this file three times and links the three:
 *   -DSIDE=retail_side    retail's generator (generator.inc, placement.inc, random.inc: the decomp's C and Izanagi's RpRandom)
 *   -DSIDE=port_side      the port's
 *   (neither)             the driver: whole layouts and single placements over many seeds, compared byte by byte
 * Exit 0 = passes, 1 = a check failed. */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Kosaka/Field/k_dungeon.h"
#include "Kosaka/Field/k_field.h"

enum { STATE_WORDS = 31, MAX_ASSERTS = 16 };

typedef struct {
    Field field;
    u32 attempts, failed, rooms;
    u32 random[4 + STATE_WORDS]; /* base, front, back, end as word numbers, then the words */
    u32 draws;
    u32 asserts[MAX_ASSERTS + 1];
    u32 stopped; /* the draw limit ended the run */
} State;

typedef struct {
    u32 whole; /* K_FldDungeon_GenerateLayout, else one K_FldDungeon_PlaceRoomsFrom */
    u32 patternId, x, y, fromX, fromY;
    s32 answer;
    u32 drawLimit;
    u32 quiet; /* the draw log is off, so the port may skip draws; no limit then */
} Run;

#ifdef SIDE
static State *state;
static Run run;
static jmp_buf stop;
static u32 p4pc_rng_draws;
static int p4pc_align_rng_calls_enabled, p4pc_rng_log;
static u32 engine[4 + STATE_WORDS];
#define D_008872E0 ((u8 *)engine)
static const u32 iGpffffb618 = 0;

static void p4pc_align_rng_call(u32 draw, const void *caller) { (void)draw; (void)caller; }
static int p4_golden_ai_native_random(u32 *value) { (void)value; return 0; }
static void p4pc_rng_value(u32 draw, u32 value)
{
    (void)value;
    if (draw >= run.drawLimit) longjmp(stop, 1);
}
#define JOIN(a, b) a##_##b
#define NAME(a, b) JOIN(a, b)
#define OWN(name) NAME(SIDE, name)
#define RpRandom OWN(RpRandom)
#define p4rw_rng_skip rng_skip
#include "random.inc"

#define K_Field_Get OWN(K_Field_Get)
#define K_Assert OWN(K_Assert)
#define datGetScenarioMode OWN(datGetScenarioMode)
#define K_FldDungeon_RotatePattern OWN(RotatePattern)
#define K_FldDungeon_FindPatternPlacement OWN(FindPatternPlacement)
#define K_FldDungeon_PlacePattern OWN(PlacePattern)
#define K_FldDungeon_PlaceRoomsFrom OWN(PlaceRoomsFrom)
#define K_FldDungeon_GenerateLayout OWN(GenerateLayout)
static Field *K_Field_Get(void) { return &state->field; }
static void K_Assert(const char *file, s32 line)
{
    (void)file;
    if (state->asserts[0] < MAX_ASSERTS) state->asserts[++state->asserts[0]] = (u32)line;
}
static s32 datGetScenarioMode(void) { return run.answer; }
static const char sKDungeonSourceFile[] = "k_dungeon.c";
static u32 sDungeonGenerationAttempts, sDungeonGenerationFailed, sDungeonRoomCounter;
#include "generator.inc"

void SIDE(State *s, const Run *r)
{
    state = s;
    run = *r;
    sDungeonGenerationAttempts = s->attempts;
    sDungeonGenerationFailed = s->failed;
    sDungeonRoomCounter = s->rooms;
    p4pc_rng_draws = 0;
    p4pc_rng_log = !run.quiet;
    memcpy(engine, s->random, sizeof engine);
    for (int i = 0; i < 4; i++) engine[i] = (u32)(uintptr_t)&engine[4 + s->random[i]];
    if (setjmp(stop) != 0) {
        s->stopped = 1;
    } else if (run.whole) {
        K_FldDungeon_GenerateLayout(run.patternId, 1);
    } else {
        K_FldDungeon_PlaceRoomsFrom(run.patternId, run.x, run.y, run.fromX, run.fromY);
    }
    s->attempts = s->stopped ? 0 : sDungeonGenerationAttempts; /* the port stores the tries at the end of a cell */
    s->failed = sDungeonGenerationFailed;
    s->rooms = sDungeonRoomCounter;
    memcpy(s->random, engine, sizeof engine);
    for (int i = 0; i < 4; i++) s->random[i] = (engine[i] - (u32)(uintptr_t)&engine[4]) / 4;
    s->draws = p4pc_rng_draws;
}
#else
void retail_side(State *s, const Run *r);
void port_side(State *s, const Run *r);

static u32 seed;
static u32 next(u32 bound)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (seed >> 3) % bound;
}

static void start_state(State *s)
{
    memset(s, 0, sizeof *s);
    for (u32 i = 0; i < sizeof s->field; i++) ((u8 *)&s->field)[i] = (u8)next(256);
    s->field.flags38 = next(4) == 0 ? next(16) : 0;
    for (u32 i = 0; i < STATE_WORDS; i++) s->random[4 + i] = next(1u << 29) * 8 + next(8);
    s->random[1] = next(STATE_WORDS);
    s->random[2] = (s->random[1] + 1 + next(STATE_WORDS - 1)) % STATE_WORDS; /* the two are never on one word */
    s->random[3] = STATE_WORDS;
    s->attempts = next(100);
    s->rooms = next(300);
}

/* A grid as a layout leaves it or worse: random rooms with random doors inside the closed border. */
static void random_grid(State *s, Run *run)
{
    const u32 density = 1 + next(12);
    for (u32 y = 0; y < 16; y++) {
        for (u32 x = 0; x < 16; x++) {
            FieldDungeonCell *cell = &s->field.dungeonCells[y][x];
            cell->occupied = x == 0 || y == 0 || x == 15 || y == 15 ? 2 : next(density + 1) ? 0 : 1 + next(2);
            if (next(2)) cell->patternId = (u8)next(9);
        }
    }
    run->x = next(16);
    run->y = next(16);
    run->fromX = next(16);
    run->fromY = next(16);
    s->field.dungeonStartX = (u8)(next(3) ? 2 + next(12) : run->x);
    s->field.dungeonStartY = (u8)(next(3) ? 2 + next(12) : run->y);
    s->field.dungeonTargetX = (u8)(2 + next(11));
    s->field.dungeonTargetY = (u8)(2 + next(11));
    s->field.dungeonTargetDirection = (u8)next(4);
    s->failed = next(20) == 0;
}

int main(int argc, char **argv)
{
    const u32 part = argc > 1 ? (u32)atoi(argv[1]) : 0, rounds = argc > 2 ? (u32)atoi(argv[2]) : 1000;
    static State retail, port;
    u32 finished = 0, exhausted = 0, rooms = 0, most = 0;
    unsigned long long draws = 0;

    seed = 0x9E3779B9u * (part + 1);
    for (u32 round = 0; round < rounds; round++) {
        Run run = {.whole = next(4) == 0, .patternId = next(9), .answer = (s32)next(2)};
        start_state(&retail);
        if (run.whole) {
            const u32 least = 10 + next(50);
            run.drawLimit = 40000;
            retail.field.dungeonStartX = (u8)next(16);
            retail.field.dungeonStartY = (u8)next(16);
            retail.failed = 1;
            retail.field.dungeonMinOccupiedCells = (u8)least;
            retail.field.dungeonMaxOccupiedCells = (u8)(least + 10 + next(60));
        } else {
            run.drawLimit = 100000;
            random_grid(&retail, &run);
        }
        port = retail;
        retail_side(&retail, &run);
        run.quiet = !retail.stopped && next(4) != 0;
        port_side(&port, &run);
        if (memcmp(&retail, &port, sizeof retail) != 0) {
            printf("round %u of part %u differs: %s, set %u, draws %u and %u\n", round, part, run.whole ? "a layout" : "a placement", run.patternId,
                   retail.draws, port.draws);
            return 1;
        }
        finished += run.whole && !retail.stopped;
        exhausted += !run.whole && retail.attempts > 10000;
        rooms += retail.rooms;
        draws += retail.draws;
        if (retail.draws > most) most = retail.draws;
    }
    printf("part %u: %u rounds equal, %u whole floors, %u cells out of tries, %llu draws, most %u\n", part, rounds, finished, exhausted, draws, most);
    if (finished < rounds / 40 || exhausted < rounds / 100) {
        printf("part %u: too few whole floors or cells out of tries to prove anything\n", part);
        return 1;
    }
    return 0;
}
#endif
