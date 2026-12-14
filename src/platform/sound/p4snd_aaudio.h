/* Android audio output through AAudio, with the buffer sized to the phone (p4snd_mixer.c includes this; tests/aaudio_output_test.c drives it with a fake AAudio).
 *
 * SDL's AAudio driver takes the buffer the system gives it and keeps three of them ahead. On a phone whose output asks for sound in bursts (a Realme 9 Pro: two callbacks
 * of 962 frames back to back every 40 ms) or whose own buffer is short, that is too little, nothing in SDL can enlarge it, and the glitches (the device's underruns) are not
 * visible to the app at all. This output owns the AAudio stream instead:
 *   - the mixer renders ahead into a ring on its own thread (what SDL's three buffers were), the AAudio callback only copies from the ring;
 *   - the AAudio buffer (AAudioStream_setBufferSizeInFrames) and the ring's fill are sized from the stream's burst and from the longest run of callbacks that arrived
 *     back to back (a pair of callbacks is one request of twice the burst), never less than a floor of tens of milliseconds in "normal";
 *   - AAudioStream_getXRunCount is read after every callback: every new underrun of the device grows the buffer and the fill by a burst (up to the stream's capacity), and
 *     a callback the ring could not fill grows the fill; sizes never shrink within a run;
 *   - the app going to the background pauses the stream, and a disconnected device (headphones, Bluetooth) is reopened.
 * The policy and the ring/pump are plain functions of their arguments (no Android headers): the test calls them with a simulated device. */
#ifndef P4PC_SOUND_P4SND_AAUDIO_H
#define P4PC_SOUND_P4SND_AAUDIO_H

#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* The AAudio constants and entry points the output uses (aaudio/AAudio.h; NDK API 26+, found at run time so API 24 still starts). */
enum {
    P4AA_OK = 0,
    P4AA_ERROR_DISCONNECTED = -899,
    P4AA_DIRECTION_OUTPUT = 0,
    P4AA_FORMAT_FLOAT = 2,
    P4AA_SHARING_SHARED = 1,
    P4AA_PERF_NONE = 10,
    P4AA_PERF_LOW_LATENCY = 12,
    P4AA_CALLBACK_CONTINUE = 0,
};

typedef int32_t (*P4AaDataFn)(void *stream, void *user, void *audio, int32_t frames);
typedef void (*P4AaErrorFn)(void *stream, void *user, int32_t error);

typedef struct P4SndAaApi {
    int32_t (*create_builder)(void **builder);
    void (*set_direction)(void *builder, int32_t v);
    void (*set_sharing)(void *builder, int32_t v);
    void (*set_rate)(void *builder, int32_t v);
    void (*set_channels)(void *builder, int32_t v);
    void (*set_format)(void *builder, int32_t v);
    void (*set_perf)(void *builder, int32_t v);
    void (*set_capacity)(void *builder, int32_t v); /* optional */
    void (*set_data)(void *builder, P4AaDataFn fn, void *user);
    void (*set_error)(void *builder, P4AaErrorFn fn, void *user);
    int32_t (*open_stream)(void *builder, void **stream);
    void (*delete_builder)(void *builder);
    int32_t (*close)(void *stream);
    int32_t (*start)(void *stream);
    int32_t (*pause)(void *stream);
    int32_t (*burst)(void *stream);
    int32_t (*per_callback)(void *stream); /* AAudioStream_getFramesPerDataCallback: 0 = unspecified */
    int32_t (*capacity)(void *stream);
    int32_t (*buffer)(void *stream);
    int32_t (*set_buffer)(void *stream, int32_t frames); /* returns the size it took, or a negative error */
    int32_t (*xruns)(void *stream);
    int32_t (*rate)(void *stream);
    int32_t (*channels)(void *stream);
    int32_t (*format)(void *stream);
    int32_t (*perf)(void *stream);
} P4SndAaApi;

/* ------------------------------------------------------------------ policy: the sizes, a function of what the stream and its history say */

