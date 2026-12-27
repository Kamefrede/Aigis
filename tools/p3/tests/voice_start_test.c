/* The first samples of a voice (src/platform/sound/p4snd_mixer.c): a sound effect and a stream start at their own volume, whatever the voice
 * played before. The PS2 writes the volume registers before the key on. A volume that changes while the voice sounds still has its ramp.
 *
 * Build and run (from the repository root):
 *   cc -O1 -DP4SND_HEADLESS -Iinclude -Isrc/platform/sound tools/p3/tests/voice_start_test.c src/platform/sound/p4snd_mixer.c \
 *     src/platform/sound/p4snd_detmath.c src/platform/sound/p4snd_reverb.c src/platform/sound/vag.c -lm -lpthread -o voice_start_test && ./voice_start_test
 * Exit 0 = passes, 1 = a check failed. */
#include <math.h>
#include <stdio.h>

#include "p4snd.h"

#define CHUNK 240
#define LEVEL 8192      /* a quarter of full scale: far below the limiter */
#define SOUND_FRAMES 4096
#define INSTANT 0x00ff, 0x5fc0 /* the envelope registers of a voice that is at full level at once and stays there */

static int fails;
static int16_t level_pcm[SOUND_FRAMES];
static float out[2 * CHUNK];

static void expect(const char *what, int frame, float volume)
{
    const float heard = out[2 * frame] / ((float)LEVEL / 32768.0f);

    if (fabsf(heard - volume) > 0.02f) {
        fprintf(stderr, "voice_start_test: FAIL %s: frame %d is at %.3f, not %.3f\n", what, frame, heard, volume);
        fails++;
    }
}

static void effect_starts_at_its_volume(void)
{
    P4SndSample sound = {.pcm = level_pcm, .frames = SOUND_FRAMES};
    P4SndVoice *voice = p4snd_sample_create();

    p4snd_voice_set_gain(voice, 0, 0.8f, 0.8f);
    p4snd_sample_start(voice, &sound, P4SND_RATE, INSTANT);
    p4snd_render(out, CHUNK);
    expect("a new effect", 8, 0.8f);
    expect("a new effect", CHUNK - 1, 0.8f);

    p4snd_voice_set_gain(voice, 0, 0.2f, 0.2f);
    p4snd_render(out, CHUNK);
    expect("a volume that changes in the sound", CHUNK / 2, 0.5f);

    p4snd_voice_set_gain(voice, 0, 0.8f, 0.8f);
    p4snd_sample_start(voice, &sound, P4SND_RATE, INSTANT);
    p4snd_render(out, CHUNK);
    expect("an effect on a voice that was softer", 8, 0.8f);
    p4snd_voice_destroy(voice);
}

static void feed(P4SndVoice *voice)
{
    p4snd_stream_write(voice, 0, 0, level_pcm, 2 * CHUNK);
    p4snd_stream_commit(voice, 2 * CHUNK);
}

static void stream_starts_at_its_volume(void)
{
    P4SndVoice *voice = p4snd_stream_create(1, SOUND_FRAMES);

    p4snd_voice_set_rate(voice, P4SND_RATE);
    p4snd_voice_set_gain(voice, 0, 0.7f, 0.7f);
    feed(voice);
    p4snd_voice_play(voice, 1);
    p4snd_render(out, CHUNK);
    expect("a new stream", 8, 0.7f);

    p4snd_voice_set_gain(voice, 0, 0.0f, 0.0f);
    p4snd_render(out, CHUNK);
    p4snd_voice_play(voice, 0);
    p4snd_stream_flush(voice);
    p4snd_voice_set_gain(voice, 0, 0.7f, 0.7f);
    feed(voice);
    p4snd_voice_play(voice, 1);
    p4snd_render(out, CHUNK);
    expect("a stream after one that was muted", 8, 0.7f);

    p4snd_voice_set_gain(voice, 0, 0.1f, 0.1f);
    feed(voice);
    p4snd_voice_play(voice, 1);
    p4snd_render(out, CHUNK);
    expect("play on a stream that plays", CHUNK / 2, 0.4f);
    p4snd_voice_destroy(voice);
}

int main(void)
{
    for (int i = 0; i < SOUND_FRAMES; i++) {
        level_pcm[i] = LEVEL;
    }
    effect_starts_at_its_volume();
    stream_starts_at_its_volume();
    if (fails == 0) {
        puts("voice_start_test: every voice starts at its own volume");
    }
    return fails != 0;
}
