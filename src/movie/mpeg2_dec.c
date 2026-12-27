/* mpeg2_dec: MPEG-2 video decode on libavcodec. See mpeg2_dec.h. */
#include "mpeg2_dec.h"

#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The decode thread uses SDL's thread, mutex and condition, as the port's other workers do (src/platform/files/io_worker.c). With VitaSDK's
 * pthread condition variable instead, the decode thread missed its wakeup at the first picture in 4 of 8 Vita3K boots. SDL creates
 * the thread itself. */
#define SDL_BeginThreadFunction NULL
#define SDL_EndThreadFunction NULL
#include <SDL3/SDL.h>

#include "p4pc/os.h"
#include "../platform/config/p4cfg.h"
#include "comb.h"
#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#include "../platform/vita/memory_vita.h"
#endif

/* Pictures the decode thread keeps ready ahead of the player (about 430 KiB each at 640x448). */
#define AHEAD 8
/* The decode thread logs its decode times every this many pictures, and for the whole movie when it closes. */
#define LOG_EVERY 300

typedef struct {
    uint8_t *data;          /* NULL: the end of the stream (p4mpeg2_flush) */
    int size;
    int64_t pts;
} Chunk;

struct P4Mpeg2 {
    const AVCodec *codec;
    AVCodecContext *ctx;
    AVCodecParserContext *parser;
    AVPacket *pkt;
    AVFrame *scratch;
    int comb;               /* movie.comb: take the combs out of the pictures (comb.h) */
    AVFrame *before;        /* the last picture decoded, as it was decoded */
    P4CombKind before_kind;
    int nweave, nfill;      /* pictures cleaned, for the log at close */
    AVFrame **queue;        /* decoded frames waiting for receive, oldest first */
    int qlen, qcap;
    struct SwsContext *sws;
    int sws_w, sws_h;
    uint8_t *lin;           /* linear RGBA scratch for the IPU layout conversion */
    size_t lin_cap;
    AVFrame *held;          /* the frame last handed out (its planes stay valid until the next receive) */
    /* The decode thread (movie.thread): p4mpeg2_feed and p4mpeg2_flush queue their bytes for it and return, and it decodes them into
     * `queue`. `lock` guards the chunks, the queue and the flags; the thread alone touches the parser and the codec context while it runs. */
    int threaded;
    SDL_Thread *thread;
    SDL_Mutex *lock;
    SDL_Condition *cond;
    Chunk *chunks;
    int nchunks, chunks_cap;
    int busy;               /* the thread is decoding a chunk it took */
    size_t chunk_bytes, chunk_peak; /* stream bytes queued for the thread, now and at most (the log at close) */
    int quit, failed;
    int claiming;           /* a caller waits for the codec (claim_codec): the thread finishes its chunk without waiting for room */
    AVRational framerate;   /* the codec's, as of the last queued picture */
    uint64_t *decode_ns;    /* time to decode each picture, for the log at close */
    int ndecode, decode_cap;
};

/* ---- The frame pool: the decode thread's pictures live outside newlib's heap -------------------------------------------------------------
 * A movie used to take its pictures from FFmpeg's own buffer pool in newlib's heap: about 4.8 MiB that came and went with each movie and
 * pushed the heap to 19.9 of 20 MiB on rooftop's 4/9 movie. With the decode thread the pictures alive at once are bounded: AHEAD queued,
 * the one p4mpeg2_receive handed out, the one mwply.c holds on screen, the decoder's three (forward and backward reference, the picture
 * being decoded), one more for a picture that completes two (wait_for_room asks before each), and the picture before that comb.c compares with. So the pool is POOL_SLOTS slots of the largest picture the game
 * plays (640x448, docs/platform/movies.md), taken once at the first movie and kept: one block, no churn, no fragmentation. A picture that
 * does not fit, or a full pool, is a bug in that count: the line says so and the movie stops (the game goes on, as with a broken movie). */
#define POOL_W 640
#define POOL_H 448
#define POOL_SLOTS (AHEAD + 7)
#define POOL_ALIGN 64   /* plane and row alignment: libavcodec asks for at most 64 (STRIDE_ALIGN with AVX-512) */
#define POOL_PAD 64     /* bytes after each plane that SIMD loops may read past the last row */

typedef struct {
    uint8_t *base;
    size_t slot_size;
    unsigned char used[POOL_SLOTS];
    int in_use, peak;
    SDL_Mutex *lock;      /* the decode thread takes slots, the game thread gives them back (av_frame_free) */
} FramePool;

