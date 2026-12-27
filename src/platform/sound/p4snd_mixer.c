/* Shared voice mixer, with SDL output or an explicitly offline console backend. */
#include "p4snd.h"
#include "p4snd_aaudio.h"
#include "p4snd_detmath.h"
#include "p4snd_reverb.h"
#include "spu_gauss_table.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef P4SND_HEADLESS
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef CRITICAL_SECTION MixerMutex;
static MixerMutex *mixer_mutex_create(void)
{
    static MixerMutex lock;
    InitializeCriticalSection(&lock);
    return &lock;
}
static void mixer_lock(MixerMutex *lock) { EnterCriticalSection(lock); }
static int mixer_trylock(MixerMutex *lock) { return TryEnterCriticalSection(lock) != 0; }
static void mixer_unlock(MixerMutex *lock) { LeaveCriticalSection(lock); }
#else
#include <pthread.h>
typedef pthread_mutex_t MixerMutex;
static MixerMutex *mixer_mutex_create(void)
{
    static MixerMutex lock;
    pthread_mutexattr_t attributes;
    if (pthread_mutexattr_init(&attributes)) abort();
    if (pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_RECURSIVE) ||
        pthread_mutex_init(&lock, &attributes)) abort();
    pthread_mutexattr_destroy(&attributes);
    return &lock;
}
static void mixer_lock(MixerMutex *lock) { pthread_mutex_lock(lock); }
static int mixer_trylock(MixerMutex *lock) { return pthread_mutex_trylock(lock) == 0; }
static void mixer_unlock(MixerMutex *lock) { pthread_mutex_unlock(lock); }
#endif
#else
#include <SDL3/SDL.h>
typedef SDL_Mutex MixerMutex;
static MixerMutex *mixer_mutex_create(void) { return SDL_CreateMutex(); }
static void mixer_lock(MixerMutex *lock) { SDL_LockMutex(lock); }
static int mixer_trylock(MixerMutex *lock) { return SDL_TryLockMutex(lock); }
static void mixer_unlock(MixerMutex *lock) { SDL_UnlockMutex(lock); }
#endif

#include "p4pc/content_digest.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include "p4pc/profile_trace.h"
#ifdef __vita__
#include "../vita/audio_vita.h"
#endif

/* Weak: a test target that links this file without content_digest.c has no P4PC_AUDIO_HASH (diag_hash_on says so), as with p4pc_flip_count below. */
extern void p4_content_digest_begin(P4ContentDigest *state) __attribute__((weak));
extern void p4_content_digest_update(P4ContentDigest *state, const void *data, size_t size) __attribute__((weak));
extern void p4_content_digest_end(P4ContentDigest *state, char hex[P4_CONTENT_DIGEST_HEX + 1]) __attribute__((weak));

/* The diagnostics clock. The SDL-free console target links no OS glue, so it reads the platform monotonic clock itself. */
#ifdef P4SND_HEADLESS
#ifdef _WIN32
static uint64_t mixer_now_ns(void)
{
    LARGE_INTEGER frequency, counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (uint64_t)(counter.QuadPart / frequency.QuadPart) * 1000000000ull +
           (uint64_t)(counter.QuadPart % frequency.QuadPart) * 1000000000ull / (uint64_t)frequency.QuadPart;
}
#else
#include <time.h>
static uint64_t mixer_now_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
#endif
#else
#define mixer_now_ns p4_os_now_ns
#endif

#define MAX_VOICES 64
#define RENDER_CHUNK 1024
#define CHUNK_FRAMES 240
#define MAX_HOOKS 4
#define LATER_GAINS 8
#define SAME_BLOCK 256 /* frames: changes this close together belong to one block of the driver */
#define TAIL_FRAMES 4096

enum { KIND_FREE = 0, KIND_STREAM, KIND_SAMPLE, KIND_SOURCE };
enum { ENV_OFF = 0, ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };

typedef struct {
    uint32_t due; /* output frames until it is heard */
    float l[P4SND_MAX_CH], r[P4SND_MAX_CH];
} LaterGain;

/* What a stopped stream still has to play: a ring of TAIL_FRAMES stereo frames from `at`. */
typedef struct {
    float *pcm;
    uint32_t at, left;
} Tail;

struct P4SndVoice {
    int kind;
    int playing;
    int category; /* P4SndCategory: whose volume scales this voice */
    int nch;
    double rate; /* source frames per second */
    float target_l[P4SND_MAX_CH], target_r[P4SND_MAX_CH];
    float cur_l[P4SND_MAX_CH], cur_r[P4SND_MAX_CH];

    P4SndSourceRender source_render;
    void *source_context;
    /* stream: ring per channel; counters wrap at 2^32 */
    int16_t *ring[P4SND_MAX_CH];
    uint32_t cap;
    _Atomic uint32_t wr; /* frames committed by the producer */
    _Atomic uint32_t rd; /* frames consumed, published by the mixer */
    _Atomic uint32_t delay; /* remaining output frames before stream consumption */
    LaterGain later[LATER_GAINS]; /* in the order in which they are heard */
    int later_count;
    Tail tail; /* its memory comes with the first stop */
    uint32_t rd_local;   /* mixer-private copy */
    double frac;
    int fed;             /* the mixer has read at least one frame since the stream was made or flushed */
    uint32_t dry;        /* output frames since the ring ran empty, after it had been fed (a stream that starved in the middle, not one that has not begun) */

    /* sample */
    P4SndSample *smp; /* shared by the voices playing it; they decode it further (P4SndSample.vag) */
    uint32_t spos;
    int interp;     /* P4SND_INTERP_*, fixed when the sample starts */
    uint32_t sp12;  /* gauss path: the SPU2 pitch counter's fraction, 12 bits (a step of 0x1000 is one source frame) */
    uint32_t step12; /* gauss path: the SPU2 pitch register (0..0x3FFF) derived from rate */
    int done;
    int env_state;
    float env_level;
    float env_atk, env_dec, env_sus, env_rel; /* per-output-frame increments / decay factors */
    int env_rel_linear;                       /* env_rel is a per-frame step to subtract, not a factor */
    float env_sus_level;
    float env_sus_dec; /* per-output-frame factor while sustaining (1 = hold) */
    /* routing of a sample voice: its left output to the dry left bus and the reverb's left input, and so on */
    float mix_dry_l, mix_dry_r, mix_wet_l, mix_wet_r;
};

static float destroyed_tail[TAIL_FRAMES * 2];

static struct {
    MixerMutex *lock;
    P4SndVoice voices[MAX_VOICES];
    float master;
    float user_gain; /* the player's volume (settings), applied to the device stream only */
    float category_gain[P4SND_CAT_COUNT]; /* per-category volume; exactly 1 leaves every sample as is */
    int meter;        /* P4PC_AUDIO_METER: log each category's level once a second */
    double meter_energy[P4SND_CAT_COUNT];
    uint64_t meter_frames;
    int interp_mode; /* P4SND_INTERP_*; -1 until P4PC_SPU_INTERP is read */
    int offline;
    int virtual_clock; /* tick-driven; live lockstep may also have a playback-only device */
    unsigned long long virtual_frac; /* samples owed to the flips so far, in units of 1/60000 sample */
    int opened;
#ifndef P4SND_HEADLESS
    SDL_AudioStream *stream;
    SDL_Mutex *stream_lock; /* held to use `stream` off the audio thread; never by the audio thread, whose stream lock comes first */
    SDL_Thread *pacer;
    _Atomic int pacer_run;
#endif
    uint64_t frames_rendered;
    void (*tick_hooks[MAX_HOOKS])(double seconds);
    float scratch[RENDER_CHUNK * 2];
    float wet[CHUNK_FRAMES * 2]; /* the reverb's input for the chunk being mixed */
    Tail tail; /* of the streams that are destroyed */
} g = { .tail = {.pcm = destroyed_tail}, .master = 1.0f, .user_gain = 1.0f, .category_gain = {1.0f, 1.0f, 1.0f, 1.0f}, .meter = -1, .interp_mode = -1 };

/* Diagnostics (P4PC_SOUND_LOG=1, P4PC_AUDIO_DUMP=file): a line for each voice event stamped with the frames rendered so far, and every rendered
 * frame as 16-bit stereo PCM appended to a raw file, so a run's audio can be compared with a console capture (docs/audio.md). Off by default; the
 * mix itself is never touched. */
static int diag_events_on(void)
{
    static int on = -1;

    if (on < 0) {
        const char *env = getenv("P4PC_SOUND_LOG");

        on = env != NULL && env[0] == '1';
    }
    return on;
}

#define SND_EVENT(...)                                                                 \
    do {                                                                               \
        if (diag_events_on()) {                                                        \
            fprintf(stderr, "[snd t=%llu] ", (unsigned long long)g.frames_rendered);   \
            fprintf(stderr, __VA_ARGS__);                                              \
            fputc('\n', stderr);                                                       \
        }                                                                              \
    } while (0)

/* P4PC_AUDIO_DUMP=file: a path ending in ".wav" gets a RIFF header (16-bit stereo, 48 kHz) that is kept valid after every write, so a run that is killed
 * leaves a playable file; any other name is raw PCM. P4PC_AUDIO_FLIPS=from-to writes only what is rendered while the game's flip counter (p4pc_flip_count) is in
 * [from, to): the audio of a stretch of a long scripted run, with no multi-gigabyte dump of the rest.
 *
 * P4PC_AUDIO_HASH=file: the SHA-256 of the same PCM (the bytes a WAV holds after its 44-byte header, the whole file of a raw dump) taken as the audio is rendered, with
 * no dump written: a route of 76,000 flips is 45 GB of WAV and 32 bytes of hash. `file` holds one line, rewritten every 4 MiB of audio and at exit:
 *     sha256=<64 hex> bytes=<PCM bytes> samples=<16-bit values> frames=<stereo frames> final=<1 when the process ended by exit(), 0 for a snapshot of a run that was killed>
 * It is the hash of `tail -c +45 dump.wav` (tools/p3/audio_cmp.py skips the same 44 bytes), over the same P4PC_AUDIO_FLIPS window; with a dump as well both are made.
 * P4PC_AUDIO_DUMP_MAX_MB=n: a WAV that passes n MiB is closed and removed when P4PC_AUDIO_HASH is on (the dump is kept only for a short route; the hash goes on),
 * else the dump just stops there (a note on stderr says which). */
static int dump_wav;
static uint32_t dump_bytes;
static unsigned long dump_from, dump_to = 0xffffffffUL;
static uint64_t dump_total, dump_max;
static char dump_path[512];
static int dump_dropped;
extern uint32_t p4pc_flip_count(void) __attribute__((weak));

enum { HASH_PUBLISH_BYTES = 4 << 20 };

static struct {
    int tried, on;
    P4ContentDigest sha;
    uint64_t bytes, published;
    char path[512];
} dh;

static void diag_hash_write(int final)
{
    P4ContentDigest copy = dh.sha;
    char hex[P4_CONTENT_DIGEST_HEX + 1];
    FILE *f;

    p4_content_digest_end(&copy, hex);
    f = p4_host_fopen(dh.path, "wb");
    if (f != NULL) {
        fprintf(f, "sha256=%s bytes=%llu samples=%llu frames=%llu final=%d\n", hex, (unsigned long long)dh.bytes, (unsigned long long)(dh.bytes / 2),
                (unsigned long long)(dh.bytes / 4), final);
        fclose(f);
    }
    dh.published = dh.bytes;
}

static void diag_hash_at_exit(void)
{
    if (dh.on) {
        diag_hash_write(1);
    }
}