enum {
    P4AA_CAPACITY_ASK = 4800, /* the buffer capacity requested for a normal (shared, legacy) stream: 100 ms of room to grow into; the stream's data callbacks are a third of it */
    P4AA_RING = 16384,       /* ring frames (a power of two); the fill never goes above P4AA_FILL_MAX */
    P4AA_FILL_MAX = 8192,    /* 170 ms at 48 kHz */
    P4AA_GROW_STEPS = 24,    /* at most this many growths per run */
    P4AA_CHUNK = 512,        /* frames rendered at a time */
};

typedef struct P4SndAaPolicy {
    int32_t mode;     /* P4SND_LATENCY_LOW or _NORMAL */
    int32_t rate;
    int32_t burst;    /* the unit of the device's requests: the stream's frames per data callback, else its frames per burst */
    int32_t capacity; /* its buffer capacity, 0 = unknown */
    int32_t buffer;   /* AAudio buffer size to set, frames */
    int32_t fill;     /* ring fill to keep, frames */
    int32_t group;    /* the longest run of callbacks that came back to back, frames */
    int32_t steps;    /* growths done */
} P4SndAaPolicy;

static inline int32_t p4aa_min(int32_t a, int32_t b) { return a < b ? a : b; }
static inline int32_t p4aa_max(int32_t a, int32_t b) { return a > b ? a : b; }

/* mode: 0 = low (P4SND_LATENCY_LOW), anything else normal. burst <= 0 or capacity <= 0 mean the stream did not say. */
static inline void p4snd_aa_policy_init(P4SndAaPolicy *p, int mode, int32_t rate, int32_t burst, int32_t capacity)
{
    memset(p, 0, sizeof *p);
    p->mode = mode == 0 ? 0 : 1;
    p->rate = rate > 0 ? rate : 48000;
    p->burst = burst > 0 ? burst : p->rate / 100;
    p->capacity = capacity > 0 ? capacity : 0;
    if (p->mode == 0) {
        /* low latency: two units in the device and 20 ms of audio ready, at least 20 ms in the device (v0.1.4 ran 16 ms and some phones popped) */
        p->buffer = p4aa_max(2 * p->burst, p->rate / 50);
        p->fill = p4aa_max(2 * p->burst, p->rate / 50);
    } else {
        /* normal: at least 40 ms in the device and 30 ms ready, and never less than two units in either (a pair of callbacks back to back is two units; what the
         * requests show then raises them: p4snd_aa_policy_group, and the device's underruns: p4snd_aa_policy_grow) */
        p->buffer = p4aa_max(2 * p->burst, p->rate / 25);
        p->fill = p4aa_max(2 * p->burst, p->rate * 3 / 100);
    }
    if (p->capacity > 0) {
        p->buffer = p4aa_min(p->buffer, p->capacity);
    }
    p->fill = p4aa_min(p->fill, P4AA_FILL_MAX);
}

/* A run of callbacks that came back to back (under a millisecond apart) asked for `frames` in one go: the ring must hold that and a margin, the device buffer that and a burst. Returns 1 if a size changed. */
static inline int p4snd_aa_policy_group(P4SndAaPolicy *p, int32_t frames)
{
    int changed = 0;

    if (frames <= p->group) {
        return 0;
    }
    p->group = frames;
    {
        const int32_t fill = p4aa_min(p4aa_max(p->fill, frames + p->burst / 2), P4AA_FILL_MAX);
        int32_t buffer = p4aa_max(p->buffer, frames + p->burst);

        if (p->capacity > 0) {
            buffer = p4aa_min(buffer, p->capacity);
        }
        changed = fill != p->fill || buffer != p->buffer;
        p->fill = fill;
        p->buffer = buffer;
    }
    return changed;
}