static FramePool g_pool;

static size_t align_up(size_t v, size_t a) { return (v + a - 1) / a * a; }

/* Plane strides and offsets of a w x h (already aligned) 4:2:0 picture in a slot. Returns the bytes it takes. */
static size_t pool_layout(int w, int h, int stride[3], size_t off[3]) {
    stride[0] = (int)align_up((size_t)w, POOL_ALIGN);
    stride[1] = stride[2] = (int)align_up((size_t)(w + 1) / 2, POOL_ALIGN);
    off[0] = 0;
    off[1] = align_up(off[0] + (size_t)stride[0] * h + POOL_PAD, POOL_ALIGN);
    off[2] = align_up(off[1] + (size_t)stride[1] * ((h + 1) / 2) + POOL_PAD, POOL_ALIGN);
    return off[2] + (size_t)stride[2] * ((h + 1) / 2) + POOL_PAD;
}

static int pool_init(void) {
    if (g_pool.base) return 0;
    int stride[3];
    size_t off[3];
    const size_t slot = align_up(pool_layout(POOL_W, POOL_H, stride, off), POOL_ALIGN);
    const size_t total = align_up(slot * POOL_SLOTS, 4096);
    g_pool.lock = SDL_CreateMutex();
    if (!g_pool.lock) return -1;
#ifdef __vita__
    const SceUID block = sceKernelAllocMemBlock("p4 movie frames", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, total, NULL);
    void *base = NULL;
    if (block < 0 || sceKernelGetMemBlockBase(block, &base) < 0) {
        fprintf(stderr, "p4mpeg2: frame pool: no %zu KiB memblock (0x%08x): movies cannot play\n", total / 1024, (unsigned)block);
        SDL_DestroyMutex(g_pool.lock);
        g_pool.lock = NULL;
        return -1;
    }
    g_pool.base = base;
#else
    g_pool.base = av_malloc(total);
    if (!g_pool.base) {
        SDL_DestroyMutex(g_pool.lock);
        g_pool.lock = NULL;
        return -1;
    }
#endif
    g_pool.slot_size = slot;
    fprintf(stderr, "p4mpeg2: frame pool: %d slots of %zu KiB (%dx%d 4:2:0), %zu KiB\n", POOL_SLOTS, slot / 1024, POOL_W, POOL_H, total / 1024);
    return 0;
}

static void pool_put(void *opaque, uint8_t *data) {
    (void)data;
    const int i = (int)(intptr_t)opaque;
    SDL_LockMutex(g_pool.lock);
    g_pool.used[i] = 0;
    g_pool.in_use--;
    SDL_UnlockMutex(g_pool.lock);
}

static int pool_get_buffer(AVCodecContext *ctx, AVFrame *f, int flags) {
    (void)flags;
    if (f->format != AV_PIX_FMT_YUV420P) {
        fprintf(stderr, "p4mpeg2: frame pool: picture format %s, the pool holds yuv420p: the movie stops\n", av_get_pix_fmt_name(f->format));
        return AVERROR(EINVAL);
    }
    int w = f->width, h = f->height, align[AV_NUM_DATA_POINTERS];
    avcodec_align_dimensions2(ctx, &w, &h, align);
    int stride[3];
    size_t off[3];
    const size_t need = pool_layout(w, h, stride, off);
    if (need > g_pool.slot_size) {
        fprintf(stderr, "p4mpeg2: frame pool: a %dx%d picture needs %zu bytes, a slot holds %zu (POOL_W x POOL_H): the movie stops\n", f->width,
                f->height, need, g_pool.slot_size);
        return AVERROR(EINVAL);
    }
    int slot = -1;
    SDL_LockMutex(g_pool.lock);
    for (int i = 0; i < POOL_SLOTS && slot < 0; i++)
        if (!g_pool.used[i]) slot = i;
    if (slot >= 0) {
        g_pool.used[slot] = 1;
        if (++g_pool.in_use > g_pool.peak) g_pool.peak = g_pool.in_use;
    }
    SDL_UnlockMutex(g_pool.lock);
    if (slot < 0) {
        fprintf(stderr, "p4mpeg2: frame pool: all %d slots in use (POOL_SLOTS): the movie stops\n", POOL_SLOTS);
        return AVERROR(ENOMEM);
    }
    uint8_t *const base = g_pool.base + (size_t)slot * g_pool.slot_size;
    f->buf[0] = av_buffer_create(base, (size_t)g_pool.slot_size, pool_put, (void *)(intptr_t)slot, 0);
    if (!f->buf[0]) {
        pool_put((void *)(intptr_t)slot, base);
        return AVERROR(ENOMEM);
    }
    for (int i = 0; i < 3; i++) {
        f->data[i] = base + off[i];
        f->linesize[i] = stride[i];
    }
    return 0;
}

