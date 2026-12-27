/* The envelope of a sound effect's voice (src/platform/sound/spu_adsr.h) through the mixer: a sample of one level is heard with the level of the envelope.
 * The times are those of the SPU2's rates at 48 kHz, worked out from the registers.
 *
 * Build and run (from the repository root):
 *   cc -O1 -DP4SND_HEADLESS -Iinclude -Isrc/platform/sound tools/p3/tests/spu_adsr_test.c src/platform/sound/p4snd_mixer.c \
 *     src/platform/sound/p4snd_detmath.c src/platform/sound/p4snd_reverb.c src/platform/sound/vag.c -lm -lpthread -o spu_adsr_test && ./spu_adsr_test
 * Exit 0 = passes, 1 = a check failed. */
#include <math.h>
#include <stdio.h>

#include "p4snd.h"

#define CHUNK 256
#define LEVEL 8192 /* a quarter of full scale: far below the limiter */
#define FRAMES 65536

static int fails;
static int16_t level_pcm[FRAMES];
static float heard[2 * FRAMES];

/* Plays the level for FRAMES frames, with the key off at the chunk border `off` (0: never). */
static void play(uint16_t adsr1, uint16_t adsr2, int off)
{
    P4SndSample sound = {.pcm = level_pcm, .frames = FRAMES, .has_loop = 1};
    P4SndVoice *voice = p4snd_sample_create();

    p4snd_voice_set_gain(voice, 0, 1.0f, 1.0f);
    p4snd_sample_start(voice, &sound, P4SND_RATE, adsr1, adsr2);
    for (int at = 0; at < FRAMES; at += CHUNK) {
        if (off != 0 && at == off) {
            p4snd_sample_release(voice);
        }
        p4snd_render(heard + 2 * at, CHUNK);
    }
    p4snd_voice_destroy(voice);
}

static void expect(const char *what, int frame, double level)
{
    const double is = heard[2 * frame] / (LEVEL / 32768.0);

    if (fabs(is - level) > 0.005) {
        fprintf(stderr, "spu_adsr_test: FAIL %s: frame %d is at %.3f, not %.3f\n", what, frame, is, level);
        fails++;
    }
}

int main(void)
{
    for (int i = 0; i < FRAMES; i++) {
        level_pcm[i] = LEVEL;
    }
    /* rate 0x2f adds 4 to the level in each sample: 0x6000 after 6144 samples, then the last quarter takes 4 times as long as it did before */
    play(0xafff, 0x5fcb, 0);
    expect("an exponential attack", 3072, 0.375);
    expect("an exponential attack at its knee", 6144, 0.75);
    expect("an exponential attack above its knee", 6144 + 4096, 0.875);
    expect("an exponential attack at its end", 6144 + 8192 + 64, 1.0);
    expect("a sustain that never moves", FRAMES - 1, 1.0);

    play(0x2fff, 0x5fcb, 0);
    expect("a linear attack", 4096, 0.5);
    expect("a linear attack above 0x6000", 7168, 0.875);

    /* the release of shift 11 takes 8 in each sample */
    play(0x80ff, 0x5fcb, 8192);
    expect("an attack at once", 16, 1.0);
    expect("a linear release", 8192 + 2048, 0.5);
    expect("a linear release at its end", 8192 + 4096 + 16, 0.0);

    /* an exponential release takes 8 / 32768 of the level, and each step is rounded down: half a unit more on average. n steps of k / 32768 leave
     * (1 + 0.5 / k) exp(-n k / 32768) - 0.5 / k */
    play(0x80ff, 0x5feb, 8192);
    expect("an exponential release", 8192 + 4096, 1.0625 * exp(-1.0) - 0.0625);

    /* a sustain that falls in a line: shift 11, 8 in each sample */
    play(0x80ff, 0x4b0b, 0);
    expect("a linear fall of the sustain", 2048, 0.5);
    expect("a linear fall of the sustain at its end", 4096 + 32, 0.0);

    /* the decay of shift 10 takes 16 / 32768 of the level, down to the sustain level 8 / 16 */
    play(0x80a7, 0x5fcb, 0);
    expect("a decay", 1024, 1.03125 * exp(-0.5) - 0.03125);
    expect("a decay at the sustain level", 4096, 0.5);
    if (fails == 0) {
        puts("spu_adsr_test: every envelope runs at the SPU2's rates");
    }
    return fails != 0;
}