/* The device underran (xruns grew), or the ring could not fill a callback: a burst more buffer and half a burst more fill. Returns 1 if a size changed. */
static inline int p4snd_aa_policy_grow(P4SndAaPolicy *p, int device_xrun)
{
    const int32_t fill = p4aa_min(p->fill + p->burst / 2, P4AA_FILL_MAX);
    int32_t buffer = p->buffer + (device_xrun ? p->burst : 0);
    int changed;

    if (p->steps >= P4AA_GROW_STEPS) {
        return 0;
    }
    if (p->capacity > 0) {
        buffer = p4aa_min(buffer, p->capacity);
    }
    changed = fill != p->fill || buffer != p->buffer;
    p->fill = fill;
    p->buffer = buffer;
    p->steps += changed;
    return changed;
}

/* ------------------------------------------------------------------ the output */

typedef struct P4SndAa {
    P4SndAaApi api;
    void *stream;
    P4SndAaPolicy pol;
    int mode;
    int rate;
    int32_t force_buffer, force_fill; /* test knobs (P4PC_AAUDIO_BUFFER, P4PC_AAUDIO_FILL): the first sizes, whatever the policy says; the growth still applies */
    float *ring;                /* P4AA_RING stereo frames */
    _Atomic uint64_t wr, rd;    /* frames written by the render side, read by the callback */
    _Atomic int32_t fill;       /* the ring's fill target */
    _Atomic float gain;         /* the player's volume */
    /* callback-side state */
    uint64_t last_cb_ns;
    int32_t group_frames;
    int32_t groups;             /* runs of callbacks seen; the first one fills the empty device buffer and says nothing about its pattern */
    int32_t last_xruns;
    uint64_t last_grow_ns;
    /* counters (cumulative) */
    _Atomic uint64_t callbacks, xruns, starved, starved_frames, grown;
    _Atomic uint64_t group_max_ns;      /* the longest gap between callback runs since the last poll */
    _Atomic int32_t buffer_now;         /* what the stream's buffer is set to */
    _Atomic int32_t burst_now, per_callback_now, capacity_now, group_now, frames_max_now; /* the stream's burst; its frames per data callback; the longest callback so far */
    _Atomic int disconnected;           /* the error callback saw the device go: the pump thread reopens */
} P4SndAa;

static inline int p4snd_aa_ring_init(P4SndAa *e, float *storage)
{
    e->ring = storage;
    atomic_store(&e->wr, 0);
    atomic_store(&e->rd, 0);
    atomic_store(&e->gain, 1.0f);
    return storage != NULL ? 0 : -1;
}

/* Frames ready in the ring. */
static inline int32_t p4snd_aa_ready(const P4SndAa *e)
{
    return (int32_t)(atomic_load_explicit(&e->wr, memory_order_acquire) - atomic_load_explicit(&e->rd, memory_order_relaxed));
}

/* Render side: top the ring up to `target` frames ready (at most the ring), `render` called for at most P4AA_CHUNK frames at a time. Returns the frames rendered. A stream that
 * starts empty asks for its whole buffer at once, so the first top-up is to the buffer size, and later ones to the fill target (p4snd_aa_pump). */
static inline int32_t p4snd_aa_pump_to(P4SndAa *e, int32_t target, void (*render)(void *ctx, float *out, int frames), void *ctx)
{
    float tmp[P4AA_CHUNK * 2];
    int32_t total = 0;

    for (;;) {
        const uint64_t w = atomic_load_explicit(&e->wr, memory_order_relaxed);
        const int32_t have = (int32_t)(w - atomic_load_explicit(&e->rd, memory_order_acquire));
        int32_t n = target - have;
        uint32_t at;
        int32_t first;

        if (n <= 0) {
            break;
        }
        n = p4aa_min(n, P4AA_CHUNK);
        n = p4aa_min(n, P4AA_RING - have);
        if (n <= 0) {
            break;
        }
        render(ctx, tmp, n);
        at = (uint32_t)(w & (P4AA_RING - 1));
        first = p4aa_min(n, (int32_t)(P4AA_RING - at));
        memcpy(e->ring + (size_t)at * 2, tmp, (size_t)first * 2 * sizeof(float));
        if (first < n) {
            memcpy(e->ring, tmp + (size_t)first * 2, (size_t)(n - first) * 2 * sizeof(float));
        }
        atomic_store_explicit(&e->wr, w + (uint64_t)n, memory_order_release);
        total += n;
    }
    return total;
}