static int enqueue(P4Mpeg2 *d, AVFrame *f) {
    if (d->qlen == d->qcap) {
        int ncap = d->qcap ? d->qcap * 2 : 8;
        AVFrame **nq = realloc(d->queue, ncap * sizeof *nq);
        if (!nq) return -1;
        d->queue = nq;
        d->qcap = ncap;
    }
    AVFrame *c = av_frame_alloc();
    if (!c) return -1;
    av_frame_move_ref(c, f);
    d->queue[d->qlen++] = c;
    return 0;
}

static int queue_picture(P4Mpeg2 *d, AVFrame *f) {
    if (!d->threaded) return enqueue(d, f);
    SDL_LockMutex(d->lock);
    int r = enqueue(d, f);
    d->framerate = d->ctx->framerate;
    SDL_BroadcastCondition(d->cond);
    SDL_UnlockMutex(d->lock);
    return r;
}

static P4CombPicture comb_picture(const AVFrame *f) {
    return (P4CombPicture){f->width, f->height, {f->data[0], f->data[1], f->data[2]}, {f->linesize[0], f->linesize[1], f->linesize[2]}};
}

/* A picture for the cleaned copy of f: later pictures are predicted from f itself, so it stays as it was decoded. NULL when out of memory. */
static AVFrame *comb_copy(P4Mpeg2 *d, const AVFrame *f) {
    AVFrame *c = av_frame_alloc();
    if (!c) return NULL;
    c->format = f->format;
    c->width = f->width;
    c->height = f->height;
    if (av_frame_copy_props(c, f) < 0 || d->ctx->get_buffer2(d->ctx, c, 0) < 0) av_frame_free(&c);
    return c;
}

/* Takes the combs out of the picture in d->scratch. A picture without combs is not touched. */
static int clean_combs(P4Mpeg2 *d) {
    AVFrame *f = d->scratch, *const before = d->before;
    P4CombKind kind = P4COMB_NONE;

    if (f->format != AV_PIX_FMT_YUV420P) return 0;
    const P4CombPicture now = comb_picture(f), last = comb_picture(before);
    AVFrame *cleaned = NULL;
    if (before->buf[0] && last.width == now.width && last.height == now.height) kind = p4comb_test(&now, &last);
    if (kind != P4COMB_NONE) {
        cleaned = comb_copy(d, f);
        if (!cleaned) return -1;
        const P4CombPicture out = comb_picture(cleaned);
        p4comb_clean(&now, &last, d->before_kind != P4COMB_NONE, kind, &out);
        d->nweave += kind == P4COMB_WEAVE;
        d->nfill += kind == P4COMB_FILL;
    }
    d->before_kind = kind;
    av_frame_unref(before);
    if (!cleaned) return av_frame_ref(before, f);
    av_frame_move_ref(before, f);
    av_frame_move_ref(f, cleaned);
    av_frame_free(&cleaned);
    return 0;
}

/* Pulls every ready frame out of the decoder into the queue. */
static int drain(P4Mpeg2 *d) {
    for (;;) {
        int r = avcodec_receive_frame(d->ctx, d->scratch);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return 0;
        if (r < 0) return -1;
        if (d->comb && clean_combs(d) < 0) return -1;
        if (queue_picture(d, d->scratch) < 0) return -1;
    }
}