/* Whether P4PC_AUDIO_HASH is set (and usable): the first call reads it, writes the empty-stream line and arranges the final one. */
static int diag_hash_on(void)
{
    if (!dh.tried) {
        const char *path = p4_host_getenv("P4PC_AUDIO_HASH");

        dh.tried = 1;
        if (path != NULL && path[0] != '\0') {
            if (p4_content_digest_begin == NULL || strlen(path) >= sizeof dh.path) {
                fprintf(stderr, "p4snd: P4PC_AUDIO_HASH ignored (%s)\n", p4_content_digest_begin == NULL ? "no SHA-256 in this build" : "path too long");
            } else {
                snprintf(dh.path, sizeof dh.path, "%s", path);
                p4_content_digest_begin(&dh.sha);
                dh.on = 1;
                diag_hash_write(0);
                atexit(diag_hash_at_exit);
            }
        }
    }
    return dh.on;
}

static void dump_wav_header(FILE *f, uint32_t data_bytes)
{
    unsigned char h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0, 0x80, 0xBB, 0, 0, 0, 0x70, 0x02, 0, 4, 0, 16, 0,
                           'd', 'a', 't', 'a', 0, 0, 0, 0};
    uint32_t riff = 36u + data_bytes;
    int k;

    for (k = 0; k < 4; k++) {
        h[4 + k] = (unsigned char)(riff >> (8 * k));
        h[40 + k] = (unsigned char)(data_bytes >> (8 * k));
    }
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, f);
    fseek(f, 0, SEEK_END);
}

static FILE *diag_dump_file(void)
{
    static int tried;
    static FILE *f;

    if (!tried) {
        const char *path = p4_host_getenv("P4PC_AUDIO_DUMP");
        const char *win = p4_host_getenv("P4PC_AUDIO_FLIPS");

        tried = 1;
        if (win != NULL && win[0] != '\0') {
            char *end = NULL;

            dump_from = strtoul(win, &end, 10);
            if (end != NULL && *end == '-') {
                dump_to = strtoul(end + 1, NULL, 10);
            }
        }
        if (path != NULL && path[0] != '\0') {
            const size_t n = strlen(path);
            const char *mb = p4_host_getenv("P4PC_AUDIO_DUMP_MAX_MB");

            dump_max = mb != NULL ? strtoull(mb, NULL, 10) << 20 : 0;
            snprintf(dump_path, sizeof dump_path, "%s", path);
            f = p4_host_fopen(path, "wb");
            if (f != NULL && n > 4 && strcmp(path + n - 4, ".wav") == 0) {
                dump_wav = 1;
                dump_wav_header(f, 0);
            }
        }
    }
    return dump_dropped ? NULL : f;
}

/* Whether the chunk being rendered is inside the P4PC_AUDIO_FLIPS window (always, without one). */
static int dump_in_window(void)
{
    uint32_t flip;

    if (dump_from == 0 && dump_to == 0xffffffffUL) {
        return 1;
    }
    if (p4pc_flip_count == NULL) {
        return 1;
    }
    flip = p4pc_flip_count();
    return flip >= dump_from && flip < dump_to;
}

static void ensure_lock(void)
{
    if (g.lock == NULL) {
        g.lock = mixer_mutex_create();
    }
}

/* ------------------------------------------------------------------ diagnostics (p4snd.h, p4diag): counted on the audio thread, read by the game thread */

enum { DIAG_EVENTS = 32 };

static struct {
    _Atomic uint64_t callbacks, late, slow, lock_waits, clipped, render_sum_ns;
    _Atomic uint64_t stream_gaps, stream_gap_frames;
    _Atomic uint64_t stream_gap_max_ns; /* reset by every poll */
    _Atomic uint64_t stream_low_us;     /* the least data a fed stream voice held when a chunk began, in microseconds of its own rate; UINT64_MAX = none; reset by every poll */
    _Atomic uint64_t render_max_ns, gap_max_ns, lock_max_ns; /* reset by every poll */
    _Atomic int peak_milli;                                  /* reset by every poll */
    uint64_t last_in_ns;                                     /* the audio thread's */
    uint64_t period_ns;                                      /* the device buffer as a time; set before the device starts calling */
    P4SndDiagEvent events[DIAG_EVENTS];
    _Atomic uint32_t events_written;
    uint32_t events_read;                                    /* the poller's */
} dg = {.stream_low_us = UINT64_MAX};

#if !defined(P4SND_HEADLESS) && defined(__vita__)
#define P4SND_REOPENS_OUTPUT 1
#endif

/* audio.latency (p4snd.h): read by p4snd_open. */
static int sLatencyMode = P4SND_LATENCY_NORMAL;

/* Android's own AAudio output (p4snd_aaudio.h; opened in p4snd_open): the stream, its ring and the thread that keeps the ring full. */
#if !defined(P4SND_HEADLESS) && defined(__ANDROID__)
#define P4SND_OWN_AAUDIO 1
#endif
#ifdef P4SND_OWN_AAUDIO
static P4SndAa sAa;
static SDL_Thread *sAaThread;
static SDL_Semaphore *sAaWake;
static float *sAaRing;
static _Atomic int sAaRun, sAaWantPaused, sAaOpen;
#endif

void p4snd_set_latency(const char *mode)
{
    static const char *const names[] = {"low", "normal", "safe"};

    sLatencyMode = P4SND_LATENCY_NORMAL;
    for (int m = 0; mode != NULL && m < 3; m++) {
        int i = 0;

        while (names[m][i] != '\0' && (mode[i] | 0x20) == names[m][i]) {
            i++;
        }
        if (names[m][i] == '\0' && mode[i] == '\0') {
            sLatencyMode = m;
        }
    }
}

static void diag_max(_Atomic uint64_t *slot, uint64_t value)
{
    if (value > atomic_load_explicit(slot, memory_order_relaxed)) {
        atomic_store_explicit(slot, value, memory_order_relaxed);
    }
}

static void diag_event(int kind, uint64_t t_ns, uint64_t a_ns, uint64_t b_ns)
{
    const uint32_t w = atomic_load_explicit(&dg.events_written, memory_order_relaxed);
    P4SndDiagEvent *e = &dg.events[w % DIAG_EVENTS];

    e->t_ns = t_ns;
    e->kind = kind;
    e->a_us = (uint32_t)(a_ns / 1000u);
    e->b_us = (uint32_t)(b_ns / 1000u);
    atomic_store_explicit(&dg.events_written, w + 1u, memory_order_release);
}

/* One render of the mixer: when it began and ended, and how many frames it produced (the timing every output path shares). */
static void diag_render(uint64_t t_in, uint64_t t_out, int frames)
{
    const uint64_t render = t_out - t_in;
    const uint64_t budget = (uint64_t)frames * 1000000000ull / P4SND_RATE;

    atomic_fetch_add_explicit(&dg.callbacks, 1u, memory_order_relaxed);
    atomic_fetch_add_explicit(&dg.render_sum_ns, render, memory_order_relaxed);
    diag_max(&dg.render_max_ns, render);
    if (budget != 0 && render >= budget * 8u / 10u) {
        atomic_fetch_add_explicit(&dg.slow, 1u, memory_order_relaxed);
        diag_event(P4SND_DIAG_SLOW, t_in, render, budget);
    }
}

/* One finished device callback of the SDL output: when it began and ended, and how many frames it produced. */
static void diag_callback(uint64_t t_in, uint64_t t_out, int frames)
{
    diag_render(t_in, t_out, frames);
    if (dg.last_in_ns != 0) {
        const uint64_t gap = t_in - dg.last_in_ns;

        /* a gap of seconds is the app in the background (the device is paused), not an underrun */
        if (gap < 2000000000ull) {
            diag_max(&dg.gap_max_ns, gap);
            if (dg.period_ns != 0 && gap > dg.period_ns * 7u / 4u) {
                atomic_fetch_add_explicit(&dg.late, 1u, memory_order_relaxed);
                diag_event(P4SND_DIAG_LATE, t_in, gap, dg.period_ns);
            }
        }
    }
    dg.last_in_ns = t_in;
}

/* A stream voice (a voice line, music, a movie's sound) that ran dry in the middle and has data again: the output had `frames` frames of silence in it, which is a click
 * or a drop-out in the sound, and the producer, not the device, was late. One that ran dry at its end never gets here. */
static void diag_stream_gap(uint32_t frames, int category)
{
    const uint64_t gap_ns = (uint64_t)frames * 1000000000ull / P4SND_RATE;

    atomic_fetch_add_explicit(&dg.stream_gaps, 1u, memory_order_relaxed);
    atomic_fetch_add_explicit(&dg.stream_gap_frames, frames, memory_order_relaxed);
    diag_max(&dg.stream_gap_max_ns, gap_ns);
    diag_event(P4SND_DIAG_STARVE, mixer_now_ns(), gap_ns, (uint64_t)category);
}

/* The mixer lock, timing only the waits: an uncontended lock costs one try. */
static void diag_lock(void)
{
    if (!mixer_trylock(g.lock)) {
        const uint64_t t0 = mixer_now_ns();
        uint64_t waited;

        mixer_lock(g.lock);
        waited = mixer_now_ns() - t0;
        if (waited >= 1000000ull) {
            atomic_fetch_add_explicit(&dg.lock_waits, 1u, memory_order_relaxed);
            diag_max(&dg.lock_max_ns, waited);
            diag_event(P4SND_DIAG_LOCK, t0, waited, 0);
        }
    }
}

void p4snd_diag_poll(P4SndDiag *out)
{
    uint32_t r = dg.events_read;
    const uint32_t w = atomic_load_explicit(&dg.events_written, memory_order_acquire);

    memset(out, 0, sizeof *out);
#ifdef P4SND_HEADLESS
    out->device = 0;
#else
    SDL_LockMutex(g.stream_lock);
    out->device = g.stream != NULL && !g.virtual_clock;
    SDL_UnlockMutex(g.stream_lock);
#endif
    out->period_us = (uint32_t)(dg.period_ns / 1000u);
    out->callbacks = atomic_load_explicit(&dg.callbacks, memory_order_relaxed);
    out->late = atomic_load_explicit(&dg.late, memory_order_relaxed);
#ifdef P4SND_OWN_AAUDIO
    if (atomic_load_explicit(&sAaOpen, memory_order_acquire)) {
        const uint64_t rate = (uint64_t)sAa.rate;

        out->device = 1;
        out->aaudio = 1;
        out->device_callbacks = atomic_load_explicit(&sAa.callbacks, memory_order_relaxed);
        out->xruns = atomic_load_explicit(&sAa.xruns, memory_order_relaxed);
        out->starved = atomic_load_explicit(&sAa.starved, memory_order_relaxed);
        out->grown = atomic_load_explicit(&sAa.grown, memory_order_relaxed);
        out->late = out->xruns + out->starved; /* the device underran, or the ring had too little for a callback: real underruns, not a callback pattern */
        out->period_us = (uint32_t)((uint64_t)atomic_load_explicit(&sAa.buffer_now, memory_order_relaxed) * 1000000u / rate);
        out->burst_us = (uint32_t)((uint64_t)atomic_load_explicit(&sAa.burst_now, memory_order_relaxed) * 1000000u / rate);
        out->request_us = (uint32_t)((uint64_t)atomic_load_explicit(&sAa.frames_max_now, memory_order_relaxed) * 1000000u / rate);
        out->group_us = (uint32_t)((uint64_t)atomic_load_explicit(&sAa.group_now, memory_order_relaxed) * 1000000u / rate);
        out->fill_us = (uint32_t)((uint64_t)atomic_load_explicit(&sAa.fill, memory_order_relaxed) * 1000000u / rate);
        out->gap_max_ns = atomic_exchange_explicit(&sAa.group_max_ns, 0, memory_order_relaxed);
    }
#endif
    out->slow = atomic_load_explicit(&dg.slow, memory_order_relaxed);
    out->lock_waits = atomic_load_explicit(&dg.lock_waits, memory_order_relaxed);
    out->clipped_samples = atomic_load_explicit(&dg.clipped, memory_order_relaxed);
    out->render_sum_ns = atomic_load_explicit(&dg.render_sum_ns, memory_order_relaxed);
    out->stream_gaps = atomic_load_explicit(&dg.stream_gaps, memory_order_relaxed);
    out->stream_gap_frames = atomic_load_explicit(&dg.stream_gap_frames, memory_order_relaxed);
    out->stream_gap_max_ns = atomic_exchange_explicit(&dg.stream_gap_max_ns, 0, memory_order_relaxed);
    out->stream_low_us = atomic_exchange_explicit(&dg.stream_low_us, UINT64_MAX, memory_order_relaxed);
    out->render_max_ns = atomic_exchange_explicit(&dg.render_max_ns, 0, memory_order_relaxed);
    {
        const uint64_t gap = atomic_exchange_explicit(&dg.gap_max_ns, 0, memory_order_relaxed);

        if (!out->aaudio) {
            out->gap_max_ns = gap;
        }
    }
    out->lock_max_ns = atomic_exchange_explicit(&dg.lock_max_ns, 0, memory_order_relaxed);
    out->peak = (float)atomic_exchange_explicit(&dg.peak_milli, 0, memory_order_relaxed) / 1000.0f;
    if (w - r > DIAG_EVENTS) {
        r = w - DIAG_EVENTS; /* the ones overwritten are gone; the counters above still hold them */
    }
    while (r != w && out->nevents < sizeof out->events / sizeof out->events[0]) {
        out->events[out->nevents++] = dg.events[r % DIAG_EVENTS];
        r++;
    }
    dg.events_read = r;
}

