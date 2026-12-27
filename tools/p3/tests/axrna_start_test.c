/* The start of a stream (src/platform/sound/axrna.c): it sounds from a block boundary of the PS2's IOP driver, 5.25 to 6.25 blocks of 512 samples
 * after play, in every phase of the pass count and also on a renderer that played before. The game hears of the first block only once it has sounded.
 *
 * Build and run (from the repository root):
 *   clang -m32 -msse2 -mfpmath=sse -no-pie -O1 -DP4_PC=1 -DP4SND_HEADLESS -Iinclude -Isrc/platform/sound tools/p3/tests/axrna_start_test.c \
 *     src/platform/sound/axrna.c src/platform/sound/p4snd_mixer.c src/platform/sound/p4snd_detmath.c src/platform/sound/p4snd_reverb.c \
 *     src/platform/sound/vag.c src/platform/gport.c src/platform/os/os_posix.c -lm -lpthread -o axrna_start_test && ./axrna_start_test
 * Exit 0 = passes, 1 = a check failed. */
#include <math.h>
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
#define STREAM_SAMPLES 4096

typedef struct AXRNA_OBJ AXRNA_OBJ;
extern void AXRNA_Init(void);
extern AXRNA_OBJ *AXRNA_Create(uint32_t channels, uint32_t joints);
extern void AXRNA_SetSfreq(AXRNA_OBJ *rna, int32_t rate);
extern void AXRNA_SetTransSw(AXRNA_OBJ *rna, int32_t on);
extern void AXRNA_SetPlaySw(AXRNA_OBJ *rna, int32_t on);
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
    }
    if (fails == 0) {
        puts("axrna_start_test: every stream sounds from the driver's block, whole");
    }
    return fails != 0;
}

int main(int argc, char **argv)
{
    return p4t_guest_map(PASS_COUNT, 4) != 0 ? 1 : p4t_on_guest_stack(run, argc, argv);
}