static int cmp_u64(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

/* One log line with the decode time per picture (median, p95, max) of `n` pictures, for hardware runs. Sorts `ns`. */
static void log_decode_times(const char *what, uint64_t *ns, int n) {
    qsort(ns, n, sizeof *ns, cmp_u64);
    fprintf(stderr, "p4mpeg2: decode thread: %s %d pictures, median %.2f ms, p95 %.2f ms, max %.2f ms\n", what, n, ns[n / 2] / 1e6,
            ns[(n * 95) / 100] / 1e6, ns[n - 1] / 1e6);
}

/* The decode thread's wait before each picture. A chunk of a film's plain white or black holds dozens of pictures of a few bytes each: decoded at one
 * go they took every slot of the pool, and the film under the credits stopped after 23. Returns -1 when the movie is closing. */
static int wait_for_room(P4Mpeg2 *d) {
    SDL_LockMutex(d->lock);
    while (!d->quit && !d->claiming && d->qlen >= AHEAD) SDL_WaitCondition(d->cond, d->lock);
    const int quit = d->quit;
    SDL_UnlockMutex(d->lock);
    return quit ? -1 : 0;
}

/* Sends one parsed picture to the codec and queues what comes out. The decode thread times it. */
static int decode_packet(P4Mpeg2 *d) {
    if (d->threaded && wait_for_room(d) < 0) return -1;
    const uint64_t start = d->threaded ? p4_os_now_ns() : 0;
    int r = avcodec_send_packet(d->ctx, d->pkt);
    if (r < 0 && r != AVERROR(EAGAIN)) return -1;
    if (drain(d) < 0) return -1;
    if (d->threaded) {
        if (d->ndecode == d->decode_cap) {
            int ncap = d->decode_cap ? d->decode_cap * 2 : 1024;
            uint64_t *n = realloc(d->decode_ns, ncap * sizeof *n);
            if (!n) return 0;
            d->decode_ns = n;
            d->decode_cap = ncap;
        }
        d->decode_ns[d->ndecode++] = p4_os_now_ns() - start;
        if (d->ndecode % LOG_EVERY == 0) {
            uint64_t last[LOG_EVERY];

            memcpy(last, d->decode_ns + d->ndecode - LOG_EVERY, sizeof last);
            log_decode_times("last", last, LOG_EVERY);
        }
    }
    return 0;
}

static int feed_now(P4Mpeg2 *d, const uint8_t *data, int size, int64_t pts) {
    int64_t ts = pts == INT64_MIN ? AV_NOPTS_VALUE : pts;
    while (size > 0) {
        uint8_t *out = NULL;
        int outsize = 0;
        int used = av_parser_parse2(d->parser, d->ctx, &out, &outsize, data, size, ts, AV_NOPTS_VALUE, 0);
        if (used < 0) return -1;
        data += used;
        size -= used;
        ts = AV_NOPTS_VALUE;   /* the timestamp belongs to the first picture start in this PES only */
        if (outsize > 0) {
            d->pkt->data = out;
            d->pkt->size = outsize;
            d->pkt->pts = d->parser->pts;
            d->pkt->dts = d->parser->dts;
            if (decode_packet(d) < 0) return -1;
        } else if (used == 0) {
            break;
        }
    }
    return 0;
}

static int flush_now(P4Mpeg2 *d) {
    uint8_t *out = NULL;
    int outsize = 0;
    av_parser_parse2(d->parser, d->ctx, &out, &outsize, NULL, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
    if (outsize > 0) {
        d->pkt->data = out;
        d->pkt->size = outsize;
        d->pkt->pts = d->parser->pts;
        d->pkt->dts = d->parser->dts;
        if (avcodec_send_packet(d->ctx, d->pkt) < 0) return -1;
        if (drain(d) < 0) return -1;
    }
    avcodec_send_packet(d->ctx, NULL);
    return drain(d);
}

/* The decode thread: takes the queued chunks in order and decodes them, staying at most AHEAD pictures ahead of p4mpeg2_receive. It never
 * drops a picture: the player decides which ones it shows. */
static int decode_thread(void *arg) {
    P4Mpeg2 *d = arg;

    SDL_LockMutex(d->lock);
    for (;;) {
        while (!d->quit && (d->nchunks == 0 || d->qlen >= AHEAD || d->busy)) SDL_WaitCondition(d->cond, d->lock);
        if (d->quit) break;
        Chunk c = d->chunks[0];
        memmove(d->chunks, d->chunks + 1, (--d->nchunks) * sizeof *d->chunks);
        d->chunk_bytes -= c.data ? (size_t)c.size : 0;
        d->busy = 1;
        const int failed = d->failed;
        SDL_UnlockMutex(d->lock);
        int r = failed ? 0 : c.data ? feed_now(d, c.data, c.size, c.pts) : flush_now(d);
        free(c.data);
        SDL_LockMutex(d->lock);
        if (r < 0) d->failed = 1;
        d->busy = 0;
        SDL_BroadcastCondition(d->cond);
    }
    SDL_UnlockMutex(d->lock);
    return 0;
}

/* Queues a chunk for the decode thread; data NULL is the end of the stream. Returns 0, or -1 when out of memory or decoding failed. */
static int push_chunk(P4Mpeg2 *d, const uint8_t *data, int size, int64_t pts) {
    Chunk c = {NULL, size, pts};

    if (data) {
        c.data = malloc(size > 0 ? size : 1);
        if (!c.data) return -1;
        memcpy(c.data, data, size);
    }
    SDL_LockMutex(d->lock);
    if (d->nchunks == d->chunks_cap) {
        int ncap = d->chunks_cap ? d->chunks_cap * 2 : 64;
        Chunk *n = realloc(d->chunks, ncap * sizeof *n);
        if (!n) {
            SDL_UnlockMutex(d->lock);
            free(c.data);
            return -1;
        }
        d->chunks = n;
        d->chunks_cap = ncap;
    }
    d->chunks[d->nchunks++] = c;
    d->chunk_bytes += c.data ? (size_t)size : 0;
    if (d->chunk_bytes > d->chunk_peak) d->chunk_peak = d->chunk_bytes;
    const int failed = d->failed;
    SDL_BroadcastCondition(d->cond);
    SDL_UnlockMutex(d->lock);
    return failed ? -1 : 0;
}

/* Waits (lock held) until a picture is queued or the decode thread has nothing left to decode. */
static void wait_picture_locked(P4Mpeg2 *d) {
    while (d->qlen == 0 && !d->failed && (d->nchunks > 0 || d->busy)) SDL_WaitCondition(d->cond, d->lock);
}

/* The calls that use the codec context on the caller's thread (sfmpvp.c's unit path, reset) claim it from the decode thread first and give it
 * back after. Dropping discards the chunks the thread has not started on. */
static void claim_codec(P4Mpeg2 *d, int drop) {
    if (!d->threaded) return;
    SDL_LockMutex(d->lock);
    if (drop) {
        for (int i = 0; i < d->nchunks; i++) free(d->chunks[i].data);
        d->nchunks = 0;
    }
    d->claiming = 1;
    SDL_BroadcastCondition(d->cond);
    while (d->busy) SDL_WaitCondition(d->cond, d->lock);
    d->claiming = 0;
    d->busy = 1;
    SDL_UnlockMutex(d->lock);
}

static void release_codec(P4Mpeg2 *d) {
    if (!d->threaded) return;
    SDL_LockMutex(d->lock);
    d->busy = 0;
    SDL_BroadcastCondition(d->cond);
    SDL_UnlockMutex(d->lock);
}

P4Mpeg2 *p4mpeg2_open(void) {
    if (p4cfg_int("movie.skip", 0)) {
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "p4mpeg2: movies are skipped (movie.skip / P4PC_MOVIE_SKIP)\n");
        }
        return NULL;
    }
    P4Mpeg2 *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->codec = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
    if (!d->codec) goto fail;
    d->ctx = avcodec_alloc_context3(d->codec);
    d->parser = av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
    d->pkt = av_packet_alloc();
    d->scratch = av_frame_alloc();
    d->before = av_frame_alloc();
    if (!d->ctx || !d->parser || !d->pkt || !d->scratch || !d->before) goto fail;
    d->ctx->thread_count = 1;
    d->ctx->pkt_timebase = (AVRational){1, 90000};
#ifdef __vita__
    const int comb_default = 1;     /* the panel shows both fields of a picture at once */
    const int thread_default = 1;   /* the Vita decodes slower than a frame on the game thread; it has three cores */
#else
    const int comb_default = 0;     /* pictures stay byte for byte what the film holds */
    const int thread_default = 0;
#endif
    d->comb = p4cfg_int("movie.comb", comb_default);
    const int threaded = p4cfg_int("movie.thread", thread_default);
    /* Only the decode thread bounds the pictures alive at once (AHEAD); the caller's-thread path keeps FFmpeg's own buffers. */
    if (threaded) {
        if (pool_init() < 0) goto fail;
        d->ctx->get_buffer2 = pool_get_buffer;
    }
    if (avcodec_open2(d->ctx, d->codec, NULL) < 0) goto fail;
    if (threaded) {
        /* An explicit stack: SDL gives a Vita thread 64 KiB. */
        const SDL_PropertiesID props = SDL_CreateProperties();

        d->lock = SDL_CreateMutex();
        d->cond = SDL_CreateCondition();
        d->threaded = 1;
        if (props != 0 && d->lock != NULL && d->cond != NULL && SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)decode_thread) &&
            SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, d) && SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, "p4 movie decode") &&
            SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 512 * 1024)) {
            d->thread = SDL_CreateThreadWithProperties(props);
        }
        SDL_DestroyProperties(props);
        if (d->thread == NULL) {
            fprintf(stderr, "p4mpeg2: no decode thread (%s): decoding on the caller's\n", SDL_GetError());
            SDL_DestroyCondition(d->cond);
            SDL_DestroyMutex(d->lock);
            d->threaded = 0;
        }
    }
    return d;