static void log_audio(const char *what)
{
    fprintf(stderr, "p4snd: %s\n", what);
}

/* ------------------------------------------------------------------ gains */

/* p4snd_cri_gains (volume in 1/10 dB and pan to the two gains of a voice) is in p4snd_detmath.c: no host pow, and rounded to nearest on every host. */

/* ------------------------------------------------------------------ voices */

static P4SndVoice *voice_alloc(int kind)
{
    int i;
    P4SndVoice *v = NULL;
    uint64_t trace_start = p4pc_prof_span_begin();

    ensure_lock();
    mixer_lock(g.lock);
    for (i = 0; i < MAX_VOICES; i++) {
        if (g.voices[i].kind == KIND_FREE) {
            v = &g.voices[i];
            memset(v, 0, sizeof(*v));
            v->kind = kind;
            v->category = kind == KIND_SAMPLE ? P4SND_CAT_EFFECTS : P4SND_CAT_MUSIC;
            v->rate = P4SND_RATE;
            v->mix_dry_l = v->mix_dry_r = 1.0f;
            break;
        }
    }
    mixer_unlock(g.lock);
    p4pc_prof_span_end(trace_start, "audio.voice.allocate", kind, (uintptr_t)v, 0, NULL);
    return v;
}

P4SndVoice *p4snd_stream_create(int nch, uint32_t ring_frames)
{
    P4SndVoice *v;
    int ch;

    if (nch < 1 || nch > P4SND_MAX_CH || ring_frames < 2) {
        return NULL;
    }
    p4snd_open();
    v = voice_alloc(KIND_STREAM);
    if (v == NULL) {
        log_audio("no free voice for a stream");
        return NULL;
    }
    mixer_lock(g.lock);
    v->nch = nch;
    v->cap = ring_frames;
    v->fed = 0;
    v->dry = 0;
    for (ch = 0; ch < nch; ch++) {
        v->ring[ch] = (int16_t *)calloc(ring_frames, sizeof(int16_t));
        if (v->ring[ch] == NULL) {
            while (ch-- > 0) {
                free(v->ring[ch]);
            }
            v->kind = KIND_FREE;
            mixer_unlock(g.lock);
            return NULL;
        }
    }
    mixer_unlock(g.lock);
    return v;
}

P4SndVoice *p4snd_sample_create(void)
{
    P4SndVoice *v;

    p4snd_open();
    v = voice_alloc(KIND_SAMPLE);
    if (v != NULL) {
        mixer_lock(g.lock);
        v->nch = 1;
        v->done = 1;
        mixer_unlock(g.lock);
    }
    return v;
}

P4SndVoice *p4snd_source_create(P4SndSourceRender render, void *context)
{
    if (!render) return NULL;
    p4snd_open();
    P4SndVoice *v = voice_alloc(KIND_SOURCE);
    if (v) {
        mixer_lock(g.lock);
        v->source_render = render;
        v->source_context = context;
        mixer_unlock(g.lock);
    }
    return v;
}

void p4snd_voice_destroy(P4SndVoice *v)
{
    int ch;

    if (v == NULL) {
        return;
    }
    uint64_t trace_start = p4pc_prof_span_begin();
    mixer_lock(g.lock);
    for (ch = 0; ch < P4SND_MAX_CH; ch++) {
        free(v->ring[ch]);
        v->ring[ch] = NULL;
    }
    free(v->tail.pcm);
    v->tail = (Tail){0};
    v->playing = 0;
    if (v->kind == KIND_STREAM) {
        SND_EVENT("stream_destroy v=%d", (int)(v - g.voices));
    }
    v->kind = KIND_FREE;
    mixer_unlock(g.lock);
    p4pc_prof_span_end(trace_start, "audio.voice.destroy", 0, 0, (uintptr_t)v, NULL);
}

/* The SPU2 pitch register for a source rate: 0x1000 is one source frame per 48 kHz output frame, rounded to the nearest
 * register value and limited to the hardware's 0x3FFF (the counter ignores anything above). */
static uint32_t pitch_register(double hz)
{
    double p = floor(hz * 4096.0 / (double)P4SND_RATE + 0.5);

    return p <= 0.0 ? 0u : p >= 16383.0 ? 0x3FFFu : (uint32_t)p;
}

void p4snd_set_sample_interp(int mode)
{
    mixer_lock(g.lock != NULL ? g.lock : (ensure_lock(), g.lock));
    g.interp_mode = mode == P4SND_INTERP_LINEAR ? P4SND_INTERP_LINEAR : P4SND_INTERP_GAUSS;
    mixer_unlock(g.lock);
}

void p4snd_voice_set_rate(P4SndVoice *v, double hz)
{
    if (v != NULL && hz >= 0.0) {
        uint64_t trace_start = p4pc_prof_span_begin();
        mixer_lock(g.lock);
        v->rate = hz;
        v->step12 = pitch_register(hz);
        mixer_unlock(g.lock);
        p4pc_prof_span_end(trace_start, "audio.voice.rate", 0, 0, (uintptr_t)v, NULL);
    }
}

void p4snd_voice_set_gain(P4SndVoice *v, int ch, float left, float right)
{
    if (v != NULL && ch >= 0 && ch < P4SND_MAX_CH) {
        uint64_t trace_start = p4pc_prof_span_begin();
        mixer_lock(g.lock);
        v->target_l[ch] = left;
        v->target_r[ch] = right;
        mixer_unlock(g.lock);
        p4pc_prof_span_end(trace_start, "audio.voice.gain", ch, 0, (uintptr_t)v, NULL);
    }
}

void p4snd_stream_set_gain_after(P4SndVoice *v, int ch, float left, float right, uint32_t output_frames)
{
    if (v == NULL || ch < 0 || ch >= P4SND_MAX_CH) {
        return;
    }
    mixer_lock(g.lock);
    if (!v->playing) {
        v->target_l[ch] = left;
        v->target_r[ch] = right;
    } else {
        LaterGain *last = v->later_count > 0 ? &v->later[v->later_count - 1] : NULL;

        if (last == NULL || (last->due + SAME_BLOCK < output_frames && v->later_count < LATER_GAINS)) {
            LaterGain *next = &v->later[v->later_count++];

            memcpy(next->l, last != NULL ? last->l : v->target_l, sizeof next->l);
            memcpy(next->r, last != NULL ? last->r : v->target_r, sizeof next->r);
            next->due = output_frames;
            last = next;
        }
        last->l[ch] = left;
        last->r[ch] = right;
    }
    mixer_unlock(g.lock);
}

/* The SPU2 has a voice's volume before its key on, so the first sample is at that volume. The ramp of the mix (240 frames) is for a voice that already
 * sounds: over the start of one it takes the attack away. */
static void gain_at_start(P4SndVoice *v)
{
    memcpy(v->cur_l, v->target_l, sizeof v->cur_l);
    memcpy(v->cur_r, v->target_r, sizeof v->cur_r);
}

void p4snd_voice_play(P4SndVoice *v, int on)
{
    if (v != NULL) {
        uint64_t trace_start = p4pc_prof_span_begin();
        mixer_lock(g.lock);
        if (on && !v->playing) {
            gain_at_start(v);
        }
        v->playing = on != 0;
        if (v->kind == KIND_STREAM) {
            SND_EVENT("stream_play v=%d on=%d rate=%.1f category=%d", (int)(v - g.voices), on, v->rate, v->category);
        }
        mixer_unlock(g.lock);
        p4pc_prof_span_end(trace_start, "audio.voice.play", on, 0, (uintptr_t)v, NULL);
    }
}

uint64_t p4snd_voices_play(P4SndVoice *const *voices, uint32_t count, int on)
{
    if (!voices) count = 0;
    ensure_lock();
    mixer_lock(g.lock);
    for (uint32_t i = 0; i < count; ++i)
        if (voices[i]) voices[i]->playing = on != 0;
    uint64_t origin = g.frames_rendered;
    mixer_unlock(g.lock);
    return origin;
}

int p4snd_voice_playing(const P4SndVoice *v)
{
    return v != NULL && v->playing;
}

/* ------------------------------------------------------------------ stream ring */

uint32_t p4snd_stream_data(const P4SndVoice *v)
{
    uint32_t wr = atomic_load_explicit((_Atomic uint32_t *)&v->wr, memory_order_acquire);
    uint32_t rd = atomic_load_explicit((_Atomic uint32_t *)&v->rd, memory_order_acquire);

    return wr - rd;
}

uint32_t p4snd_stream_room(const P4SndVoice *v)
{
    return v->cap - p4snd_stream_data(v);
}

void p4snd_stream_set_delay(P4SndVoice *v, uint32_t output_frames)
{
    if (!v) return;
    mixer_lock(g.lock);
    atomic_store_explicit(&v->delay, output_frames, memory_order_relaxed);
    mixer_unlock(g.lock);
}

void p4snd_stream_log_volume(const P4SndVoice *v, int volume)
{
    if (v != NULL) {
        SND_EVENT("stream_volume v=%d volume=%d", (int)(v - g.voices), volume);
    }
}

uint32_t p4snd_stream_delay(const P4SndVoice *v)
{
    return atomic_load_explicit((const _Atomic uint32_t *)&v->delay, memory_order_relaxed);
}

void p4snd_stream_write(P4SndVoice *v, int ch, uint32_t ahead, const int16_t *src, uint32_t n)
{
    uint32_t pos = atomic_load_explicit(&v->wr, memory_order_relaxed) + ahead;
    uint32_t wi = pos % v->cap; /* (pos + i) % cap by a conditional wrap, and a restart at 0 where pos + i wraps at 2^32 */
    uint32_t i;

    if (ch < 0 || ch >= v->nch) {
        return;
    }
    for (i = 0; i < n; i++) {
        v->ring[ch][wi] = src[i];
        wi = pos + i + 1 == 0 || ++wi == v->cap ? 0 : wi;
    }
}