static inline int32_t p4snd_aa_pump(P4SndAa *e, void (*render)(void *ctx, float *out, int frames), void *ctx)
{
    return p4snd_aa_pump_to(e, atomic_load_explicit(&e->fill, memory_order_relaxed), render, ctx);
}

/* Callback side (the AAudio callback thread): `frames` frames to `out`, from the ring, times the volume; the rest silence. `now_ns` is a monotonic clock. Updates the
 * sizes when the device underran or asked in bursts. `stream` is the stream the callback belongs to (the one the system gave it). Returns frames that could not be filled from the ring. */
static inline int32_t p4snd_aa_callback(P4SndAa *e, void *stream, float *out, int32_t frames, uint64_t now_ns)
{
    const uint64_t r = atomic_load_explicit(&e->rd, memory_order_relaxed);
    const int32_t have = (int32_t)(atomic_load_explicit(&e->wr, memory_order_acquire) - r);
    const int32_t n = p4aa_min(frames, have > 0 ? have : 0);
    const float gain = atomic_load_explicit(&e->gain, memory_order_relaxed);
    uint32_t at = (uint32_t)(r & (P4AA_RING - 1));
    int32_t i;
    int resize = 0;

    for (i = 0; i < n; i++) {
        out[i * 2] = e->ring[(size_t)at * 2] * gain;
        out[i * 2 + 1] = e->ring[(size_t)at * 2 + 1] * gain;
        at = (at + 1) & (P4AA_RING - 1);
    }
    if (n < frames) {
        memset(out + (size_t)n * 2, 0, (size_t)(frames - n) * 2 * sizeof(float));
    }
    atomic_store_explicit(&e->rd, r + (uint64_t)n, memory_order_release);
    atomic_fetch_add_explicit(&e->callbacks, 1u, memory_order_relaxed);

    /* runs of callbacks under 1 ms apart are one request */
    if (e->last_cb_ns != 0 && now_ns - e->last_cb_ns < 1000000ull) {
        e->group_frames += frames;
    } else {
        if (e->last_cb_ns != 0) {
            const uint64_t gap = now_ns - e->last_cb_ns;

            if (gap > atomic_load_explicit(&e->group_max_ns, memory_order_relaxed)) {
                atomic_store_explicit(&e->group_max_ns, gap, memory_order_relaxed);
            }
        }
        e->group_frames = frames;
        e->groups++;
    }
    e->last_cb_ns = now_ns;
    if (frames > atomic_load_explicit(&e->frames_max_now, memory_order_relaxed)) {
        atomic_store_explicit(&e->frames_max_now, frames, memory_order_relaxed);
    }
    /* the first run fills an empty device buffer (as much as it holds), which says nothing about the pattern of the device's own requests */
    if (e->groups >= 2) {
        if (p4snd_aa_policy_group(&e->pol, e->group_frames)) {
            resize = 1;
        }
        atomic_store_explicit(&e->group_now, e->pol.group, memory_order_relaxed);
    }
    if (n < frames) {
        atomic_fetch_add_explicit(&e->starved, 1u, memory_order_relaxed);
        atomic_fetch_add_explicit(&e->starved_frames, (uint64_t)(frames - n), memory_order_relaxed);
        if (now_ns - e->last_grow_ns > 100000000ull && p4snd_aa_policy_grow(&e->pol, 0)) {
            e->last_grow_ns = now_ns;
            resize = 1;
        }
    }
    if (stream != NULL && e->api.xruns != NULL) {
        const int32_t x = e->api.xruns(stream);

        if (x > e->last_xruns) {
            atomic_fetch_add_explicit(&e->xruns, (uint64_t)(x - e->last_xruns), memory_order_relaxed);
            e->last_xruns = x;
            if (now_ns - e->last_grow_ns > 100000000ull && p4snd_aa_policy_grow(&e->pol, 1)) {
                e->last_grow_ns = now_ns;
                resize = 1;
            }
        }
    }
    if (resize) {
        atomic_store_explicit(&e->fill, e->pol.fill, memory_order_relaxed);
        atomic_store_explicit(&e->group_now, e->pol.group, memory_order_relaxed);
        atomic_fetch_add_explicit(&e->grown, 1u, memory_order_relaxed);
        if (stream != NULL && e->api.set_buffer != NULL) {
            const int32_t took = e->api.set_buffer(stream, e->pol.buffer);

            atomic_store_explicit(&e->buffer_now, took > 0 ? took : e->pol.buffer, memory_order_relaxed);
        }
    }
    return frames - n;
}