fail:
    p4mpeg2_close(d);
    return NULL;
}

void p4mpeg2_close(P4Mpeg2 *d) {
    if (!d) return;
#ifdef __vita__
    p3vita_memory_mark("movie closing");
#endif
    if (d->threaded) {
        SDL_LockMutex(d->lock);
        d->quit = 1;
        SDL_BroadcastCondition(d->cond);
        SDL_UnlockMutex(d->lock);
        SDL_WaitThread(d->thread, NULL);
        for (int i = 0; i < d->nchunks; i++) free(d->chunks[i].data);
        free(d->chunks);
        SDL_DestroyCondition(d->cond);
        SDL_DestroyMutex(d->lock);
        if (d->ndecode > 0) log_decode_times("movie", d->decode_ns, d->ndecode);
        free(d->decode_ns);
        fprintf(stderr, "p4mpeg2: frame pool: peak %d of %d slots; stream bytes queued for the decode thread: peak %zu KiB\n", g_pool.peak, POOL_SLOTS,
                d->chunk_peak / 1024);
    }
    for (int i = 0; i < d->qlen; i++) av_frame_free(&d->queue[i]);
    free(d->queue);
    av_frame_free(&d->held);
    sws_freeContext(d->sws);
    free(d->lin);
    if (d->comb) fprintf(stderr, "p4mpeg2: combed pictures: %d completed by the picture before, %d filled\n", d->nweave, d->nfill);
    av_frame_free(&d->scratch);
    av_frame_free(&d->before);
    av_packet_free(&d->pkt);
    if (d->parser) av_parser_close(d->parser);
    avcodec_free_context(&d->ctx);
    free(d);
#ifdef __vita__
    p3vita_memory_mark("movie closed");
#endif
}

