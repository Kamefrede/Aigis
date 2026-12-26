/* adx_dec: ADX audio decoded with the arithmetic of the retail decoder. See adx_dec.h.
 *
 * Not libavcodec's adpcm_adx, which differs from the PS2 decoder in two places:
 *   - it rounds the two predictor coefficients to the nearest integer, in whatever rounding mode the opening thread is in, where the retail ADX_GetCoefficient
 *     truncates them. At 48 kHz and a 500 Hz cutoff the second one is -3342.58: retail uses -3342, libavcodec in round-to-nearest (always, on 32-bit x86 Linux)
 *     -3343. Every sample is predicted from the two before it, so the whole track comes out more than a percent away;
 *   - it multiplies by the scale word as stored, where the retail decoders use its low 13 bits plus one. */
#include "adx_dec.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "p4pc/profile_trace.h"

#define MAX_CH 2
#define HDR_MIN 16
#define BLOCK 18
#define BLOCK_SAMPLES 32
#define BATCH 16 /* frames decoded between two locks of the queue */

struct P4Adx {
    int c1, c2;             /* predictor coefficients, Q12 */
    int y1[MAX_CH], y2[MAX_CH]; /* the last two samples of each channel, newest first */
    uint8_t *in;            /* bytes not yet consumed */
    int in_len, in_cap;
    int header_done;
    int hdr_size;
    int channels, rate;
    int16_t *pcm;           /* interleaved FIFO */
    int pcm_frames, pcm_cap; /* sample frames */
    pthread_mutex_t lock;   /* the queue is read by the audio device thread */
    int64_t total;          /* sample frames decoded so far */
    int limit;              /* most sample frames kept; the oldest go first (0: unlimited) */
};

P4Adx *p4adx_open(void) {
    P4Adx *a = calloc(1, sizeof(P4Adx));
    if (a) pthread_mutex_init(&a->lock, NULL);
    return a;
}

void p4adx_set_limit(P4Adx *a, int frames) { a->limit = frames; }

void p4adx_close(P4Adx *a) {
    if (!a) return;
    free(a->in);
    free(a->pcm);
    pthread_mutex_destroy(&a->lock);
    free(a);
}

int p4adx_sample_rate(const P4Adx *a) { return a->header_done ? a->rate : 0; }
int p4adx_channels(const P4Adx *a) { return a->header_done ? a->channels : 0; }
int p4adx_available(P4Adx *a) {
    pthread_mutex_lock(&a->lock);
    int n = a->pcm_frames;
    pthread_mutex_unlock(&a->lock);
    return n;
}
int64_t p4adx_total(P4Adx *a) {
    pthread_mutex_lock(&a->lock);
    int64_t n = a->total;
    pthread_mutex_unlock(&a->lock);
    return n;
}

static int be16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
static int be32(const uint8_t *p) { return (int)(((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]); }

/* x as the EE keeps a single: cut toward zero (add, subtract, multiply, float conversions) or to the nearest (div.s, sqrt.s). On the bits of the double, so that
 * neither depends on the calling thread's rounding mode (the game thread runs in round toward zero) nor on the host's libm conversions. */
static double single_bits(double x, uint64_t round) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    u = (u + round) & ~(uint64_t)0x1fffffff;
    memcpy(&x, &u, sizeof x);
    return x;
}
static double cut(double x) { return single_bits(x, 0); }
static double nearest(double x) { return single_bits(x, (uint64_t)1 << 28); }

/* Retail ADX_GetCoefficient (src/cri): with a = sqrt(2) - cos(2 pi cutoff / rate) and k = sqrt(2) - 1, b = (a - sqrt((a + k)(a - k))) / k,
 * c1 = 2b and c2 = -b^2 in Q12, both truncated toward zero, in single precision. */
static void coefficients(int cutoff, int rate, int *c1, int *c2) {
    const double root2 = nearest(1.4142135623730951);
    const double angle = nearest(cut(cutoff * 0x1.921fb4p+2) / cut(rate));
    const double a = cut(root2 - nearest(cos(angle)));
    const double k = cut(root2 - 1.0);
    const double b = nearest(cut(a - nearest(sqrt(cut(cut(a + k) * cut(a - k))))) / k);
    *c1 = (int16_t)(int)cut(cut(b + b) * 4096.0);
    *c2 = (int16_t)(int)cut(cut(-b * b) * 4096.0);
}

static int clip16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* One frame of one channel (a scale word, 32 signed nibbles, high one first) into every `stride`-th sample of out. */
static void decode_block(P4Adx *a, int c, const uint8_t *in, int16_t *out, int stride) {
    const int scale = (be16(in) & 0x1fff) + 1, c1 = a->c1, c2 = a->c2;
    int y1 = a->y1[c], y2 = a->y2[c];
    for (const uint8_t *p = in + 2; p < in + BLOCK; p++, out += 2 * stride) {
        const int high = ((*p >> 4) ^ 8) - 8, low = ((*p & 15) ^ 8) - 8;
        y2 = clip16(high * scale + ((c1 * y1 + c2 * y2) >> 12));
        out[0] = (int16_t)y2;
        y1 = clip16(low * scale + ((c1 * y2 + c2 * y1) >> 12));
        out[stride] = (int16_t)y1;
    }
    a->y1[c] = y1;
    a->y2[c] = y2;
}

