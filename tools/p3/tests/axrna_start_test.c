/* The start of a stream and every change in it (src/platform/sound/axrna.c): it sounds from a block boundary of the PS2's IOP driver, 5.25 to 6.25 blocks of 512 samples
 * after play, in every phase of the pass count and also on a renderer that played before. The game hears of the first block only once it has sounded.
 * A volume, a pan, a stop, a restart and a pause take effect at such a boundary too, as a step. A destroyed
 * stream ends after 2 to 3 blocks.
 *
 * Build and run (from the repository root):
 *   clang -m32 -msse2 -mfpmath=sse -no-pie -O1 -DP4_PC=1 -DP4SND_HEADLESS -Iinclude -Isrc/platform/sound tools/p3/tests/axrna_start_test.c \
 *     src/platform/sound/axrna.c src/platform/sound/p4snd_mixer.c src/platform/sound/p4snd_detmath.c src/platform/sound/p4snd_reverb.c \
 *     src/platform/sound/vag.c src/platform/gport.c src/platform/os/os_posix.c -lm -lpthread -o axrna_start_test && ./axrna_start_test
 * Exit 0 = passes, 1 = a check failed. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "guest_test.h"
#include "p4snd.h"
#include "../../../src/cri/cri_mem.h"

#define PASS_COUNT 0x00787568u
#define PASS_FRAMES 1602 /* two VBLANKs of 59.94 Hz */
#define BLOCK 512
#define LEVEL 8192
#define PASSES 24
#define PHASES 40
#define CHANGE_TICKS 6.2525
#define DESTROY_TICKS 3.0
#define STREAM_SAMPLES 4096

typedef struct AXRNA_OBJ AXRNA_OBJ;
extern void AXRNA_Init(void);
extern AXRNA_OBJ *AXRNA_Create(uint32_t channels, uint32_t joints);
extern void AXRNA_SetSfreq(AXRNA_OBJ *rna, int32_t rate);
extern void AXRNA_SetTransSw(AXRNA_OBJ *rna, int32_t on);
extern void AXRNA_SetPlaySw(AXRNA_OBJ *rna, int32_t on);
extern void AXRNA_SetOutVol(AXRNA_OBJ *rna, int32_t volume);
extern void AXRNA_SetOutPan(AXRNA_OBJ *rna, int32_t channel, int32_t pan);
extern void AXRNA_Destroy(AXRNA_OBJ *rna);
extern int32_t AXRNA_GetNumData(AXRNA_OBJ *rna);
extern void AXRNA_ExecServer(void);

typedef struct {
    uint32_t table;
    int32_t left; /* bytes */
    uint32_t pcm;
} Joint;

static float out[2 * PASS_FRAMES];

static int32_t joint_data(void *joint, int32_t line)
{
    (void)line;
    return ((Joint *)joint)->left;
}

static void joint_get(void *joint, int32_t line, int32_t bytes, Ck *chunk)
{
    Joint *j = joint;

    (void)line;
    chunk->data = j->pcm;
    chunk->len = bytes < j->left ? bytes : j->left;
    if (chunk->len > STREAM_SAMPLES * 2) { /* no more than the buffer holds: the caller asks again */
        chunk->len = STREAM_SAMPLES * 2;
    }
    j->left -= chunk->len;
}

static void joint_put(void *joint, int32_t line, Ck *chunk)
{
    (void)joint;
    (void)line;
    (void)chunk;
}

/* 0 when the stream starts in time and is heard whole. */
static int play(AXRNA_OBJ *rna, Joint *joint, uint32_t count)
{
    int first = -1, heard = 0, told = -1;

    P4_G32(PASS_COUNT) = count;
    joint->left = STREAM_SAMPLES * 2;
    AXRNA_SetTransSw(rna, 1);
    AXRNA_ExecServer();
    AXRNA_SetPlaySw(rna, 1);
    for (int pass = 0; pass < PASSES; pass++) {
        p4snd_render(out, PASS_FRAMES);
        for (int i = 0; i < PASS_FRAMES; i++) {
            if (out[2 * i] != 0.0f) {
                first = first < 0 ? pass * PASS_FRAMES + i : first;
                heard++;
            }
        }
        P4_G32(PASS_COUNT) = count + (uint32_t)pass + 1;
        AXRNA_ExecServer();
        if (told < 0 && AXRNA_GetNumData(rna) < STREAM_SAMPLES) {
            told = (pass + 1) * PASS_FRAMES;
        }
    }
    AXRNA_SetTransSw(rna, 0);
    AXRNA_SetPlaySw(rna, 0);

    const double blocks = (2.0 * count + 203.0) * 93.75 / 59.94 - 0.93675 + (double)first / BLOCK;
    if (first < 5.25 * BLOCK - 1 || first > 6.26 * BLOCK || fabs(blocks - round(blocks)) > 0.01 || told < first + BLOCK - 4 ||
        heard != STREAM_SAMPLES) {
        fprintf(stderr, "axrna_start_test: FAIL count %u: sounds from frame %d, told at %d, %d samples heard\n", (unsigned)count, first, told, heard);
        return 1;
    }
    return 0;
}