int p4mpeg2_feed(P4Mpeg2 *d, const uint8_t *data, int size, int64_t pts) {
    if (d->threaded) return size > 0 ? push_chunk(d, data, size, pts) : 0;
    return feed_now(d, data, size, pts);
}

int p4mpeg2_flush(P4Mpeg2 *d) {
    if (d->threaded) return push_chunk(d, NULL, 0, 0);
    return flush_now(d);
}

int p4mpeg2_receive(P4Mpeg2 *d, P4Mpeg2Frame *o) {
    if (d->threaded) {
        SDL_LockMutex(d->lock);
        wait_picture_locked(d);
        const int have = d->qlen > 0;
        SDL_UnlockMutex(d->lock);
        if (!have) return 0;
    } else if (d->qlen == 0) {
        return 0;
    }
    av_frame_free(&d->held);
    if (d->threaded) SDL_LockMutex(d->lock);
    d->held = d->queue[0];
    memmove(d->queue, d->queue + 1, (--d->qlen) * sizeof *d->queue);
    if (d->threaded) {
        SDL_BroadcastCondition(d->cond);
        SDL_UnlockMutex(d->lock);
    }
    const AVFrame *f = d->held;
    o->width = f->width;
    o->height = f->height;
    for (int i = 0; i < 3; i++) {
        o->plane[i] = f->data[i];
        o->stride[i] = f->linesize[i];
    }
    o->interlaced = !!(f->flags & AV_FRAME_FLAG_INTERLACED);
    o->top_field_first = !!(f->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST);
    o->repeat_pict = f->repeat_pict;
    o->pict_type = f->pict_type;
    o->pts = f->pts == AV_NOPTS_VALUE ? INT64_MIN : f->pts;
    o->color_range = f->color_range == AVCOL_RANGE_JPEG ? 2 : f->color_range == AVCOL_RANGE_MPEG ? 1 : 0;
    o->colorspace = f->colorspace;
    o->av = (void *)f;
    return 1;
}

void p4mpeg2_frame_rate(P4Mpeg2 *d, int *num, int *den) {
    if (d->threaded) {
        SDL_LockMutex(d->lock);
        *num = d->framerate.num;
        *den = d->framerate.den;
        SDL_UnlockMutex(d->lock);
        return;
    }
    *num = d->ctx->framerate.num;
    *den = d->ctx->framerate.den;
}