/* Builds, opens and sizes the stream (not started). 0 on success; the log line says what the stream is. */
static inline int p4snd_aa_open_stream(P4SndAa *e, P4AaDataFn data, P4AaErrorFn error, void *user)
{
    void *builder = NULL;
    void *stream = NULL;
    int32_t res;

    if (e->api.create_builder == NULL || e->api.create_builder(&builder) != P4AA_OK || builder == NULL) {
        return -1;
    }
    e->api.set_direction(builder, P4AA_DIRECTION_OUTPUT);
    e->api.set_sharing(builder, P4AA_SHARING_SHARED);
    e->api.set_rate(builder, e->rate);
    e->api.set_channels(builder, 2);
    e->api.set_format(builder, P4AA_FORMAT_FLOAT);
    e->api.set_perf(builder, e->mode == 0 ? P4AA_PERF_LOW_LATENCY : P4AA_PERF_NONE);
    if (e->mode != 0 && e->api.set_capacity != NULL) {
        e->api.set_capacity(builder, P4AA_CAPACITY_ASK); /* a request: room to grow the buffer into (a Realme 9 Pro's default is 60 ms, a Galaxy S20+'s 120) */
    }
    e->api.set_data(builder, data, user);
    e->api.set_error(builder, error, user);
    res = e->api.open_stream(builder, &stream);
    e->api.delete_builder(builder);
    if (res != P4AA_OK || stream == NULL) {
        return -1;
    }
    if (e->api.format(stream) != P4AA_FORMAT_FLOAT || e->api.channels(stream) != 2) {
        e->api.close(stream);
        return -1;
    }
    e->stream = stream;
    e->rate = e->api.rate(stream) > 0 ? e->api.rate(stream) : e->rate;
    {
        const int32_t per = e->api.per_callback != NULL ? e->api.per_callback(stream) : 0;
        const int32_t burst = e->api.burst(stream);

        /* a legacy (non-MMAP) stream's "burst" is about its buffer (a third of its capacity: 2730 on a Galaxy S20+ with 8192), not the size of what the device asks for: the
         * size of a data callback, when the stream says it, is the unit; else the burst, but not above 20 ms (what the requests then show raises the sizes) */
        p4snd_aa_policy_init(&e->pol, e->mode, e->rate, per > 0 ? per : p4aa_min(burst > 0 ? burst : e->rate / 50, e->rate / 50), e->api.capacity(stream));
        atomic_store(&e->burst_now, burst);
        atomic_store(&e->per_callback_now, per);
    }
    if (e->force_buffer > 0) {
        e->pol.buffer = e->pol.capacity > 0 ? p4aa_min(e->force_buffer, e->pol.capacity) : e->force_buffer;
    }
    if (e->force_fill > 0) {
        e->pol.fill = p4aa_min(e->force_fill, P4AA_FILL_MAX);
    }
    {
        const int32_t took = e->api.set_buffer(stream, e->pol.buffer);

        atomic_store(&e->buffer_now, took > 0 ? took : e->api.buffer(stream));
    }
    atomic_store(&e->fill, e->pol.fill);
    atomic_store(&e->capacity_now, e->pol.capacity);
    atomic_store(&e->group_now, 0);
    e->last_xruns = e->api.xruns != NULL ? e->api.xruns(stream) : 0;
    if (e->last_xruns < 0) {
        e->last_xruns = 0;
    }
    e->groups = 0;
    e->last_cb_ns = 0;
    e->group_frames = 0;
    return 0;
}

#endif
