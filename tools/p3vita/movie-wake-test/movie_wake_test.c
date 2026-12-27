/* A movie across a wake whose memory card comes back late: the player (mwply.c), its sound (movie_audio.c), the mixer and the disc's file
 * (kept_file_vita.c) are the port's own; the decoders, the card and the time are made up here (run.sh). One thread: the mixer runs whenever the game's
 * thread lets time pass, which includes the waits of kept_file_vita.c. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adx_dec.h"
#include "kept_file_vita.h"
#include "mpeg2_dec.h"
#include "mwply.h"
#include "p4pc/game_mode.h"
#include "p4pc/gmem.h"
#include "p4snd.h"
#include "sfd_demux.h"

#define ENODEV_VITA ((int)0x80010013)
#define TICK_US 5000
#define TICK_FRAMES 240
#define RATE 48000
#define FPS (30000.0 / 1001.0)
#define MOVIE_FRAMES 300
#define NEVER 1000000
enum { STAT_PLAYING = 2, STAT_PLAYEND = 3 };

void *func_0057d5d8(const void *prm);
void func_0057db58(void *h);
int32_t func_00581840(void *h);
void p4pc_movie_start(void *h, const char *path, int32_t loop);
void p4pc_mwply_get_cur_frm(void *h, void *frm);

static int sFailures;
#define CHECK(cond, ...)                                              \
    do {                                                              \
        if (!(cond)) {                                                \
            fprintf(stdout, "line %d: %s: ", __LINE__, #cond);        \
            fprintf(stdout, __VA_ARGS__);                             \
            fputc('\n', stdout);                                      \
            sFailures++;                                              \
        }                                                             \
    } while (0)

/* ---- time and the mixer */

static uint64_t sNowUs = 1000000, sMixedUs = 1000000;
static uint64_t sHeard;          /* output frames that carried the movie's sound */
static uint64_t sHeardWhileAway;
static bool sAway;

static void pass(uint64_t us)
{
    sNowUs += us;
    for (; sMixedUs + TICK_US <= sNowUs; sMixedUs += TICK_US) {
        float out[TICK_FRAMES * 2];
        int heard = 0;

        p4snd_render(out, TICK_FRAMES);
        for (int i = 0; i < TICK_FRAMES; i++) {
            heard += out[i * 2] != 0.0f;
        }
        sHeard += heard;
        sHeardWhileAway += sAway ? heard : 0;
    }
}

uint64_t p4_os_now_ns(void) { return sNowUs * 1000; }

/* ---- the card */

static int sFd = 1, sValidFd = -1, sWaitsLeft;

static void wake(int waits)
{
    sValidFd = -1;
    sWaitsLeft = waits;
    sAway = true;
}

int sceKernelDelayThread(unsigned us)
{
    pass(us);
    if (sWaitsLeft > 0) sWaitsLeft--;
    return 0;
}

SceUID sceIoOpen(const char *path, int flags, int mode)
{
    (void)path; (void)flags; (void)mode;
    if (sWaitsLeft > 0) return ENODEV_VITA;
    sAway = false;
    return sValidFd = ++sFd;
}
int sceIoClose(SceUID fd) { (void)fd; return 0; }
int sceIoPread(SceUID fd, void *out, SceSize size, SceOff offset)
{
    (void)offset;
    if (fd != sValidFd) return ENODEV_VITA;
    memset(out, 1, size);
    return (int)size;
}
int sceIoGetstatByFd(SceUID fd, SceIoStat *stat) { (void)stat; return fd == sValidFd ? 0 : ENODEV_VITA; }

/* ---- the disc's movie: a picture, then the sound that belongs to it */

struct SfdDemux { P3VitaKeptFile *file; int packet; uint8_t data[4]; };

SfdDemux *sfd_demux_open(const char *path)
{
    SfdDemux *d = calloc(1, sizeof *d);

    d->file = p3vita_kept_file_open(path);
    return d;
}
void sfd_demux_close(SfdDemux *d) { p3vita_kept_file_close(d->file); free(d); }
int sfd_demux_next(SfdDemux *d, SfdPacket *out)
{
    if (d->packet == MOVIE_FRAMES * 2) return 0;
    if (p3vita_kept_file_pread(d->file, d->data, sizeof d->data, d->packet) < 0) return 0;
    *out = (SfdPacket){.stream_id = d->packet % 2 == 0 ? SFD_STREAM_VIDEO0 : 0xC0, .data = d->data, .size = sizeof d->data};
    d->packet++;
    return 1;
}

struct P4Mpeg2 { int queued; };
P4Mpeg2 *p4mpeg2_open(void) { return calloc(1, sizeof(P4Mpeg2)); }
void p4mpeg2_close(P4Mpeg2 *d) { free(d); }
int p4mpeg2_feed(P4Mpeg2 *d, const uint8_t *data, int size, int64_t pts) { (void)data; (void)size; (void)pts; d->queued++; return 0; }
int p4mpeg2_flush(P4Mpeg2 *d) { (void)d; return 0; }
int p4mpeg2_pending(P4Mpeg2 *d) { return d->queued; }
int p4mpeg2_receive(P4Mpeg2 *d, P4Mpeg2Frame *out)
{
    if (d->queued == 0) return 0;
    d->queued--;
    *out = (P4Mpeg2Frame){.width = 16, .height = 16};
    return 1;
}
int p4mpeg2_frame_hold(const P4Mpeg2Frame *f, P4Mpeg2Frame *out) { *out = *f; return 0; }
void p4mpeg2_frame_release(P4Mpeg2Frame *f) { (void)f; }
void p4mpeg2_frame_rate(P4Mpeg2 *d, int *num, int *den) { (void)d; *num = 30000; *den = 1001; }
void p4mpeg2_set_stamp_resolver(P4Mpeg2StampFn fn) { (void)fn; }