int p4mpeg2_to_rgba(const P4Mpeg2Frame *f, uint8_t *rgba) {
    struct SwsContext *sws = sws_getContext(f->width, f->height, AV_PIX_FMT_YUV420P, f->width, f->height,
                                            AV_PIX_FMT_RGBA, SWS_BILINEAR, NULL, NULL, NULL);
    if (!sws) return -1;
    int src_full = f->color_range == 2;
    sws_setColorspaceDetails(sws, sws_getCoefficients(SWS_CS_ITU601), src_full, sws_getCoefficients(SWS_CS_ITU601), 1,
                             0, 1 << 16, 1 << 16);
    uint8_t *dst[4] = {rgba, NULL, NULL, NULL};
    int dst_stride[4] = {f->width * 4, 0, 0, 0};
    const uint8_t *src[4] = {f->plane[0], f->plane[1], f->plane[2], NULL};
    int src_stride[4] = {f->stride[0], f->stride[1], f->stride[2], 0};
    int r = sws_scale(sws, src, src_stride, 0, f->height, dst, dst_stride);
    sws_freeContext(sws);
    return r == f->height ? 0 : -1;
}

static int send_unit_now(P4Mpeg2 *d, const uint8_t *data, int size) {
    /* The decoder reads past the end by up to AV_INPUT_BUFFER_PADDING_SIZE: copy into a padded packet. */
    if (av_new_packet(d->pkt, size) < 0) return -1;
    memcpy(d->pkt->data, data, size);
    int r = avcodec_send_packet(d->ctx, d->pkt);
    av_packet_unref(d->pkt);
    if (r < 0 && r != AVERROR(EAGAIN)) return -1;
    return drain(d);
}

int p4mpeg2_send_unit(P4Mpeg2 *d, const uint8_t *data, int size) {
    claim_codec(d, 0);
    int r = send_unit_now(d, data, size);
    release_codec(d);
    return r;
}

int p4mpeg2_end_sequence(P4Mpeg2 *d) {
    claim_codec(d, 0);
    avcodec_send_packet(d->ctx, NULL);
    int r = drain(d);
    avcodec_flush_buffers(d->ctx);
    av_frame_unref(d->before);
    release_codec(d);
    return r;
}

void p4mpeg2_reset(P4Mpeg2 *d) {
    claim_codec(d, 1);
    if (d->threaded) SDL_LockMutex(d->lock);
    for (int i = 0; i < d->qlen; i++) av_frame_free(&d->queue[i]);
    d->qlen = 0;
    d->failed = 0;
    if (d->threaded) SDL_UnlockMutex(d->lock);
    av_frame_free(&d->held);
    avcodec_flush_buffers(d->ctx);
    av_frame_unref(d->before);
    release_codec(d);
}

int p4mpeg2_pending(P4Mpeg2 *d) {
    if (!d->threaded) return d->qlen;
    SDL_LockMutex(d->lock);
    wait_picture_locked(d);
    const int n = d->qlen;
    SDL_UnlockMutex(d->lock);
    return n;
}

/* Source sample clamped to the frame, so partial edge macroblocks repeat the last row/column. */
static inline int clampi(int v, int hi) { return v < 0 ? 0 : v > hi ? hi : v; }

int p4mpeg2_to_ipu_rgb32(P4Mpeg2 *d, const P4Mpeg2Frame *f, uint8_t *dst) {
    const int cols = (f->width + 15) / 16, rows = (f->height + 15) / 16;
    const size_t fb = (size_t)f->width * f->height * 4;
    if (fb > d->lin_cap) {
        uint8_t *n = realloc(d->lin, fb);
        if (!n) return -1;
        d->lin = n;
        d->lin_cap = fb;
    }
    uint8_t *tmp = d->lin;
    d->sws = sws_getCachedContext(d->sws, f->width, f->height, AV_PIX_FMT_YUV420P, f->width, f->height,
                                  AV_PIX_FMT_RGBA, SWS_POINT, NULL, NULL, NULL);
    if (!d->sws) return -1;
    /* IPU CSC: ITU-R BT.601, limited range YCbCr in, full range RGB out, chroma replicated. */
    sws_setColorspaceDetails(d->sws, sws_getCoefficients(SWS_CS_ITU601), 0, sws_getCoefficients(SWS_CS_ITU601), 1, 0,
                             1 << 16, 1 << 16);
    uint8_t *sdst[4] = {tmp, NULL, NULL, NULL};
    int sdst_stride[4] = {f->width * 4, 0, 0, 0};
    const uint8_t *src[4] = {f->plane[0], f->plane[1], f->plane[2], NULL};
    int src_stride[4] = {f->stride[0], f->stride[1], f->stride[2], 0};
    if (sws_scale(d->sws, src, src_stride, 0, f->height, sdst, sdst_stride) != f->height) return -1;
    for (int c = 0; c < cols; c++) {
        for (int r = 0; r < rows; r++) {
            uint8_t *mb = dst + ((size_t)c * rows + r) * 1024;
            for (int y = 0; y < 16; y++) {
                const int sy = clampi(r * 16 + y, f->height - 1);
                const uint8_t *srow = tmp + (size_t)sy * f->width * 4;
                for (int x = 0; x < 16; x++) {
                    const int sx = clampi(c * 16 + x, f->width - 1);
                    uint32_t px;

                    memcpy(&px, srow + (size_t)sx * 4, 4);
                    px = (px & 0x00ffffffu) | 0x80000000u; /* little-endian: byte 3 is the IPU's alpha of 0x80 */
                    memcpy(mb + (y * 16 + x) * 4, &px, 4);
                }
            }
        }
    }
    return 0;
}