static int queue_locked(P4Adx *a, const int16_t *pcm, int samples) {
    const int ch = a->channels;
    if (a->pcm_frames + samples > a->pcm_cap) {
        int ncap = (a->pcm_frames + samples) * 2 + 4096;
        int16_t *np = realloc(a->pcm, (size_t)ncap * ch * sizeof *np);
        if (!np) return -1;
        a->pcm = np;
        a->pcm_cap = ncap;
    }
    memcpy(a->pcm + (size_t)a->pcm_frames * ch, pcm, (size_t)samples * ch * sizeof *pcm);
    a->pcm_frames += samples;
    a->total += samples;
    if (a->limit > 0 && a->pcm_frames > a->limit * 2) {
        /* Nobody is pulling: forget the oldest half so the queue stays bounded. */
        int drop = a->pcm_frames - a->limit;
        memmove(a->pcm, a->pcm + (size_t)drop * ch, (size_t)(a->pcm_frames - drop) * ch * sizeof *a->pcm);
        a->pcm_frames -= drop;
    }
    return 0;
}

/* Decodes n whole frames (one block per channel each) into the queue. Not under the lock: the audio device thread waits for it. */
static int store(P4Adx *a, const uint8_t *in, int n) {
    int16_t pcm[BATCH * BLOCK_SAMPLES * MAX_CH];
    const int ch = a->channels;
    int rc = 0;
    while (n > 0) {
        const int batch = n < BATCH ? n : BATCH;
        int16_t *o = pcm;
        for (int i = 0; i < batch; i++, o += BLOCK_SAMPLES * ch)
            for (int c = 0; c < ch; c++, in += BLOCK)
                decode_block(a, c, in, o + c, ch);
        pthread_mutex_lock(&a->lock);
        if (queue_locked(a, pcm, batch * BLOCK_SAMPLES) < 0) rc = -1;
        pthread_mutex_unlock(&a->lock);
        n -= batch;
    }
    return rc;
}

/* A frame whose scale word has bit 15 set (80 01) ends the stream; it is not audio. */
static int is_end(const P4Adx *a, const uint8_t *frame) {
    for (int c = 0; c < a->channels; c++)
        if (frame[c * BLOCK] & 0x80) return 1;
    return 0;
}

int p4adx_feed(P4Adx *a, const uint8_t *data, int size) {
    uint64_t trace_start = p4pc_prof_span_begin();
    if (a->in_len + size > a->in_cap) {
        int ncap = (a->in_len + size) * 2;
        uint8_t *n = realloc(a->in, ncap);
        if (!n) {
            p4pc_prof_span_end(trace_start, "audio.adx.feed", size, -1, (uintptr_t)a, NULL);
            return -1;
        }
        a->in = n;
        a->in_cap = ncap;
    }
    memcpy(a->in + a->in_len, data, size);
    a->in_len += size;
    int pos = 0;
    if (!a->header_done) {
        if (a->in_len < HDR_MIN) {
            p4pc_prof_span_end(trace_start, "audio.adx.feed", size, 0, (uintptr_t)a, NULL);
            return 0;
        }
        if (a->in[0] != 0x80 || a->in[1] != 0x00 || a->in[4] != 3 || a->in[5] != BLOCK || a->in[6] != 4) {
            p4pc_prof_span_end(trace_start, "audio.adx.feed", size, -1, (uintptr_t)a, NULL);
            return -1;
        }
        a->hdr_size = be16(a->in + 2) + 4;
        a->channels = a->in[7];
        a->rate = be32(a->in + 8);
        if (a->channels < 1 || a->channels > MAX_CH || a->rate <= 0 || a->hdr_size > 0x10000) {
            p4pc_prof_span_end(trace_start, "audio.adx.feed", size, -1, (uintptr_t)a, NULL);
            return -1;
        }
        if (a->in_len < a->hdr_size) {
            p4pc_prof_span_end(trace_start, "audio.adx.feed", size, 0, (uintptr_t)a, NULL);
            return 0;
        }
        /* the header ends with the copyright string, after the cutoff at +16 */
        if (a->hdr_size < 24 || memcmp(a->in + a->hdr_size - 6, "(c)CRI", 6) != 0) {
            p4pc_prof_span_end(trace_start, "audio.adx.feed", size, -1, (uintptr_t)a, NULL);
            return -1;
        }
        coefficients(be16(a->in + 16), a->rate, &a->c1, &a->c2);
        a->header_done = 1;
        pos = a->hdr_size;
    }
    const int frame_bytes = BLOCK * a->channels;
    int ret = 0;
    /* Whole frames only, up to the end frame. */
    while (a->in_len - pos >= frame_bytes) {
        const int n = (a->in_len - pos) / frame_bytes;
        int take = 0;
        while (take < n && !is_end(a, a->in + pos + take * frame_bytes)) take++;
        if (take == 0) { pos = a->in_len; break; }
        if (store(a, a->in + pos, take) < 0) ret = -1;
        pos += take * frame_bytes;
    }
    if (pos > 0) {
        memmove(a->in, a->in + pos, a->in_len - pos);
        a->in_len -= pos;
    }
    p4pc_prof_span_end(trace_start, "audio.adx.feed", size, ret, (uintptr_t)a, NULL);
    return ret;
}

int p4adx_pull(P4Adx *a, int16_t *dst, int max_frames) {
    uint64_t trace_start = p4pc_prof_span_begin();
    pthread_mutex_lock(&a->lock);
    int n = a->pcm_frames < max_frames ? a->pcm_frames : max_frames;
    if (n <= 0) {
        pthread_mutex_unlock(&a->lock);
        p4pc_prof_span_end(trace_start, "audio.adx.pull", max_frames, 0, (uintptr_t)a, NULL);
        return 0;
    }
    memcpy(dst, a->pcm, (size_t)n * a->channels * sizeof *dst);
    a->pcm_frames -= n;
    memmove(a->pcm, a->pcm + (size_t)n * a->channels, (size_t)a->pcm_frames * a->channels * sizeof *a->pcm);
    pthread_mutex_unlock(&a->lock);
    p4pc_prof_span_end(trace_start, "audio.adx.pull", max_frames, n, (uintptr_t)a, NULL);
    return n;
}