enum { VOLUME, PAN, STOP, STOP_DESTROY, RESTART, PAUSE, FADE, KINDS };
static const char *const names[KINDS] = {"volume", "pan", "stop", "stop and destroy", "stop and restart", "pause and resume", "fade"};

/* Output frames from the pass with this count to the block that a change in it is heard from. */
static int block_ahead(uint32_t count, double ticks)
{
    const double now = (2.0 * count + 203.0) * 93.75 / 59.94 - 0.93675;

    return (int)((floor(now + ticks) - now) * BLOCK);
}

static void next_pass(uint32_t *count, float *left)
{
    p4snd_render(out, PASS_FRAMES);
    for (int i = 0; i < PASS_FRAMES; i++) {
        left[i] = out[2 * i];
    }
    P4_G32(PASS_COUNT) = ++*count;
    AXRNA_ExecServer();
}

static int is_level(float value, float level)
{
    return fabsf(value - level) < 0.0005f;
}

/* 0 when a change in a playing stream is heard as one step, at the block that a start in the same pass would sound from,
 * or at an earlier one when the stream is destroyed. */
static int change(uint32_t joints, Joint *joint, uint32_t count, int kind)
{
    static float heard[12 * PASS_FRAMES];
    AXRNA_OBJ *rna = AXRNA_Create(1, joints);
    const int fade_end = 3 * PASS_FRAMES;
    int at, wrong = -1;
    float full, after;

    AXRNA_SetSfreq(rna, P4SND_RATE);
    P4_G32(PASS_COUNT) = count;
    joint->left = 40 * PASS_FRAMES * 2;
    AXRNA_SetTransSw(rna, 1);
    AXRNA_ExecServer();
    AXRNA_SetPlaySw(rna, 1);
    for (int pass = 0; pass < 4; pass++) {
        next_pass(&count, heard);
    }
    full = heard[PASS_FRAMES - 1];
    after = full;
    at = block_ahead(count, kind == STOP_DESTROY ? DESTROY_TICKS : CHANGE_TICKS);
    switch (kind) {
    case VOLUME:
        AXRNA_SetOutVol(rna, -200);
        after = full / 10.0f;
        break;
    case PAN:
        AXRNA_SetOutPan(rna, 0, 15);
        after = 0.0f;
        break;
    case STOP:
    case STOP_DESTROY:
    case RESTART:
        AXRNA_SetTransSw(rna, 0);
        AXRNA_SetPlaySw(rna, 0);
        after = 0.0f;
        break;
    case PAUSE:
        AXRNA_SetPlaySw(rna, 0);
        after = 0.0f;
        break;
    }
    if (kind == STOP_DESTROY) {
        AXRNA_Destroy(rna);
        rna = NULL;
    }
    if (kind == RESTART) { /* the next music, on the same renderer in the same pass: no gap and no overlap */
        AXRNA_SetOutVol(rna, -200);
        AXRNA_SetTransSw(rna, 1);
        AXRNA_ExecServer();
        AXRNA_SetPlaySw(rna, 1);
        after = full / 10.0f;
    }
    if (kind == FADE) {
        float levels[4] = {full}, right;
        int from[3];

        for (int i = 0; i < 3; i++) {
            from[i] = i * PASS_FRAMES + block_ahead(count, CHANGE_TICKS);
            AXRNA_SetOutVol(rna, -60 * (i + 1));
            p4snd_cri_gains(-60 * (i + 1), 0, &levels[i + 1], &right);
            levels[i + 1] *= LEVEL / 32768.0f;
            next_pass(&count, heard + i * PASS_FRAMES);
        }
        for (int pass = 3; pass < 8; pass++) {
            next_pass(&count, heard + pass * PASS_FRAMES);
        }
        for (int i = 0; i < fade_end + 2 * PASS_FRAMES && wrong < 0; i++) {
            const int step = i >= from[2] + 2 ? 3 : i >= from[1] + 2 ? 2 : i >= from[0] + 2 ? 1 : 0;
            const int edge = abs(i - from[0]) <= 2 || abs(i - from[1]) <= 2 || abs(i - from[2]) <= 2;

            if (!edge && !is_level(heard[i], levels[step])) {
                wrong = i;
            }
        }
    } else {
        int resumed = 8 * PASS_FRAMES;

        for (int pass = 0; pass < 8; pass++) {
            if (kind == PAUSE && pass == 4) {
                resumed = 4 * PASS_FRAMES + block_ahead(count, CHANGE_TICKS);
                AXRNA_SetPlaySw(rna, 1);
            }
            next_pass(&count, heard + pass * PASS_FRAMES);
        }
        for (int i = 0; i < 8 * PASS_FRAMES && wrong < 0; i++) {
            const int edge = abs(i - at) <= 2 || abs(i - resumed) <= 2;

            if (!edge && !is_level(heard[i], i < at || i > resumed ? full : after)) {
                wrong = i;
            }
        }
    }
    if (rna != NULL) {
        AXRNA_SetTransSw(rna, 0);
        AXRNA_SetPlaySw(rna, 0);
        AXRNA_Destroy(rna);
    }
    for (int pass = 0; pass < 3; pass++) {
        p4snd_render(out, PASS_FRAMES);
    }
    if (full <= 0.0f || wrong >= 0) {
        fprintf(stderr, "axrna_start_test: FAIL count %u: %s due at frame %d, wrong level at %d\n", (unsigned)count, names[kind], at, wrong);
        return 1;
    }
    return 0;
}