int p4mpeg2_frame_hold(const P4Mpeg2Frame *f, P4Mpeg2Frame *out) {
    AVFrame *c = f->av ? av_frame_clone((const AVFrame *)f->av) : NULL;

    if (!c) return -1;
    *out = *f;
    for (int i = 0; i < 3; i++) out->plane[i] = c->data[i];
    out->av = c;
    return 0;
}

void p4mpeg2_frame_release(P4Mpeg2Frame *f) {
    AVFrame *a = (AVFrame *)f->av;

    av_frame_free(&a);
    f->av = NULL;
}

static P4Mpeg2StampFn g_stamp_fn;

void p4mpeg2_set_stamp_resolver(P4Mpeg2StampFn fn) { g_stamp_fn = fn; }

const P4Mpeg2Frame *p4mpeg2_resolve_stamp(const void *image) { return g_stamp_fn ? g_stamp_fn(image) : NULL; }

/* The conversion p4mpeg2_to_ipu_rgb32 runs, into a linear image. The context is kept between frames (one size in a run). */
int p4mpeg2_frame_to_rgba_ipu(const P4Mpeg2Frame *f, uint8_t *dst, int dst_stride) {
    static struct SwsContext *sws;
    static int sw, sh;
    struct SwsContext *n = sws_getCachedContext(sws, f->width, f->height, AV_PIX_FMT_YUV420P, f->width, f->height, AV_PIX_FMT_RGBA,
                                                SWS_POINT, NULL, NULL, NULL);

    if (!n) return -1;
    if (n != sws || sw != f->width || sh != f->height) {
        sws_setColorspaceDetails(n, sws_getCoefficients(SWS_CS_ITU601), 0, sws_getCoefficients(SWS_CS_ITU601), 1, 0, 1 << 16, 1 << 16);
    }
    sws = n;
    sw = f->width;
    sh = f->height;
    uint8_t *sdst[4] = {dst, NULL, NULL, NULL};
    int sdst_stride[4] = {dst_stride, 0, 0, 0};
    const uint8_t *src[4] = {f->plane[0], f->plane[1], f->plane[2], NULL};
    int src_stride[4] = {f->stride[0], f->stride[1], f->stride[2], 0};
    const int r = sws_scale(sws, src, src_stride, 0, f->height, sdst, sdst_stride);
    return r == f->height ? 0 : -1;
}


int p4mpeg2_to_ipu_raw8(const P4Mpeg2Frame *f, uint8_t *dst) {
    const int cols = (f->width + 15) / 16, rows = (f->height + 15) / 16;
    const int cw = (f->width + 1) / 2, ch = (f->height + 1) / 2;
    for (int c = 0; c < cols; c++) {
        for (int r = 0; r < rows; r++) {
            uint8_t *mb = dst + ((size_t)c * rows + r) * 384;
            for (int y = 0; y < 16; y++)
                for (int x = 0; x < 16; x++)
                    mb[y * 16 + x] = f->plane[0][(size_t)clampi(r * 16 + y, f->height - 1) * f->stride[0] +
                                                 clampi(c * 16 + x, f->width - 1)];
            for (int p = 1; p <= 2; p++)
                for (int y = 0; y < 8; y++)
                    for (int x = 0; x < 8; x++)
                        mb[256 + (p - 1) * 64 + y * 8 + x] =
                            f->plane[p][(size_t)clampi(r * 8 + y, ch - 1) * f->stride[p] + clampi(c * 8 + x, cw - 1)];
        }
    }
    return 0;
}