struct P4Adx { int packets; int64_t total, pulled; };
P4Adx *p4adx_open(void) { return calloc(1, sizeof(P4Adx)); }
void p4adx_close(P4Adx *a) { free(a); }
void p4adx_set_limit(P4Adx *a, int frames) { (void)a; (void)frames; }
int p4adx_feed(P4Adx *a, const uint8_t *data, int size)
{
    (void)data; (void)size;
    a->total = (int64_t)(++a->packets * RATE / FPS);
    return 0;
}
int p4adx_sample_rate(const P4Adx *a) { return a->packets > 0 ? RATE : 0; }
int p4adx_channels(const P4Adx *a) { return a->packets > 0 ? 1 : 0; }
int p4adx_available(P4Adx *a) { return (int)(a->total - a->pulled); }
int64_t p4adx_total(P4Adx *a) { return a->total; }
int p4adx_pull(P4Adx *a, int16_t *dst, int max_frames)
{
    const int n = p4adx_available(a) < max_frames ? p4adx_available(a) : max_frames;

    for (int i = 0; i < n; i++) dst[i] = 8000;
    a->pulled += n;
    return n;
}

/* ---- the rest of the port */

P4GameMode p4_game_mode(void) { return P4_GAME_MODE_PS2; }
uint32_t p4_gport_alloc(uint32_t size, uint32_t align) { (void)align; return P4_H2G(calloc(1, size)); }
void *p4pc_heap_realloc(void *p, size_t n) { return realloc(p, n); }
void p4pc_heap_free(void *p) { free(p); }
void p3vita_power_movie_tick(void) {}

/* ---- the game */

/* Plays the movie; the console wakes at picture `wake_at` and its card fails for `waits` waits of 0.1 s. Returns how many pictures were shown. */
static int play(const char *name, int wake_at, int waits, bool ends_early)
{
    const int32_t prm[12] = {0};
    void *movie = func_0057d5d8(prm);
    int shown = 0, last = -1, largest_step = 0;
    double largest_gap = 0;
    bool woken = false;

    sHeard = sHeardWhileAway = 0;
    p4pc_movie_start(movie, "movie.sfd", 0);
    for (int update = 0; update < 1200 && func_00581840(movie) != STAT_PLAYEND; update++) {
        int32_t frm[16] = {0};

        p4pc_mwply_get_cur_frm(movie, frm);
        if (frm[0] != 0) {
            const int step = frm[9] - last;

            largest_step = step > largest_step ? step : largest_step;
            last = frm[9];
            shown++;
        }
        if (func_00581840(movie) == STAT_PLAYING && (!ends_early || !woken)) {
            const double gap = last - (double)sHeard / RATE * FPS;

            largest_gap = gap > largest_gap ? gap : -gap > largest_gap ? -gap : largest_gap;
        }
        if (last >= wake_at && !woken) {
            woken = true;
            wake(waits);
        }
        pass(33367);
    }
    printf("%s: %d pictures, largest step %d, largest gap %.1f pictures, %.0f ms heard while the card was away\n", name, shown, largest_step,
           largest_gap, sHeardWhileAway * 1000.0 / RATE);
    CHECK(func_00581840(movie) == STAT_PLAYEND, "the movie did not end");
    func_0057db58(movie);
    pass(3000000);
    if (!ends_early) {
        CHECK(largest_step <= 2, "pictures were skipped");
        CHECK(largest_gap <= 3.0, "sound and picture are apart");
        CHECK(sHeard >= (uint64_t)(MOVIE_FRAMES * RATE / FPS) - TICK_FRAMES, "%.0f ms were heard", sHeard * 1000.0 / RATE);
        /* The card is found to be away by the read after the wake, one update later at most. */
        CHECK(sHeardWhileAway * 1000 / RATE <= 40, "the sound ran on");
    }
    return shown;
}

int main(void)
{
    const int all = play("no wake", NEVER, 0, false);

    CHECK(all >= MOVIE_FRAMES - 2, "%d pictures", all);
    play("card at once", 60, 0, false);
    play("card after 0.3 s", 60, 3, false);
    play("card after 5 s", 100, 50, false);
    play("card after 9.9 s", 150, 99, false);
    play("card gone", 60, 100000, true); /* the player ends the movie, as before; what was queued is still heard and the next movie plays */
    CHECK(sHeard > 60 * RATE / FPS, "the queued sound was lost: %.0f ms", sHeard * 1000.0 / RATE);
    sWaitsLeft = 0;
    play("the next movie", NEVER, 0, false);
    return sFailures != 0;
}