/* 0 when a pause loses no sample and repeats none. */
static int pause_whole(AXRNA_OBJ *rna, Joint *joint, uint32_t count)
{
    static float heard[PASS_FRAMES];
    int samples = 0;

    P4_G32(PASS_COUNT) = count;
    joint->left = 2 * STREAM_SAMPLES * 2;
    AXRNA_SetTransSw(rna, 1);
    AXRNA_ExecServer();
    AXRNA_SetPlaySw(rna, 1);
    for (int pass = 0; pass < PASSES; pass++) {
        if (pass == 3 || pass == 7) {
            AXRNA_SetPlaySw(rna, pass == 7);
        }
        next_pass(&count, heard);
        for (int i = 0; i < PASS_FRAMES; i++) {
            samples += heard[i] != 0.0f;
        }
    }
    AXRNA_SetTransSw(rna, 0);
    AXRNA_SetPlaySw(rna, 0);
    if (samples != 2 * STREAM_SAMPLES) {
        fprintf(stderr, "axrna_start_test: FAIL count %u: %d samples heard around a pause\n", (unsigned)count, samples);
        return 1;
    }
    return 0;
}

static int run(int argc, char **argv)
{
    uint32_t *table = p4t_galloc(10 * sizeof *table, 16), *joints = p4t_galloc(sizeof *joints, 16);
    Joint *joint = p4t_galloc(sizeof *joint, 16);
    int16_t *pcm = p4t_galloc(STREAM_SAMPLES * sizeof *pcm, 16);
    AXRNA_OBJ *rna;
    int fails = 0;

    (void)argc;
    (void)argv;
    for (int i = 0; i < STREAM_SAMPLES; i++) {
        pcm[i] = LEVEL;
    }
    table[6] = (uint32_t)(uintptr_t)joint_get;
    table[8] = (uint32_t)(uintptr_t)joint_put;
    table[9] = (uint32_t)(uintptr_t)joint_data;
    joint->table = P4_H2G(table);
    joint->pcm = P4_H2G(pcm);
    joints[0] = P4_H2G(joint);
    p4snd_use_offline();
    AXRNA_Init();
    rna = AXRNA_Create(1, P4_H2G(joints));
    AXRNA_SetSfreq(rna, P4SND_RATE);
    for (uint32_t phase = 0; phase < PHASES; phase++) {
        fails += play(rna, joint, 1000 + 7 * phase);
        fails += pause_whole(rna, joint, 1000 + 7 * phase);
        for (int kind = 0; kind < KINDS; kind++) {
            fails += change(P4_H2G(joints), joint, 1000 + 7 * phase, kind);
        }
    }
    if (fails == 0) {
        puts("axrna_start_test: every stream starts, changes and stops at the driver's block");
    }
    return fails != 0;
}

int main(int argc, char **argv)
{
    return p4t_guest_map(PASS_COUNT, 4) != 0 ? 1 : p4t_on_guest_stack(run, argc, argv);
}