void p4snd_stream_commit(P4SndVoice *v, uint32_t n)
{
    atomic_fetch_add_explicit(&v->wr, n, memory_order_release);
}

void p4snd_stream_flush(P4SndVoice *v)
{
    uint64_t trace_start = p4pc_prof_span_begin();
    mixer_lock(g.lock);
    atomic_store(&v->rd, atomic_load(&v->wr));
    v->rd_local = atomic_load(&v->wr);
    v->frac = 0.0;
    v->fed = 0; /* a flush is the game dropping what was queued: what follows starts a new run */
    v->dry = 0;
    mixer_unlock(g.lock);
    p4pc_prof_span_end(trace_start, "audio.stream.flush", 0, 0, (uintptr_t)v, NULL);
}

uint32_t p4snd_stream_discard(P4SndVoice *v, uint32_t n)
{
    uint32_t avail;

    mixer_lock(g.lock);
    avail = atomic_load(&v->wr) - v->rd_local;
    if (n > avail) {
        n = avail;
    }
    v->rd_local += n;
    atomic_store(&v->rd, v->rd_local);
    mixer_unlock(g.lock);
    return n;
}

/* ------------------------------------------------------------------ sample voices */

static float env_step(float seconds)
{
    /* per-output-frame linear step to cross 0..1 in `seconds` */
    if (seconds <= 0.0005f) {
        return 1.0f;
    }
    return 1.0f / (seconds * (float)P4SND_RATE);
}

static float env_decay(float seconds)
{
    /* exponential: reaches ~-60 dB (0.001) after `seconds` */
    if (seconds <= 0.0005f) {
        return 0.0f;
    }
    /* not the host's powf (its last bit differs between libms, and 48,000 multiplications make a percent of it): p4snd_detmath.c */
    return p4snd_decay_factor(seconds, (double)P4SND_RATE);
}

void p4snd_sample_start(P4SndVoice *v, P4SndSample *s, double rate_hz, const P4SndEnv *env)
{
    if (v == NULL || s == NULL || s->pcm == NULL || s->frames == 0) {
        return;
    }
    mixer_lock(g.lock);
    v->smp = s;
    v->spos = 0;
    v->frac = 0.0;
    v->rate = rate_hz > 0.0 ? rate_hz : P4SND_RATE;
    if (g.interp_mode < 0) {
        const char *mode = getenv("P4PC_SPU_INTERP");

        g.interp_mode = mode != NULL && strcmp(mode, "linear") == 0 ? P4SND_INTERP_LINEAR : P4SND_INTERP_GAUSS;
    }
    v->interp = g.interp_mode;
    v->sp12 = 0;
    v->step12 = pitch_register(v->rate);
    v->done = 0;
    gain_at_start(v);
    v->env_state = ENV_ATTACK;
    v->env_level = 0.0f;
    v->env_atk = env_step(env ? env->attack : 0.0f);
    v->env_dec = env_decay(env ? env->decay : 0.0f);
    v->env_sus_level = env ? env->sustain : 1.0f;
    v->env_sus_dec = env && env->sustain_decay > 0.0005f ? env_decay(env->sustain_decay) : 1.0f;
    v->env_rel_linear = env != NULL && env->release_linear;
    v->env_rel = v->env_rel_linear ? env_step(env->release) : env_decay(env ? env->release : 0.0f);
    v->playing = 1;
    SND_EVENT("sample_start v=%d rate=%.2f frames=%u loop=%d/%u atk=%.4f dec=%.4f sus=%.3f susdec=%.2f rel=%.4f", (int)(v - g.voices), v->rate,
              (unsigned)s->frames, s->has_loop, (unsigned)s->loop_start, env ? env->attack : 0.0, env ? env->decay : 0.0, env ? env->sustain : 1.0,
              env ? env->sustain_decay : 0.0, env ? env->release : 0.0);
    mixer_unlock(g.lock);
}

void p4snd_sample_release(P4SndVoice *v)
{
    if (v == NULL) {
        return;
    }
    mixer_lock(g.lock);
    if (v->env_state != ENV_OFF) {
        SND_EVENT("sample_release v=%d level=%.3f state=%d pos=%u", (int)(v - g.voices), v->env_level, v->env_state, (unsigned)v->spos);
        v->env_state = ENV_RELEASE;
    }
    mixer_unlock(g.lock);
}

int p4snd_sample_done(const P4SndVoice *v)
{
    return v == NULL || v->done;
}

/* ------------------------------------------------------------------ mixing */

static void mix_stream(P4SndVoice *v, float *out, int frames)
{
    const float volume = g.category_gain[v->category];
    uint32_t wr = atomic_load_explicit(&v->wr, memory_order_acquire);
    uint32_t rd = v->rd_local;
    double frac = v->frac;
    const double step = v->rate / (double)P4SND_RATE;
    float l[P4SND_MAX_CH], r[P4SND_MAX_CH];
    float dl[P4SND_MAX_CH], dr[P4SND_MAX_CH];
    const uint32_t cap = v->cap;
    /* rd % cap and (rd + 1) % cap, kept by conditional wraps instead of two divisions per sample and channel. rd wraps at 2^32, where the modulo restarts at 0
     * too (cap need not divide 2^32): the same values as the divisions, also across that wrap. */
    uint32_t ri = rd % cap;
    uint32_t rn = rd + 1 == 0 || ri + 1 == cap ? 0 : ri + 1;
    int ch;
    int i;

    if (v->fed && v->rate > 0.0) {
        /* diagnostics only: how close this stream came to running dry (the producer's margin over the device's requests) */
        const uint64_t us = (uint64_t)((double)(wr - rd) * 1e6 / v->rate);

        if (us < atomic_load_explicit(&dg.stream_low_us, memory_order_relaxed)) {
            atomic_store_explicit(&dg.stream_low_us, us, memory_order_relaxed);
        }
    }
    for (ch = 0; ch < v->nch; ch++) {
        l[ch] = v->cur_l[ch];
        r[ch] = v->cur_r[ch];
        dl[ch] = (v->target_l[ch] - l[ch]) / (float)frames;
        dr[ch] = (v->target_r[ch] - r[ch]) / (float)frames;
    }
    for (i = 0; i < frames; i++) {
        uint32_t avail = wr - rd;
        float fl = 0.0f;
        float fr = 0.0f;

        if (avail >= 1) {
            if (v->dry != 0) {
                diag_stream_gap(v->dry, v->category);
                v->dry = 0;
            }
            v->fed = 1;
            for (ch = 0; ch < v->nch; ch++) {
                float a = (float)v->ring[ch][ri];
                float b = avail >= 2 ? (float)v->ring[ch][rn] : a;
                float s = (a + (b - a) * (float)frac) * (1.0f / 32768.0f);

                fl += s * l[ch];
                fr += s * r[ch];
            }
            frac += step;
            while (frac >= 1.0) {
                frac -= 1.0;
                rd++;
                ri = rn;
                rn = rd + 1 == 0 || ri + 1 == cap ? 0 : ri + 1;
            }
        } else if (v->fed) {
            v->dry++; /* empty again after being fed: counted as a gap if data comes back */
        }
        out[i * 2] += fl * volume;
        out[i * 2 + 1] += fr * volume;
        for (ch = 0; ch < v->nch; ch++) {
            l[ch] += dl[ch];
            r[ch] += dr[ch];
        }
    }
    for (ch = 0; ch < v->nch; ch++) {
        v->cur_l[ch] = v->target_l[ch];
        v->cur_r[ch] = v->target_r[ch];
    }
    /* a consumed position past the writer (a fractional step at the very end) stays at wr */
    if ((int32_t)(rd - wr) > 0) {
        rd = wr;
        frac = 0.0;
    }
    v->rd_local = rd;
    v->frac = frac;
    atomic_store_explicit(&v->rd, rd, memory_order_release);
}

/* The source frame after i: the next one, the loop start past the end of a looping sample, else the last frame again. */
static inline uint32_t sample_next(const P4SndSample *s, uint32_t i)
{
    i++;
    if (i >= s->frames) {
        return s->has_loop ? s->loop_start : s->frames - 1u;
    }
    return i;
}

/* The SPU2's 4-point Gaussian: the four consecutive source frames s0 (oldest) .. s3 (newest) weighted by the table row
 * the pitch counter's bits 4..11 select, each product shifted down 15 with an arithmetic shift and the sum limited to
 * 16 bits. The four frames are the ones the voice's decode buffer holds when the counter's whole part is spos: spos ..
 * spos+3 (across a loop point the loop's frames follow the last one). At counter 0 the weight sits on s1, so the
 * output runs one source frame ahead of the linear path, as the SPU2's does. */
static inline int gauss_interp(uint32_t sp12, int s0, int s1, int s2, int s3)
{
    const uint32_t i = (sp12 >> 4) & 0xFFu;
    int out = (p4spu_gauss[0xFFu - i] * s0) >> 15;

    out += (p4spu_gauss[0x1FFu - i] * s1) >> 15;
    out += (p4spu_gauss[0x100u + i] * s2) >> 15;
    out += (p4spu_gauss[i] * s3) >> 15;
    return out > 32767 ? 32767 : out < -32768 ? -32768 : out;
}

/* Advance the gauss-path counter by the pitch register; each whole frame consumed moves spos on and loops or ends the
 * voice as the linear path does. Returns 0 when the voice ended. */
static inline int gauss_advance(P4SndVoice *v, const P4SndSample *s)
{
    uint32_t n;

    v->sp12 += v->step12;
    n = v->sp12 >> 12;
    v->sp12 &= 0xFFFu;
    while (n--) {
        v->spos++;
        if (v->spos >= s->frames) {
            if (s->has_loop) {
                v->spos = s->loop_start;
            } else {
                v->done = 1;
                SND_EVENT("sample_done v=%d state=%d pos=%u level=%.4f", (int)(v - g.voices), v->env_state, (unsigned)v->spos, v->env_level);
                v->playing = 0;
                v->env_state = ENV_OFF;
                return 0;
            }
        }
    }
    return 1;
}

/* Decodes a VAG-backed sample far enough for the voice to mix `frames` output frames: the source frames the chunk can
 * advance over, plus the three the interpolation reads ahead. A chunk that can reach the end, where a loop goes back
 * or the reads clamp to the last frame, decodes the rest of the sample. */
static void sample_decode_ahead(const P4SndVoice *v, P4SndSample *s, int frames)
{
    uint64_t advance;
    uint64_t need;

    if (s->vag.src == NULL || s->vag.frames >= s->frames) {
        return;
    }
    if (v->interp == P4SND_INTERP_GAUSS) {
        advance = ((uint64_t)v->sp12 + (uint64_t)v->step12 * (uint64_t)frames) >> 12;
    } else {
        advance = (uint64_t)(v->frac + v->rate / (double)P4SND_RATE * (double)frames) + 1u;
    }
    need = (uint64_t)v->spos + advance + 4u;
    p4vag_decode_to(&s->vag, s->pcm, need >= s->frames ? s->frames : (uint32_t)need);
}

