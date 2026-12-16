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
 * pthread condition variable instead, the decode thread missed its wakeup at the first picture in 4 of 8 Vita3K boots (#49). SDL creates
 * the thread itself. */
#define SDL_BeginThreadFunction NULL
#define SDL_EndThreadFunction NULL
#include <SDL3/SDL.h>

#include "p4pc/os.h"
#include "../platform/config/p4cfg.h"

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
    int quit, failed;
    AVRational framerate;   /* the codec's, as of the last queued picture */
    uint64_t *decode_ns;    /* time to decode each picture, for the log at close */
    int ndecode, decode_cap;
};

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

/* Pulls every ready frame out of the decoder into the queue. */
static int drain(P4Mpeg2 *d) {
    for (;;) {
        int r = avcodec_receive_frame(d->ctx, d->scratch);
        if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return 0;
        if (r < 0) return -1;
        if (queue_picture(d, d->scratch) < 0) return -1;
    }
}

static int cmp_u64(const void *a, const void *b) {
    const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

/* One log line with the decode time per picture (median, p95, max) of `n` pictures, for hardware runs (#49). Sorts `ns`. */
static void log_decode_times(const char *what, uint64_t *ns, int n) {
    qsort(ns, n, sizeof *ns, cmp_u64);
    fprintf(stderr, "p4mpeg2: decode thread: %s %d pictures, median %.2f ms, p95 %.2f ms, max %.2f ms\n", what, n, ns[n / 2] / 1e6,
            ns[(n * 95) / 100] / 1e6, ns[n - 1] / 1e6);
}

/* Sends one parsed picture to the codec and queues what comes out. The decode thread times it. */
static int decode_packet(P4Mpeg2 *d) {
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
    while (d->busy) SDL_WaitCondition(d->cond, d->lock);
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
    if (!d->ctx || !d->parser || !d->pkt || !d->scratch) goto fail;
    d->ctx->thread_count = 1;
    d->ctx->pkt_timebase = (AVRational){1, 90000};
    if (avcodec_open2(d->ctx, d->codec, NULL) < 0) goto fail;
#ifdef __vita__
    const int thread_default = 1;   /* the Vita decodes slower than a frame on the game thread; it has three cores */
#else
    const int thread_default = 0;
#endif
    if (p4cfg_int("movie.thread", thread_default)) {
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
    }
    for (int i = 0; i < d->qlen; i++) av_frame_free(&d->queue[i]);
    free(d->queue);
    av_frame_free(&d->held);
    sws_freeContext(d->sws);
    free(d->lin);
    av_frame_free(&d->scratch);
    av_packet_free(&d->pkt);
    if (d->parser) av_parser_close(d->parser);
    avcodec_free_context(&d->ctx);
    free(d);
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
