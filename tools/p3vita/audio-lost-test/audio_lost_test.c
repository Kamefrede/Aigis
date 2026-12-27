/* The mixer's output across a device that dies (p4snd_mixer.c, P4SND_REOPENS_OUTPUT), on SDL's own audio code: SDL's "disk" driver stands for the Vita's,
 * and the file it writes to is made up here, so a write, as sceAudioOutOutput, fails when the test says so (run.sh). SDL gives a device up after one failed
 * write whatever the driver. */
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4snd.h"

#define FOREVER 1000000

static int sFailures;
#define CHECK(cond, ...)                                       \
    do {                                                       \
        if (!(cond)) {                                         \
            printf("line %d: %s: ", __LINE__, #cond);          \
            printf(__VA_ARGS__);                               \
            putchar('\n');                                     \
            sFailures++;                                       \
        }                                                      \
    } while (0)

/* ---- the device */

static char sDevicePath[4096]; /* SDL wants a regular file; nothing reaches it */
static _Atomic(FILE *) sDevice;
static _Atomic uint64_t sPlayedUntilNs;
static atomic_int sOpens, sOpensToFail, sDead, sDiesAtOnce, sSoundWrites;
static SDL_ThreadID sGameThread;
static atomic_int sSlowCallsOnGameThread;

static void *next_symbol(const char *name) { return dlsym(RTLD_NEXT, name); }

static FILE *open_device(const char *path, const char *mode, const char *symbol)
{
    FILE *(*real)(const char *, const char *);

    *(void **)&real = next_symbol(symbol);
    if (strcmp(path, sDevicePath) != 0) return real(path, mode);
    if (SDL_GetCurrentThreadID() == sGameThread) sSlowCallsOnGameThread++;
    sOpens++;
    if (sOpensToFail > 0) {
        sOpensToFail--;
        return NULL;
    }
    sDead = sDiesAtOnce;
    sPlayedUntilNs = SDL_GetTicksNS();
    return sDevice = real(path, mode);
}
FILE *fopen(const char *path, const char *mode) { return open_device(path, mode, "fopen"); }
FILE *fopen64(const char *path, const char *mode) { return open_device(path, mode, "fopen64"); }

size_t fwrite(const void *data, size_t size, size_t count, FILE *file)
{
    size_t (*real)(const void *, size_t, size_t, FILE *);

    *(void **)&real = next_symbol("fwrite");
    if (file == NULL || file != sDevice) return real(data, size, count, file);
    /* SDL 3.4.2 goes on without a pause from a failed write until the game pumps its events, so there a failed write takes its time too. 3.4.16, the
     * Vita's, waits as long as the sound would have taken. */
    if (sDead && SDL_GetVersion() >= SDL_VERSIONNUM(3, 4, 16)) return 0;
    /* As sceAudioOutOutput: the call waits for the device, which plays 48000 frames of two floats a second. */
    if (SDL_GetTicksNS() < sPlayedUntilNs) SDL_DelayPrecise(sPlayedUntilNs - SDL_GetTicksNS());
    sPlayedUntilNs += size * count * 1000000000ull / (48000 * 2 * sizeof(float));
    if (sDead) return 0;
    for (size_t i = 0; i < size * count; i++) {
        if (((const char *)data)[i] != 0) {
            sSoundWrites++;
            break;
        }
    }
    return count;
}

int fclose(FILE *file)
{
    int (*real)(FILE *);

    *(void **)&real = next_symbol("fclose");
    if (file == sDevice) {
        sDevice = NULL;
        if (SDL_GetCurrentThreadID() == sGameThread) sSlowCallsOnGameThread++;
        SDL_Delay(400); /* a console may take its time */
    }
    return real(file);
}

/* ---- the port around the mixer */

uint64_t p4_os_now_ns(void) { return SDL_GetTicksNS(); }
int p4_os_virtual_clock(void) { return 0; }

/* ---- the game: 60 updates a second, which pump the events */

static P4SndVoice *sVoice;
static uint64_t sLongestUpdateNs;

static void feed(double seconds) /* the audio thread, as movie_audio.c: a stream that never runs dry */
{
    static int16_t pcm[4800];

    (void)seconds;
    if (pcm[0] == 0) {
        for (int i = 0; i < 4800; i++) pcm[i] = 8000;
    }
    while (sVoice != NULL && p4snd_stream_room(sVoice) >= 4800) {
        p4snd_stream_write(sVoice, 0, 0, pcm, 4800);
        p4snd_stream_commit(sVoice, 4800);
    }
}

static void game(int ms, int pumps)
{
    const uint64_t end = SDL_GetTicks() + ms;

    while (SDL_GetTicks() < end) {
        const uint64_t start = SDL_GetTicksNS();
        uint64_t took;
        SDL_Event event;

        if (pumps) {
            SDL_PumpEvents();
            while (SDL_PollEvent(&event)) {
            }
        }
        p4snd_set_user_volume(0.5f);
        took = SDL_GetTicksNS() - start;
        sLongestUpdateNs = took > sLongestUpdateNs ? took : sLongestUpdateNs;
        SDL_Delay(16);
    }
}

/* The mixer's time against the real one. A stream that plays too slowly holds up a movie, one that plays too fast ran from two threads. */
static void check_time(int ms, uint32_t consumed)
{
    const int played = (int)(consumed / 48);

    CHECK(abs(played - ms) <= 100 + ms / 20, "the mixer played %d ms in %d ms", played, ms);
}

#define TIMED(ms, pumps)                                             \
    do {                                                             \
        const uint32_t before_ = p4snd_stream_consumed(sVoice);      \
        const uint64_t start_ = SDL_GetTicks();                      \
        game(ms, pumps);                                             \
        check_time((int)(SDL_GetTicks() - start_), p4snd_stream_consumed(sVoice) - before_); \
    } while (0)

static int sound_reaches_the_device(void)
{
    const int before = sSoundWrites;

    game(200, 1);
    return sSoundWrites > before;
}

int main(int argc, char **argv)
{
    const char *scenario = argc > 1 ? argv[1] : "";

    snprintf(sDevicePath, sizeof sDevicePath, "%s.device", argv[0]);
    srand((unsigned)(argc > 2 ? atoi(argv[2]) : 1));
    sGameThread = SDL_GetCurrentThreadID();
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "disk");
    SDL_SetHint(SDL_HINT_AUDIO_DISK_OUTPUT_FILE, sDevicePath);
    SDL_SetHint(SDL_HINT_AUDIO_DISK_TIMESCALE, "0"); /* fwrite keeps the time */
    CHECK(SDL_Init(SDL_INIT_EVENTS), "%s", SDL_GetError());
    p4snd_add_tick_hook(feed);
    CHECK(p4snd_open() == 0, "no device");
    sSlowCallsOnGameThread = 0;
    sVoice = p4snd_stream_create(1, 48000);
    p4snd_voice_set_rate(sVoice, 48000);
    p4snd_voice_set_gain(sVoice, 0, 1.0f, 1.0f);
    p4snd_voice_play(sVoice, 1);
    game(100 + rand() % 300, 1);
    CHECK(sound_reaches_the_device(), "before the loss");

    if (strcmp(scenario, "healthy") == 0) {
        TIMED(3000, 1);
        CHECK(sOpens == 1, "%d opens", (int)sOpens);
    } else if (strcmp(scenario, "once") == 0) {
        sDead = 1;
        TIMED(1000, 1);
        CHECK(sOpens == 2, "%d opens", (int)sOpens);
        CHECK(sound_reaches_the_device(), "after the loss");
    } else if (strcmp(scenario, "late") == 0) {
        sOpensToFail = 3;
        sDead = 1;
        TIMED(5000, 1);
        CHECK(sOpens == 5, "%d opens", (int)sOpens);
        CHECK(sound_reaches_the_device(), "after the loss");
    } else if (strcmp(scenario, "never") == 0) {
        sOpensToFail = FOREVER;
        sDead = 1;
        TIMED(8000, 1);
        CHECK(sOpens == 6, "%d opens", (int)sOpens);
    } else if (strcmp(scenario, "dies-again") == 0) {
        sDiesAtOnce = 1;
        sDead = 1;
        TIMED(8000, 1);
        CHECK(sOpens == 6, "%d opens", (int)sOpens);
        CHECK(!sound_reaches_the_device(), "from a device that died");
    } else if (strcmp(scenario, "busy-game") == 0) { /* a load that reads no pad while the device dies */
        sDead = 1;
        TIMED(1500, 0);
        TIMED(1000, 1);
        CHECK(sound_reaches_the_device(), "after the loss");
    } else if (strcmp(scenario, "two-sleeps") == 0) { /* the second loss, much later, gets all its tries too */
        sOpensToFail = 3;
        sDead = 1;
        TIMED(5000, 1);
        game(11000, 1);
        sOpensToFail = 3;
        sDead = 1;
        TIMED(5000, 1);
        CHECK(sound_reaches_the_device(), "after the second loss");
    } else {
        CHECK(0, "no scenario \"%s\"", scenario);
    }
    CHECK(sSlowCallsOnGameThread == 0, "the game's thread opened or closed the device");
    CHECK(sLongestUpdateNs < 200000000, "an update of the game took %.0f ms", (double)sLongestUpdateNs / 1e6);
    printf("%s: %d opens, longest update %.1f ms\n", scenario, (int)sOpens, (double)sLongestUpdateNs / 1e6);
    fflush(stdout);
    _Exit(sFailures != 0); /* the mixer's threads run for as long as the game */
}