static void mix_sample(P4SndVoice *v, float *out, int frames)
{
    P4SndSample *s = v->smp;
    const double step = v->rate / (double)P4SND_RATE;
    const float volume = g.category_gain[v->category];
    float l = v->cur_l[0];
    float r = v->cur_r[0];
    const float dl = (v->target_l[0] - l) / (float)frames;
    const float dr = (v->target_r[0] - r) / (float)frames;
    int i;

    sample_decode_ahead(v, s, frames);
    for (i = 0; i < frames; i++) {
        float a;
        float b;
        float smp;
        uint32_t next;

        if (v->done) {
            break;
        }
        switch (v->env_state) {
        case ENV_ATTACK:
            v->env_level += v->env_atk;
            if (v->env_level >= 1.0f) {
                v->env_level = 1.0f;
                v->env_state = ENV_DECAY;
            }
            break;
        case ENV_DECAY:
            v->env_level *= v->env_dec;
            if (v->env_level <= v->env_sus_level) {
                v->env_level = v->env_sus_level;
                v->env_state = ENV_SUSTAIN;
            }
            break;
        case ENV_RELEASE:
            if (v->env_rel_linear) {
                v->env_level -= v->env_rel;
            } else {
                v->env_level *= v->env_rel;
            }
            if (v->env_level < 0.0005f) {
                v->done = 1;
                SND_EVENT("sample_done v=%d state=%d pos=%u level=%.4f", (int)(v - g.voices), v->env_state, (unsigned)v->spos, v->env_level);
                v->playing = 0;
                v->env_state = ENV_OFF;
            }
            break;
        case ENV_SUSTAIN:
            if (v->env_sus_dec < 1.0f) {
                v->env_level *= v->env_sus_dec;
                if (v->env_level < 0.0005f) {
                    v->done = 1;
                SND_EVENT("sample_done v=%d state=%d pos=%u level=%.4f", (int)(v - g.voices), v->env_state, (unsigned)v->spos, v->env_level);
                    v->playing = 0;
                    v->env_state = ENV_OFF;
                }
            }
            break;
        default:
            break;
        }
        if (v->done) {
            break;
        }
        if (v->interp == P4SND_INTERP_GAUSS) {
            const int16_t *p = s->pcm + v->spos;
            int s1;
            int s2;
            int s3;

            if (v->spos + 3u < s->frames) {
                s1 = p[1];
                s2 = p[2];
                s3 = p[3];
            } else {
                next = sample_next(s, v->spos);
                s1 = s->pcm[next];
                next = sample_next(s, next);
                s2 = s->pcm[next];
                s3 = s->pcm[sample_next(s, next)];
            }
            smp = (float)gauss_interp(v->sp12, p[0], s1, s2, s3) * (1.0f / 32768.0f) * v->env_level * volume;
        } else {
            next = v->spos + 1;
            if (next >= s->frames) {
                next = s->has_loop ? s->loop_start : v->spos;
            }
            a = (float)s->pcm[v->spos];
            b = (float)s->pcm[next];
            smp = (a + (b - a) * (float)v->frac) * (1.0f / 32768.0f) * v->env_level * volume;
        }
        out[i * 2] += smp * l * v->mix_dry_l;
        out[i * 2 + 1] += smp * r * v->mix_dry_r;
        g.wet[i * 2] += smp * l * v->mix_wet_l;
        g.wet[i * 2 + 1] += smp * r * v->mix_wet_r;
        l += dl;
        r += dr;
        if (v->interp == P4SND_INTERP_GAUSS) {
            if (!gauss_advance(v, s)) {
                break;
            }
            continue;
        }
        v->frac += step;
        while (v->frac >= 1.0) {
            v->frac -= 1.0;
            v->spos++;
            if (v->spos >= s->frames) {
                if (s->has_loop) {
                    v->spos = s->loop_start;
                } else {
                    v->done = 1;
                SND_EVENT("sample_done v=%d state=%d pos=%u level=%.4f", (int)(v - g.voices), v->env_state, (unsigned)v->spos, v->env_level);
                    v->playing = 0;
                    v->env_state = ENV_OFF;
                    break;
                }
            }
        }
    }
    v->cur_l[0] = v->target_l[0];
    v->cur_r[0] = v->target_r[0];
}

/* A step, not a ramp: the driver reads a volume once for each block (CRI_ADXI.IRX 0x3190). */
static void next_later_gain(P4SndVoice *v)
{
    memcpy(v->target_l, v->later[0].l, sizeof v->target_l);
    memcpy(v->target_r, v->later[0].r, sizeof v->target_r);
    gain_at_start(v);
    v->later_count--;
    memmove(&v->later[0], &v->later[1], (size_t)v->later_count * sizeof v->later[0]);
}

/* A stream with what is still to come: its start, and its changes of volume. */
static void mix_stream_in_time(P4SndVoice *v, float *out, int frames)
{
    while (frames > 0) {
        uint32_t delay = atomic_load_explicit(&v->delay, memory_order_relaxed);
        uint32_t n = (uint32_t)frames;
        int i;

        while (v->later_count > 0 && v->later[0].due == 0) {
            next_later_gain(v);
        }
        if (v->later_count > 0 && v->later[0].due < n) {
            n = v->later[0].due;
        }
        if (delay > 0) {
            n = delay < n ? delay : n;
            atomic_store_explicit(&v->delay, delay - n, memory_order_relaxed);
        } else {
            mix_stream(v, out, (int)n);
        }
        for (i = 0; i < v->later_count; i++) {
            v->later[i].due -= n;
        }
        out += n * 2;
        frames -= (int)n;
    }
}

static void mix_voice(P4SndVoice *v, float *out, int frames)
{
    if (v->kind == KIND_SOURCE) {
        v->source_render(v->source_context, out, (uint32_t)frames, g.category_gain[v->category]);
        return;
    }
    if (v->kind == KIND_STREAM) {
        mix_stream_in_time(v, out, frames);
    } else {
        mix_sample(v, out, frames);
    }
}

static void tail_add(Tail *tail, uint32_t frame, float left, float right)
{
    float *pcm = &tail->pcm[(tail->at + frame) % TAIL_FRAMES * 2];

    pcm[0] += left;
    pcm[1] += right;
    if (tail->left <= frame) {
        tail->left = frame + 1;
    }
}

static void mix_tail(Tail *tail, float *out, int frames)
{
    for (int i = 0; i < frames && tail->left > 0; i++) {
        float *pcm = &tail->pcm[tail->at * 2];

        out[i * 2] += pcm[0];
        out[i * 2 + 1] += pcm[1];
        pcm[0] = pcm[1] = 0.0f;
        tail->at = (tail->at + 1) % TAIL_FRAMES;
        tail->left--;
    }
}

void p4snd_stream_stop_after(P4SndVoice *v, uint32_t output_frames)
{
    uint32_t done = 0;

    if (v == NULL) {
        return;
    }
    mixer_lock(g.lock);
    if (v->tail.pcm == NULL) {
        v->tail.pcm = calloc(TAIL_FRAMES * 2, sizeof *v->tail.pcm);
    }
    if (v->tail.pcm == NULL) {
        output_frames = 0;
    }
    if (output_frames > TAIL_FRAMES) {
        output_frames = TAIL_FRAMES;
    }
    while (v->playing && done < output_frames) {
        float part[CHUNK_FRAMES * 2] = {0};
        const uint32_t n = output_frames - done < CHUNK_FRAMES ? output_frames - done : CHUNK_FRAMES;

        mix_stream_in_time(v, part, (int)n);
        for (uint32_t i = 0; i < n; i++) {
            tail_add(&v->tail, done + i, part[i * 2], part[i * 2 + 1]);
        }
        done += n;
    }
    while (v->later_count > 0) {
        next_later_gain(v);
    }
    v->playing = 0;
    mixer_unlock(g.lock);
    p4snd_voice_play(v, 0);
}

void p4snd_stream_destroy_after(P4SndVoice *v, uint32_t output_frames)
{
    if (v == NULL) {
        return;
    }
    mixer_lock(g.lock);
    for (uint32_t i = 0; i < output_frames && i < v->tail.left; i++) {
        const float *pcm = &v->tail.pcm[(v->tail.at + i) % TAIL_FRAMES * 2];

        tail_add(&g.tail, i, pcm[0], pcm[1]);
    }
    v->tail.left = 0;
    mixer_unlock(g.lock);
    p4snd_voice_destroy(v);
}

/* P4PC_AUDIO_METER=1 (tests): each voice mixes into a scratch chunk first so its
 * category's energy can be summed; once a second of output the RMS level of each
 * category is logged. Off, voices mix straight into the output as always. */
static void mix_metered(P4SndVoice *v, float *out, int frames)
{
    float part[CHUNK_FRAMES * 2];
    int i;

    memset(part, 0, (size_t)frames * 2 * sizeof(float));
    mix_voice(v, part, frames);
    for (i = 0; i < frames * 2; i++) {
        out[i] += part[i];
        g.meter_energy[v->category] += (double)part[i] * (double)part[i];
    }
}

static void meter_report(int frames)
{
    static const char *const names[P4SND_CAT_COUNT] = {"music", "effects", "voice", "movie"};
    int c;

    g.meter_frames += (uint64_t)frames;
    if (g.meter_frames < P4SND_RATE) {
        return;
    }
    fprintf(stderr, "p4snd: meter");
    for (c = 0; c < P4SND_CAT_COUNT; c++) {
        fprintf(stderr, " %s=%.4f", names[c], sqrt(g.meter_energy[c] / (double)(g.meter_frames * 2)));
        g.meter_energy[c] = 0.0;
    }
    fprintf(stderr, "\n");
    g.meter_frames = 0;
}

/* Mixes one chunk of at most CHUNK_FRAMES frames. */
static void mix_chunk(float *out, int frames)
{
    int i;

    uint64_t trace_start = p4pc_prof_span_begin();
    uint64_t trace_locked;
    diag_lock();
    trace_locked = p4pc_prof_span_stop(trace_start);
    memset(g.wet, 0, (size_t)frames * 2 * sizeof(float));
    if (g.meter < 0) {
        const char *meter = getenv("P4PC_AUDIO_METER");
        g.meter = meter != NULL && meter[0] == '1';
    }
    for (i = 0; i < MAX_VOICES; i++) {
        P4SndVoice *v = &g.voices[i];

        mix_tail(&v->tail, out, frames);
        if (v->kind == KIND_FREE || !v->playing) {
            continue;
        }
        if (g.meter) {
            mix_metered(v, out, frames);
        } else {
            mix_voice(v, out, frames);
        }
    }
    mix_tail(&g.tail, out, frames);
    if (g.meter) {
        meter_report(frames);
    }
#ifndef P4SND_HEADLESS
    if (!g.virtual_clock || g.stream != NULL || diag_dump_file() != NULL || diag_hash_on())
#endif
    {
        p4rev_process(g.wet, out, frames); /* only skip effects when virtual samples are discarded */
    }
    g.frames_rendered += (uint64_t)frames;
    mixer_unlock(g.lock);
    uint64_t trace_end = p4pc_prof_span_stop(trace_start);
    p4pc_prof_span_record(trace_start, trace_locked, "audio.mix.lock", frames, 0, 0, NULL);
    p4pc_prof_span_record(trace_start, trace_end, "audio.mix.chunk", frames, 0, 0, NULL);
}

void p4snd_add_tick_hook(void (*hook)(double seconds))
{
    int i;

    ensure_lock();
    mixer_lock(g.lock);
    for (i = 0; i < MAX_HOOKS; i++) {
        if (g.tick_hooks[i] == hook) {
            break;
        }
        if (g.tick_hooks[i] == NULL) {
            g.tick_hooks[i] = hook;
            break;
        }
    }
    mixer_unlock(g.lock);
}

uint32_t p4snd_stream_consumed(const P4SndVoice *v)
{
    return atomic_load_explicit((_Atomic uint32_t *)&v->rd, memory_order_acquire);
}

/* The output stage's limiter, p4snd_soft_limit, is in p4snd_detmath.c (a tanh knee with no host tanhf). */

void p4snd_render(float *out, int frames)
{
    int i;
    int n = frames * 2;
    int done = 0;
    uint64_t trace_start = p4pc_prof_span_begin();

    ensure_lock();
    memset(out, 0, (size_t)n * sizeof(float));
    /* The hook (the SE sequencer) runs before each chunk, outside the mixer lock, so a note it
     * starts is audible in that chunk: sequencer timing is exact to CHUNK_FRAMES (5 ms). */
    while (done < frames) {
        int c = frames - done > CHUNK_FRAMES ? CHUNK_FRAMES : frames - done;

        for (i = 0; i < MAX_HOOKS && g.tick_hooks[i] != NULL; i++) {
            uint64_t hook_start = p4pc_prof_span_begin();
            g.tick_hooks[i]((double)c / (double)P4SND_RATE);
            p4pc_prof_span_end(hook_start, "audio.tick", c, 0, (uintptr_t)g.tick_hooks[i], NULL);
        }
        mix_chunk(out + done * 2, c);
        done += c;
    }
    {
        unsigned clipped = 0;
        float peak = 0.0f;

        for (i = 0; i < n; i++) {
            float x = out[i] * g.master;
            const float ax = x < 0.0f ? -x : x;

            if (ax > peak) {
                peak = ax;
            }
            clipped += ax > 1.0f;
            out[i] = p4snd_soft_limit(x);
        }
        {
            FILE *dump = diag_dump_file();
            const int hashing = diag_hash_on();

            if ((dump != NULL || hashing) && dump_in_window()) {
                int16_t pcm[2 * CHUNK_FRAMES];

                for (i = 0; i < n;) {
                    const int m = n - i > 2 * CHUNK_FRAMES ? 2 * CHUNK_FRAMES : n - i;
                    int k;

                    for (k = 0; k < m; k++) {
                        float y = out[i + k] * 32767.0f;

                        pcm[k] = (int16_t)(y > 32767.0f ? 32767 : y < -32768.0f ? -32768 : y);
                    }
                    if (dump != NULL) {
                        fwrite(pcm, sizeof(int16_t), (size_t)m, dump);
                        dump_bytes += (uint32_t)m * 2u;
                        dump_total += (uint64_t)m * 2u;
                    }
                    if (hashing) {
                        p4_content_digest_update(&dh.sha, pcm, (size_t)m * sizeof(int16_t));
                        dh.bytes += (uint64_t)m * 2u;
                    }
                    i += m;
                }
                if (dump != NULL) {
                    if (dump_wav) {
                        dump_wav_header(dump, dump_bytes);
                    }
                    fflush(dump);
                    if (dump_max != 0 && dump_total >= dump_max) {
                        fclose(dump);
                        if (hashing) {
                            p4_host_remove(dump_path);
                        }
                        fprintf(stderr, "p4snd: audio dump passed P4PC_AUDIO_DUMP_MAX_MB=%llu: %s\n", (unsigned long long)(dump_max >> 20),
                                hashing ? "removed, the P4PC_AUDIO_HASH goes on" : "stopped, the file is kept");
                        dump_dropped = 1;
                    }
                }
                if (hashing && dh.bytes - dh.published >= HASH_PUBLISH_BYTES) {
                    diag_hash_write(0);
                }
            }
        }
        if (clipped != 0) {
            atomic_fetch_add_explicit(&dg.clipped, clipped, memory_order_relaxed);
        }
        if (peak > 0.0f) {
            const int milli = peak < 1000.0f ? (int)(peak * 1000.0f) : 1000000;

            if (milli > atomic_load_explicit(&dg.peak_milli, memory_order_relaxed)) {
                atomic_store_explicit(&dg.peak_milli, milli, memory_order_relaxed);
            }
        }
    }
    p4pc_prof_span_end(trace_start, "audio.render", frames, 0, 0, NULL);
}

void p4snd_voice_set_mix(P4SndVoice *v, int dry_l, int dry_r, int wet_l, int wet_r)
{
    ensure_lock();
    uint64_t trace_start = p4pc_prof_span_begin();
    mixer_lock(g.lock);
    v->mix_dry_l = dry_l ? 1.0f : 0.0f;
    v->mix_dry_r = dry_r ? 1.0f : 0.0f;
    v->mix_wet_l = wet_l ? 1.0f : 0.0f;
    v->mix_wet_r = wet_r ? 1.0f : 0.0f;
    mixer_unlock(g.lock);
    p4pc_prof_span_end(trace_start, "audio.voice.mix", 0, 0, (uintptr_t)v, NULL);
}

void p4snd_reverb_setup(const int16_t regs[32], uint32_t size_bytes)
{
    ensure_lock();
    uint64_t trace_start = p4pc_prof_span_begin();
    mixer_lock(g.lock);
    p4rev_setup(regs, size_bytes);
    mixer_unlock(g.lock);
    p4pc_prof_span_end(trace_start, "audio.reverb.setup", size_bytes, 0, 0, NULL);
}

void p4snd_reverb_enable(int on)
{
    ensure_lock();
    uint64_t trace_start = p4pc_prof_span_begin();
    mixer_lock(g.lock);
    p4rev_enable(on);
    mixer_unlock(g.lock);
    p4pc_prof_span_end(trace_start, "audio.reverb.enable", on, 0, 0, NULL);
}

void p4snd_reverb_volume(int32_t evol_l, int32_t evol_r)
{
    ensure_lock();
    uint64_t trace_start = p4pc_prof_span_begin();
    mixer_lock(g.lock);
    p4rev_volume(evol_l, evol_r);
    mixer_unlock(g.lock);
    p4pc_prof_span_end(trace_start, "audio.reverb.volume", 0, 0, 0, NULL);
}

void p4snd_set_master(float gain)
{
    g.master = gain;
}

void p4snd_set_user_volume(float gain)
{
    g.user_gain = gain < 0.0f ? 0.0f : (gain > 1.0f ? 1.0f : gain);
#ifndef P4SND_HEADLESS
    SDL_LockMutex(g.stream_lock);
    if (g.stream != NULL) {
        SDL_SetAudioStreamGain(g.stream, g.user_gain);
    }
    SDL_UnlockMutex(g.stream_lock);
#ifdef P4SND_OWN_AAUDIO
    atomic_store_explicit(&sAa.gain, g.user_gain, memory_order_relaxed);
#endif
#endif
}


void p4snd_voice_set_category(P4SndVoice *v, int category)
{
    if (v == NULL || category < 0 || category >= P4SND_CAT_COUNT) {
        return;
    }
    ensure_lock();
    mixer_lock(g.lock);
    v->category = category;
    mixer_unlock(g.lock);
}

int p4snd_set_category_gain(int category, float gain)
{
    if (category < 0 || category >= P4SND_CAT_COUNT || !(gain >= 0.0f && gain <= 1.0f)) {
        return -1;
    }
    ensure_lock();
    mixer_lock(g.lock);
    g.category_gain[category] = gain;
    mixer_unlock(g.lock);
    return 0;
}

float p4snd_category_gain(int category)
{
    return category >= 0 && category < P4SND_CAT_COUNT ? g.category_gain[category] : -1.0f;
}

uint64_t p4snd_frames_rendered(void)
{
    return g.frames_rendered;
}

uint64_t p4snd_frames_snapshot(void)
{
    ensure_lock();
    mixer_lock(g.lock);
    uint64_t frames = g.frames_rendered;
    mixer_unlock(g.lock);
    return frames;
}

/* ------------------------------------------------------------------ device */

#ifndef P4SND_HEADLESS
/* Paced practice play (p4snd_set_frame_driven): the device plays silence and the kernel renders
 * each VBLANK period's audio through p4snd_virtual_tick, so voices and streams advance per game
 * frame exactly as at 1x. */
static _Atomic int frame_driven;
static float paced_scratch[RENDER_CHUNK * 2];

static void SDLCALL audio_cb(void *userdata, SDL_AudioStream *stream, int additional, int total)
{
    int frames = additional / (int)(sizeof(float) * 2);

    (void)userdata;
    (void)total;
#ifdef __vita__
    p3vita_audio_callback();
#endif
    if (atomic_load(&frame_driven)) {
        static const float silence[RENDER_CHUNK * 2];

        while (frames > 0) {
            int n = frames > RENDER_CHUNK ? RENDER_CHUNK : frames;

            SDL_PutAudioStreamData(stream, silence, n * (int)(sizeof(float) * 2));
            frames -= n;
        }
        return;
    }
    {
        const uint64_t t_in = mixer_now_ns();
        const int wanted = frames;

        while (frames > 0) {
            int n = frames > RENDER_CHUNK ? RENDER_CHUNK : frames;

            p4snd_render(g.scratch, n);
            SDL_PutAudioStreamData(stream, g.scratch, n * (int)(sizeof(float) * 2));
            frames -= n;
        }
        if (wanted > 0) {
            diag_callback(t_in, mixer_now_ns(), wanted);
        }
    }
}

#ifdef P4SND_OWN_AAUDIO
#include <dlfcn.h>

/* ---- Android: the port's own AAudio output (p4snd_aaudio.h) */

static int aa_load(P4SndAaApi *a)
{
    void *h = dlopen("libaaudio.so", RTLD_NOW);

    if (h == NULL) {
        return -1;
    }
    memset(a, 0, sizeof *a);
#define AA_SYM(field, name)                   \
    do {                                      \
        *(void **)&a->field = dlsym(h, name); \
        if (a->field == NULL) {               \
            return -1;                        \
        }                                     \
    } while (0)
    AA_SYM(create_builder, "AAudio_createStreamBuilder");
    AA_SYM(set_direction, "AAudioStreamBuilder_setDirection");
    AA_SYM(set_sharing, "AAudioStreamBuilder_setSharingMode");
    AA_SYM(set_rate, "AAudioStreamBuilder_setSampleRate");
    AA_SYM(set_channels, "AAudioStreamBuilder_setChannelCount");
    AA_SYM(set_format, "AAudioStreamBuilder_setFormat");
    AA_SYM(set_perf, "AAudioStreamBuilder_setPerformanceMode");
    AA_SYM(set_data, "AAudioStreamBuilder_setDataCallback");
    AA_SYM(set_error, "AAudioStreamBuilder_setErrorCallback");
    AA_SYM(open_stream, "AAudioStreamBuilder_openStream");
    AA_SYM(delete_builder, "AAudioStreamBuilder_delete");
    AA_SYM(close, "AAudioStream_close");
    AA_SYM(start, "AAudioStream_requestStart");
    AA_SYM(pause, "AAudioStream_requestPause");
    AA_SYM(burst, "AAudioStream_getFramesPerBurst");
    AA_SYM(per_callback, "AAudioStream_getFramesPerDataCallback");
    AA_SYM(capacity, "AAudioStream_getBufferCapacityInFrames");
    AA_SYM(buffer, "AAudioStream_getBufferSizeInFrames");
    AA_SYM(set_buffer, "AAudioStream_setBufferSizeInFrames");
    AA_SYM(xruns, "AAudioStream_getXRunCount");
    AA_SYM(rate, "AAudioStream_getSampleRate");
    AA_SYM(channels, "AAudioStream_getChannelCount");
    AA_SYM(format, "AAudioStream_getFormat");
    AA_SYM(perf, "AAudioStream_getPerformanceMode");
#undef AA_SYM
    *(void **)&a->set_capacity = dlsym(h, "AAudioStreamBuilder_setBufferCapacityInFrames"); /* optional */
    return 0;
}

static void aa_render(void *ctx, float *out, int frames)
{
    const uint64_t t_in = mixer_now_ns();

    (void)ctx;
    if (atomic_load(&frame_driven)) {
        memset(out, 0, (size_t)frames * 2 * sizeof(float)); /* paced practice play: the device plays silence (p4snd_set_frame_driven) */
        return;
    }
    p4snd_render(out, frames);
    diag_render(t_in, mixer_now_ns(), frames);
}

static int32_t aa_data_cb(void *stream, void *user, void *audio, int32_t frames)
{
    (void)user;
    p4snd_aa_callback(&sAa, stream, (float *)audio, frames, SDL_GetTicksNS());
    SDL_SignalSemaphore(sAaWake); /* the ring has room again */
    return P4AA_CALLBACK_CONTINUE;
}

static void aa_error_cb(void *stream, void *user, int32_t error)
{
    (void)stream;
    (void)user;
    (void)error; /* a disconnected or closed-from-outside stream: the thread opens a new one (the callback must not close it) */
    atomic_store(&sAa.disconnected, 1);
    SDL_SignalSemaphore(sAaWake);
}

/* The app went to the background or came back: pause or restart the stream (SDL did this for its own audio devices). Runs on the thread that posts the event. */
static bool SDLCALL aa_event_watch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND || event->type == SDL_EVENT_DID_ENTER_BACKGROUND) {
        atomic_store(&sAaWantPaused, 1);
        SDL_SignalSemaphore(sAaWake);
    } else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND || event->type == SDL_EVENT_WILL_ENTER_FOREGROUND) {
        atomic_store(&sAaWantPaused, 0);
        SDL_SignalSemaphore(sAaWake);
    }
    return true;
}

static void aa_log_open(const char *what)
{
    const double rate = (double)sAa.rate;

    fprintf(stderr, "p4snd: %s \"AAudio output (own stream)\" via AAudio: device %d Hz, 2 ch, SDL_AUDIO_F32LE, buffer %d frames (%.1f ms); mixer %d Hz stereo float\n", what, sAa.rate,
            (int)atomic_load(&sAa.buffer_now), (double)atomic_load(&sAa.buffer_now) * 1000.0 / rate, P4SND_RATE);
    fprintf(stderr,
            "p4snd: AAudio stream: burst %d frames (%.1f ms), %d frames per data callback (%.1f ms), capacity %d frames, performance mode %d (asked %d), ring fill %d frames (%.1f ms); "
            "the buffer grows with the device's underruns\n",
            (int)atomic_load(&sAa.burst_now), (double)atomic_load(&sAa.burst_now) * 1000.0 / rate, (int)atomic_load(&sAa.per_callback_now),
            (double)atomic_load(&sAa.per_callback_now) * 1000.0 / rate, (int)atomic_load(&sAa.capacity_now), (int)sAa.api.perf(sAa.stream),
            sAa.mode == 0 ? P4AA_PERF_LOW_LATENCY : P4AA_PERF_NONE, (int)atomic_load(&sAa.fill), (double)atomic_load(&sAa.fill) * 1000.0 / rate);
}

/* The device went away (headphones, Bluetooth, a route change): a new stream on the default device, keeping the sizes learned so far. */
static int aa_reopen(void)
{
    const P4SndAaPolicy keep = sAa.pol;
    void *old = sAa.stream;

    atomic_store(&sAa.disconnected, 0);
    sAa.stream = NULL;
    if (old != NULL) {
        sAa.api.close(old);
    }
    if (p4snd_aa_open_stream(&sAa, aa_data_cb, aa_error_cb, NULL) != 0) {
        atomic_store(&sAa.disconnected, 1); /* try again in a moment */
        return -1;
    }
    sAa.pol.fill = p4aa_max(sAa.pol.fill, keep.fill);
    sAa.pol.buffer = p4aa_max(sAa.pol.buffer, keep.buffer);
    sAa.pol.group = p4aa_max(sAa.pol.group, keep.group);
    sAa.pol.steps = keep.steps;
    atomic_store(&sAa.fill, sAa.pol.fill);
    atomic_store(&sAa.buffer_now, sAa.api.set_buffer(sAa.stream, sAa.pol.buffer) > 0 ? sAa.pol.buffer : sAa.api.buffer(sAa.stream));
    if (!atomic_load(&sAaWantPaused)) {
        sAa.api.start(sAa.stream);
    }
    aa_log_open("reopened");
    return 0;
}

static int SDLCALL aa_thread_main(void *arg)
{
    uint64_t seen_xruns = 0, seen_starved = 0;
    int paused = 0;

    (void)arg;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL);
    /* the ring is full before the device starts calling (p4snd_open may be called with the mixer lock held, so it cannot render itself) */
    p4snd_aa_pump_to(&sAa, sAa.pol.buffer + sAa.pol.burst / 2, aa_render, NULL); /* an empty stream asks for its whole buffer at the first callback */
    if (!atomic_load(&sAaWantPaused)) {
        sAa.api.start(sAa.stream);
    } else {
        paused = 1;
    }
    while (atomic_load(&sAaRun)) {
        const int want_paused = atomic_load(&sAaWantPaused);

        if (atomic_load(&sAa.disconnected)) {
            /* a stream that opens and fails at once must not make this a spin: the next try is not sooner than 150 ms (300 ms after a failed open) */
            SDL_Delay(aa_reopen() != 0 ? 300 : 150);
            paused = want_paused;
        } else if (want_paused != paused && sAa.stream != NULL) {
            if (want_paused) {
                sAa.api.pause(sAa.stream);
            } else {
                sAa.api.start(sAa.stream);
            }
            paused = want_paused;
        }
        if (!paused) {
            const uint64_t x = atomic_load_explicit(&sAa.xruns, memory_order_relaxed);
            const uint64_t st = atomic_load_explicit(&sAa.starved, memory_order_relaxed);

            p4snd_aa_pump(&sAa, aa_render, NULL);
            if (x != seen_xruns || st != seen_starved) {
                diag_event(P4SND_DIAG_XRUN, mixer_now_ns(), ((x - seen_xruns) + (st - seen_starved)) * 1000u, /* a count in the a_us slot: diag_event divides by 1000 */
                           (uint64_t)atomic_load(&sAa.buffer_now) * 1000000000ull / (uint64_t)sAa.rate);
                seen_xruns = x;
                seen_starved = st;
            }
        }
        SDL_WaitSemaphoreTimeout(sAaWake, 10);
    }
    return 0;
}

static void aa_shutdown(void)
{
    if (!atomic_load(&sAaOpen)) {
        return;
    }
    atomic_store(&sAaRun, 0);
    SDL_RemoveEventWatch(aa_event_watch, NULL);
    SDL_SignalSemaphore(sAaWake);
    SDL_WaitThread(sAaThread, NULL);
    sAaThread = NULL;
    atomic_store(&sAaOpen, 0);
    if (sAa.stream != NULL) {
        void *s = sAa.stream;

        sAa.stream = NULL;
        sAa.api.close(s);
    }
    SDL_DestroySemaphore(sAaWake);
    sAaWake = NULL;
    free(sAaRing);
    sAaRing = NULL;
}

/* 0: playing through the own stream. -1: not available here (API below 26, a driver that does not give float stereo, ...): the caller takes the SDL path. */
static int aa_open(void)
{
    memset(&sAa, 0, sizeof sAa);
    if (aa_load(&sAa.api) != 0) {
        fprintf(stderr, "p4snd: AAudio is not available here (libaaudio.so); using SDL's output\n");
        return -1;
    }
    sAa.mode = sLatencyMode == P4SND_LATENCY_LOW ? 0 : 1;
    sAa.rate = P4SND_RATE;
    {
        const char *b = getenv("P4PC_AAUDIO_BUFFER"), *f = getenv("P4PC_AAUDIO_FILL"); /* test knobs: the first sizes (frames) */

        sAa.force_buffer = b != NULL ? atoi(b) : 0;
        sAa.force_fill = f != NULL ? atoi(f) : 0;
    }
    sAaRing = (float *)calloc((size_t)P4AA_RING * 2, sizeof(float));
    sAaWake = SDL_CreateSemaphore(0);
    if (p4snd_aa_ring_init(&sAa, sAaRing) != 0 || sAaWake == NULL || p4snd_aa_open_stream(&sAa, aa_data_cb, aa_error_cb, NULL) != 0) {
        fprintf(stderr, "p4snd: the AAudio stream did not open; using SDL's output\n");
        if (sAa.stream != NULL) {
            sAa.api.close(sAa.stream);
            sAa.stream = NULL;
        }
        if (sAaWake != NULL) {
            SDL_DestroySemaphore(sAaWake);
            sAaWake = NULL;
        }
        free(sAaRing);
        sAaRing = NULL;
        return -1;
    }
    atomic_store(&sAa.gain, g.user_gain);
    dg.period_ns = (uint64_t)atomic_load(&sAa.buffer_now) * 1000000000ull / (uint64_t)sAa.rate;
    aa_log_open("output");
    fprintf(stderr, "p4snd: audio.latency=%s: %s\n", sAa.mode == 0 ? "low" : "normal",
            sAa.mode == 0 ? "AAudio's low-latency mode requested" : "AAudio's ordinary (shared) path, the buffer sized to the device");
    atomic_store(&sAaRun, 1);
    atomic_store(&sAaWantPaused, 0);
    sAaThread = SDL_CreateThread(aa_thread_main, "p4snd-aaudio", NULL);
    if (sAaThread == NULL) {
        atomic_store(&sAaRun, 0);
        sAa.api.close(sAa.stream);
        sAa.stream = NULL;
        SDL_DestroySemaphore(sAaWake);
        sAaWake = NULL;
        free(sAaRing);
        sAaRing = NULL;
        return -1;
    }
    atomic_store_explicit(&sAaOpen, 1, memory_order_release);
    SDL_AddEventWatch(aa_event_watch, NULL);
    return 0;
}
#endif

/* No device: keep time ourselves so stream producers see a draining ring. */
static int SDLCALL pacer_main(void *arg)
{
    float buf[480 * 2];
    uint64_t next = SDL_GetTicksNS();

    (void)arg;
    while (atomic_load(&g.pacer_run)) {
        if (!atomic_load(&frame_driven)) p4snd_render(buf, 480);
        next += (uint64_t)480 * 1000000000ull / P4SND_RATE;
        {
            uint64_t now = SDL_GetTicksNS();

            if (next > now) {
                SDL_DelayNS(next - now);
            } else {
                next = now;
            }
        }
    }
    return 0;
}

/* One VBLANK period's share of audio on a virtual-clock run, or in paced play: 48000 / (60000 / 1001) samples, the remainder
 * carried. Paced play discards it (the output is muted). */
void p4snd_virtual_tick(void)
{
    int frames;
    const int paced = !g.virtual_clock && atomic_load(&frame_driven);

    if (!g.virtual_clock && !paced) {
        return;
    }
    g.virtual_frac += (unsigned long long)P4SND_RATE * 1001ull;
    frames = (int)(g.virtual_frac / 60000ull);
    g.virtual_frac %= 60000ull;
    while (frames > 0) {
        const int n = frames > RENDER_CHUNK ? RENDER_CHUNK : frames;

        p4snd_render(paced ? paced_scratch : g.scratch, n);
        if (g.stream != NULL && !paced)
            SDL_PutAudioStreamData(g.stream, g.scratch, n * (int)(sizeof(float) * 2));
        frames -= n;
    }
}

void p4snd_set_frame_driven(int on)
{
    if (g.virtual_clock) {
        return; /* a virtual-clock run is frame-driven already */
    }
    if (!on) {
        g.virtual_frac = 0;
    }
    atomic_store(&frame_driven, on != 0);
    fprintf(stderr, "p4snd: %s at %llu frames rendered\n", on ? "muted, rendering per VBLANK period" : "device plays in real time",
            (unsigned long long)g.frames_rendered);
}

#endif
void p4snd_use_offline(void)
{
    g.offline = 1;
    g.opened = 1;
    ensure_lock();
}

#ifndef P4SND_HEADLESS
static int start_pacer(void)
{
    atomic_store(&g.pacer_run, 1);
    g.pacer = SDL_CreateThread(pacer_main, "p4snd-pacer", NULL);
    return g.pacer != NULL ? 0 : -1;
}

static void stop_pacer(void)
{
    if (g.pacer != NULL) {
        atomic_store(&g.pacer_run, 0);
        SDL_WaitThread(g.pacer, NULL);
        g.pacer = NULL;
    }
}

/* A stream on the default device, playing. Returns -1 when there is none (SDL_GetError). */
static int open_stream(int safe_path)
{
    const SDL_AudioSpec spec = {.format = SDL_AUDIO_F32, .channels = 2, .freq = P4SND_RATE};
    /* A live deterministic session feeds samples from virtual_tick. The SDL
     * consumer must never render or advance game-visible voice/sequence time. */
    SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, g.virtual_clock ? NULL : audio_cb, NULL);

    if (stream == NULL) {
        return -1;
    }
    {
        /* What the device really is, for a bug report: SDL converts our 48 kHz stereo float to it. The buffer is what the callback must fill each time. */
        const SDL_AudioDeviceID id = SDL_GetAudioStreamDevice(stream);
        SDL_AudioSpec device;
        int buffer = 0;
        const char *name = id != 0 ? SDL_GetAudioDeviceName(id) : NULL;

        if (id != 0 && SDL_GetAudioDeviceFormat(id, &device, &buffer) && device.freq > 0 && buffer > 0) {
            dg.period_ns = (uint64_t)buffer * 1000000000ull / (uint64_t)device.freq;
            fprintf(stderr, "p4snd: output \"%s\" via %s: device %d Hz, %d ch, %s, buffer %d frames (%.1f ms); mixer %d Hz stereo float\n",
                    name != NULL ? name : "?", SDL_GetCurrentAudioDriver() != NULL ? SDL_GetCurrentAudioDriver() : "?", device.freq, device.channels,
                    SDL_GetAudioFormatName(device.format), buffer, (double)dg.period_ns / 1e6, P4SND_RATE);
            fprintf(stderr, "p4snd: audio.latency=%s: the platform's low-latency path %s%s\n",
                    sLatencyMode == P4SND_LATENCY_LOW ? "low" : sLatencyMode == P4SND_LATENCY_SAFE ? "safe" : "normal", sLatencyMode == P4SND_LATENCY_LOW ? "requested" : "not requested",
                    sLatencyMode == P4SND_LATENCY_SAFE && !safe_path ? " (the OpenSL ES output did not open or is not available here)" : "");
        } else {
            fprintf(stderr, "p4snd: output \"%s\": the device format is not known (%s)\n", name != NULL ? name : "?", SDL_GetError());
        }
    }
    SDL_LockMutex(g.stream_lock);
    SDL_SetAudioStreamGain(stream, g.user_gain);
    g.stream = stream;
    SDL_UnlockMutex(g.stream_lock);
    stop_pacer(); /* the stream was opened paused: from here on the device keeps the mixer's time */
    SDL_ResumeAudioStreamDevice(stream);
    return 0;
}

#ifdef P4SND_REOPENS_OUTPUT
/* The Vita has one audio device, and SDL (3.4.16) gives it up for good after one failed sceAudioOutOutput: the callbacks go on, their sound is thrown
 * away, and every later open gets the same dead device. Only a restart of SDL's audio finds the device again. SDL wants that restart on the thread that
 * pumps the events, the game's, where it is short. The rest waits for threads and the system, so a thread of its own does it, made at the first loss.
 * From the moment the dead device is let go until another plays, the pacer keeps the mixer's time: a movie follows it. */
#define REOPEN_TRIES 5
#define REOPEN_WAIT_MS 1000
#define REOPEN_HEALTHY_MS 10000 /* an output that lasted this long gets all its tries again */

static SDL_Semaphore *sOutputLost;

static void SDLCALL restart_sdl_audio(void *restarted)
{
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    *(bool *)restarted = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (!*(bool *)restarted) {
        fprintf(stderr, "p4snd: SDL audio did not start again: %s\n", SDL_GetError());
    }
}

static int reopen_output(void)
{
    SDL_AudioStream *lost;
    bool restarted = false;

    SDL_LockMutex(g.stream_lock);
    lost = g.stream;
    g.stream = NULL;
    SDL_UnlockMutex(g.stream_lock);
    if (lost != NULL) {
        SDL_SetAudioStreamGetCallback(lost, NULL, NULL); /* returns once the audio thread has left the mixer */
        start_pacer();
        SDL_DestroyAudioStream(lost);
    }
    if (!SDL_RunOnMainThread(restart_sdl_audio, &restarted, true) || !restarted) {
        return -1;
    }
    if (open_stream(0) != 0) {
        fprintf(stderr, "p4snd: no audio device: %s\n", SDL_GetError());
        return -1;
    }
    return 0;
}

static int SDLCALL reopen_main(void *arg)
{
    uint64_t opened_at = 0;
    int tries = 0;

    (void)arg;
    for (;;) {
        bool lost = true;

        SDL_WaitSemaphore(sOutputLost);
        if (SDL_GetTicks() - opened_at >= REOPEN_HEALTHY_MS) {
            tries = 0;
        }
        while (lost && tries < REOPEN_TRIES) {
            if (tries > 0) {
                SDL_Delay(REOPEN_WAIT_MS);
            }
            tries++;
            lost = reopen_output() != 0;
            fprintf(stderr, "p4snd: the audio device was lost: try %d of %d: %s\n", tries, REOPEN_TRIES, lost ? "it does not open" : "open again");
        }
        opened_at = SDL_GetTicks();
        if (lost) {
            fprintf(stderr, "p4snd: the audio device stays lost: no sound until the game is started again\n");
        }
    }
    return 0;
}

/* Runs where SDL posts the event: in the game thread's event pump. */
static bool SDLCALL output_event_watch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    if (event->type != SDL_EVENT_AUDIO_DEVICE_REMOVED || event->adevice.recording) {
        return true;
    }
    if (sOutputLost == NULL) {
        SDL_Thread *thread = NULL;

        sOutputLost = SDL_CreateSemaphore(0);
        if (sOutputLost != NULL) {
            thread = SDL_CreateThread(reopen_main, "p4snd-reopen", NULL);
        }
        if (thread == NULL) {
            fprintf(stderr, "p4snd: the audio device was lost, and no thread can open it again: %s\n", SDL_GetError());
        }
        SDL_DetachThread(thread);
    }
    SDL_SignalSemaphore(sOutputLost);
    return true;
}
#endif

int p4snd_open(void)
{
    int safe_path = sLatencyMode == P4SND_LATENCY_SAFE;

    if (g.opened) {
        return g.stream != NULL || g.offline
#ifdef P4SND_OWN_AAUDIO
                   || atomic_load(&sAaOpen)
#endif
                   ? 0 : -1;
    }
    g.opened = 1;
    ensure_lock();
    if (g.stream_lock == NULL) {
        g.stream_lock = SDL_CreateMutex();
    }
    if (p4_os_virtual_clock()) {
        /* A virtual-clock run (kernel_thread.c) must not see audio consumed in real time: the stream producers and the sequencers that
         * run off the mixer's clock would make the game's frame at which things happen depend on the host's speed. */
        g.offline = 1;
        g.virtual_clock = 1;
        const char *live = getenv("P4PC_LOCKSTEP_LIVE");
        if (live == NULL || strcmp(live, "1") != 0) return 0;
    }
#ifdef P4SND_OWN_AAUDIO
    /* Android: the port's own AAudio stream, sized to the phone (p4snd_aaudio.h). audio.latency safe stays on SDL's OpenSL ES output; so does anything that does not open here.
     * P4PC_AAUDIO_OUTPUT=sdl (a test switch) keeps SDL's AAudio output, the path of v0.3.3 and before, which ran dry on phones whose AAudio asks for sound in bursts. */
    {
        const char *which = getenv("P4PC_AAUDIO_OUTPUT");
        const int own = which == NULL || strcmp(which, "sdl") != 0;

        if (!own) {
            fprintf(stderr, "p4snd: P4PC_AAUDIO_OUTPUT=sdl: SDL's AAudio output, not the port's own stream\n");
        }
        if (own && !safe_path && !g.virtual_clock && aa_open() == 0) {
            return 0;
        }
    }
#endif
retry_output:
    /* Android: AAudio's low-latency performance mode (an exclusive MMAP stream with a burst of a millisecond or so) is the path some phones' drivers glitch on; SDL asks for it
     * unless this hint says no. audio.latency normal (and safe) say no: the shared path, with a buffer of the system's choosing, is what most apps and emulators use. safe goes
     * further: the OpenSL ES output with a fixed 40 ms buffer, and the default path again if that does not open. Other platforms ignore the hints. */
    SDL_SetHint(SDL_HINT_ANDROID_LOW_LATENCY_AUDIO, sLatencyMode == P4SND_LATENCY_LOW ? "1" : "0");
#ifdef __ANDROID__
    if (safe_path) {
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "openslES");
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "1920");
    } else {
        SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
        SDL_ResetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
    }
#else
    safe_path = 0;
#endif
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        fprintf(stderr, "p4snd: SDL audio init failed: %s; %s\n", SDL_GetError(),
                safe_path ? "trying the default output path" : g.virtual_clock ? "retaining virtual audio clock" : "pacing without a device");
        if (safe_path) {
            safe_path = 0;
            goto retry_output;
        }
        if (!g.virtual_clock) start_pacer();
        return -1;
    }
    if (open_stream(safe_path) != 0) {
        fprintf(stderr, "p4snd: no audio device (%s); %s\n", SDL_GetError(),
                safe_path ? "trying the default output path" : g.virtual_clock ? "retaining virtual audio clock" : "pacing without a device");
        if (safe_path) {
            safe_path = 0;
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
            goto retry_output;
        }
        if (!g.virtual_clock) start_pacer();
        return -1;
    }
#ifdef P4SND_REOPENS_OUTPUT
    if (!g.virtual_clock) {
        SDL_AddEventWatch(output_event_watch, NULL);
    }
#endif
    return 0;
}
#else
int p4snd_open(void)
{
    p4snd_use_offline();
    return 0;
}
#endif

void p4snd_shutdown(void)
{
    int i;

#ifndef P4SND_HEADLESS
    stop_pacer();
    if (g.stream != NULL) {
        SDL_DestroyAudioStream(g.stream);
        g.stream = NULL;
    }
#ifdef P4SND_OWN_AAUDIO
    aa_shutdown();
#endif
#endif
    if (g.lock != NULL) {
        mixer_lock(g.lock);
        for (i = 0; i < MAX_VOICES; i++) {
            int ch;

            for (ch = 0; ch < P4SND_MAX_CH; ch++) {
                free(g.voices[i].ring[ch]);
            }
            memset(&g.voices[i], 0, sizeof(g.voices[i]));
        }
        mixer_unlock(g.lock);
    }
    g.opened = 0;
    g.offline = 0;
    g.virtual_clock = 0;
}
