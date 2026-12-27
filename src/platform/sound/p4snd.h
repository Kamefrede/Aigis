/* Host audio for the PC port: the SDL3 output device and a small mixer of voices.
 *
 * The device is 48 kHz stereo float. Every producer in the port reaches it through voices:
 *
 *   stream voices   PCM that a producer pushes into a per-channel ring (CRI's ADX output, AXRNA).
 *                   The mixer consumes it at the voice's source rate with linear resampling, so
 *                   the producer sees real-time drain: GetNumData/GetNumRoom behave like the
 *                   PS2 RNA ring they replace.
 *   sample voices   a decoded mono PCM sample (VAG) played at a pitch with loop points and an
 *                   ADSR envelope: the SPU2 voices the IOP sound driver (sdr/sksound) drives.
 *
 * Threads: the game runs on one host thread and calls everything here; the SDL audio thread
 * only runs p4snd_render. A mutex guards voice state and render; the stream rings are single
 * producer (game thread) / single consumer (mixer) with atomic counters, so pushing PCM never
 * waits for the mixer.
 *
 * Headless: SDL_AUDIODRIVER=dummy (or disk) selects the SDL driver; with no device at all a
 * pacing thread consumes in real time so stream state machines still advance. Tests call
 * p4snd_use_offline() and pull p4snd_render themselves. */
#ifndef P4PC_P4SND_H
#define P4PC_P4SND_H

#include <stdint.h>

#include "vag.h"

#define P4SND_RATE 48000
#define P4SND_MAX_CH 8

typedef struct P4SndVoice P4SndVoice;

/* ------------------------------------------------------------------ device */

/* Select offline mode: no SDL device and no pacing thread. The caller pulls p4snd_render. Call
 * before the first voice is created. */
void p4snd_use_offline(void);

/* Open the SDL device (idempotent, called by the first voice). Returns 0 on success; on failure
 * the pacing thread takes over and the return value is negative. */
int p4snd_open(void);

/* Close the device and free every voice. */
void p4snd_shutdown(void);

/* Mix `frames` stereo frames (interleaved float, clamped to +-1) into out. The SDL callback
 * calls this; offline callers call it directly. */
void p4snd_render(float *out, int frames);

/* The reverb unit (the SPU2 effect unit; one for the whole mixer). p4snd_reverb_setup loads a preset: the 32
 * register values in libsd's order and the work area size in bytes (it also clears the area). The output of
 * the voices' reverb sends is scaled by the effect volume (1.15 fixed point, 0x7fff full). Off by default. */
void p4snd_reverb_setup(const int16_t regs[32], uint32_t size_bytes);
void p4snd_reverb_enable(int on);
void p4snd_reverb_volume(int32_t evol_l, int32_t evol_r);

/* Linear master gain (default 1). */
void p4snd_set_master(float gain);

/* The player's volume, 0 to 1 (default 1): the gain of the device's stream, on top of the master gain the game sets. It does not touch p4snd_render, so
 * the offline renders of the tests and gates are as they were. Applied when the device opens, and at once to an open one. */
void p4snd_set_user_volume(float gain);


/* Volume categories. A voice belongs to one: sample voices start as effects and stream
 * voices as music; producers that know better (movie audio, a mod tagging a voice stream)
 * set it. Each category's gain, 0..1 (default exactly 1), scales its voices inside
 * p4snd_render, dry and reverb sends alike, under the player's volume on the device stream;
 * at 1 every sample mixes exactly as before. Gains are process state (p4.audio composes the
 * mods' requests into them). */
typedef enum P4SndCategory {
    P4SND_CAT_MUSIC = 0, P4SND_CAT_EFFECTS, P4SND_CAT_VOICE, P4SND_CAT_MOVIE, P4SND_CAT_COUNT
} P4SndCategory;
void p4snd_voice_set_category(P4SndVoice *v, int category);
/* 0 on success; -1 for an unknown category or a gain outside 0..1 (nothing changes). */
int p4snd_set_category_gain(int category, float gain);
/* The category's gain, or -1 for an unknown category. */
float p4snd_category_gain(int category);
/* Tag the stream voice an ADXT handle (guest address) plays through: 0, or -1 when the word
 * at handle +0x0c does not name a live AXRNA renderer (src/platform/sound/axrna.c). The
 * caller guarantees that word is readable guest memory. */
int p4snd_adxt_set_category(uint32_t adxt, int category);

/* Registers a function called with the elapsed seconds before every 5 ms chunk of p4snd_render,
 * on whichever thread renders, outside the mixer lock (so it may start and release voices).
 * The SE sequencer and the movie audio pump use it as their clock. Up to four, each added
 * once. */
void p4snd_add_tick_hook(void (*hook)(double seconds));

/* Once per VBLANK period on a virtual-clock run (p4_os_virtual_clock; the kernel's p4pc_vblank_period_hook, which
 * p4pc_platform_init sets): renders that period's share of samples, with no realtime mixer/pacing thread. A game update
 * spanning two vsyncs gets two periods.
 * Explicit P4PC_LOCKSTEP_LIVE=1 also sends these samples to a playback-only device; its consumption never advances this clock.
 * Does nothing otherwise, or when no voice has opened the mixer yet. */
void p4snd_virtual_tick(void);
/* Paced practice play (kernel_thread.c p4pc_pace_request): on, the device plays silence and every VBLANK period renders its
 * share through p4snd_virtual_tick, discarded; off, the device renders in real time again. No effect on a virtual-clock run. */
void p4snd_set_frame_driven(int on);

/* Frames rendered since the device was opened (for tests and clocks). */
uint64_t p4snd_frames_rendered(void);
/* Producer-thread clock snapshot under the render lock. */
uint64_t p4snd_frames_snapshot(void);

/* ------------------------------------------------------------------ diagnostics (src/platform/diag/p4diag.c)
 *
 * The device callback times itself, so a log can say whether the audio thread keeps up. It never prints: it counts, and the game thread polls.
 *   late    a callback came more than 1.75 device buffer periods after the last one: the device probably ran dry (an underrun)
 *   slow    a callback took 80% or more of the audio it produced: no margin left
 *   lock    the callback waited 1 ms or more for the mixer lock (the game thread held it)
 *   gap     a stream voice (voice line, music, movie sound) ran dry in the middle and then had data again: that much silence in the sound, a click or a drop-out;
 *           the producer (the game's decoder, the disc read) was late, whatever the device did. A voice that ran dry at its end is not counted.
 * The counters are cumulative; the maxima and the peak cover the time since the last poll; events are the ones not yet returned (at most 16 a poll). */
enum { P4SND_DIAG_LATE = 1, P4SND_DIAG_SLOW = 2, P4SND_DIAG_LOCK = 3, P4SND_DIAG_STARVE = 4, P4SND_DIAG_XRUN = 5 };

typedef struct P4SndDiagEvent {
    uint64_t t_ns; /* p4_os_now_ns when it happened */
    int kind;      /* P4SND_DIAG_* */
    uint32_t a_us; /* late: the gap since the last callback; slow: the time the callback took; lock: the wait; xrun: new underruns (the device's count + callbacks the ring could not fill) */
    uint32_t b_us; /* late: the nominal period; slow: the audio it produced; lock: 0; gap: the voice's category; xrun: the device buffer now */
} P4SndDiagEvent;

typedef struct P4SndDiag {
    int device;                 /* an SDL device is playing (not offline, not the pacing thread) */
    uint32_t period_us;         /* the device buffer, as a time */
    uint64_t callbacks, late, slow, lock_waits, clipped_samples, render_sum_ns;
    uint64_t stream_gaps, stream_gap_frames;         /* cumulative: gaps in stream voices, and the output frames of silence they made */
    uint64_t render_max_ns, gap_max_ns, lock_max_ns; /* since the last poll */
    uint64_t stream_gap_max_ns;                      /* since the last poll: the longest gap in a stream voice */
    uint64_t stream_low_us;                          /* since the last poll: the least data a playing stream voice held when a mix chunk began (its margin); UINT64_MAX = no stream */
    float peak;                 /* largest output sample before clamping, since the last poll */
    /* Android's own AAudio output (p4snd_aaudio.h): late counts the device's underruns and the callbacks the ring could not fill (not the pattern of the callbacks), period_us is
     * the device buffer now, gap_max_ns the longest wait between runs of callbacks. */
    int aaudio;
    uint64_t device_callbacks, xruns, starved, grown;
    uint32_t burst_us, request_us, group_us, fill_us; /* request: the longest single callback so far */
    P4SndDiagEvent events[16];
    unsigned nevents;
} P4SndDiag;

void p4snd_diag_poll(P4SndDiag *out);

/* audio.latency (P4PC_AUDIO_LATENCY): how hard the output path is pushed for a short delay. "low" asks the platform for its fastest path (Android: AAudio's low-latency mode,
 * on most phones an exclusive MMAP stream with a 1 ms burst: least delay, and the path that glitches on the drivers of some phones). "normal" (the default) is the ordinary shared
 * path with the system's own larger buffer. "safe" (Android) is the OpenSL ES output with a fixed 40 ms buffer, and the default path when that does not open. Read when the device
 * opens: call it before p4snd_open. */
enum { P4SND_LATENCY_LOW = 0, P4SND_LATENCY_NORMAL = 1, P4SND_LATENCY_SAFE = 2 };
void p4snd_set_latency(const char *mode);
/* A producer-buffered source, initially stopped. Runs under the render lock,
 * never decodes or allocates. Adds stereo output; applies the supplied host
 * category gain exactly once before its own buses. Destroy waits for render. */
typedef void (*P4SndSourceRender)(void *context, float *output, uint32_t frames, float category_gain);
P4SndVoice *p4snd_source_create(P4SndSourceRender render, void *context);

/* The output limiter (p4snd_render): identity up to 0.9, then a smooth bend that never exceeds 1.0 in magnitude. */
float p4snd_soft_limit(float x);

/* ------------------------------------------------------------------ stream voices */

/* A stream voice with nch (1..P4SND_MAX_CH) channels and a per-channel ring of ring_frames s16
 * samples. Created stopped. Returns NULL when no voice is free. */
P4SndVoice *p4snd_stream_create(int nch, uint32_t ring_frames);

/* Frames pushed and not yet consumed, and the free space, in frames. */
uint32_t p4snd_stream_data(const P4SndVoice *v);
uint32_t p4snd_stream_room(const P4SndVoice *v);
/* Output-frame delay before consuming a stopped stream's first source sample.
 * Group-start delayed streams together; paused streams do not advance delay. */
void p4snd_stream_set_delay(P4SndVoice *v, uint32_t output_frames);
uint32_t p4snd_stream_delay(const P4SndVoice *v);
/* A gain, or the end, of a playing stream that is heard only after so many output frames. The gain is a step. p4snd_stream_stop_after takes what is still
 * to be heard out of the ring at once, so the stream may be flushed or played again right after it. p4snd_stream_destroy_after leaves so many frames of
 * that; p4snd_voice_destroy leaves none. */
void p4snd_stream_set_gain_after(P4SndVoice *v, int ch, float left, float right, uint32_t output_frames);
void p4snd_stream_stop_after(P4SndVoice *v, uint32_t output_frames);
void p4snd_stream_destroy_after(P4SndVoice *v, uint32_t output_frames);
/* A line of P4PC_SOUND_LOG: the volume the game gives a stream, in tenths of a dB. */
void p4snd_stream_log_volume(const P4SndVoice *v, int volume);

/* Copy n frames of channel ch into the ring at `ahead` frames past the write position (ahead is
 * 0 for the first call of a transfer, and the running total for a later chunk of the same
 * transfer). The frames become audible after p4snd_stream_commit. */
void p4snd_stream_write(P4SndVoice *v, int ch, uint32_t ahead, const int16_t *src, uint32_t n);
void p4snd_stream_commit(P4SndVoice *v, uint32_t n);

/* Drop everything buffered (the consumer position jumps to the write position). */
void p4snd_stream_flush(P4SndVoice *v);

/* Frames the mixer has consumed since the voice was created (wraps at 2^32, like the ring's
 * counters). With the data count it tells how much of what was pushed has been played. */
uint32_t p4snd_stream_consumed(const P4SndVoice *v);

/* Skip up to n buffered frames; returns how many were skipped. */
uint32_t p4snd_stream_discard(P4SndVoice *v, uint32_t n);

/* ------------------------------------------------------------------ sample voices */

/* A decoded sample: mono s16 frames, an optional loop [loop_start, frames) and its own rate.
 * The mixer reads it by pointer, so it must outlive every voice that plays it. */
typedef struct P4SndSample {
    int16_t *pcm;
    uint32_t frames;
    uint32_t loop_start;
    int has_loop;
    /* With vag.src set, pcm holds only the vag.frames decoded so far: the mixer decodes further blocks just before a voice
     * reads them, so a first play costs a few blocks per chunk instead of the whole sample up front. */
    P4VagCursor vag;
} P4SndSample;

/* A voice for sample playback. Created stopped. NULL when none is free. */
P4SndVoice *p4snd_sample_create(void);

/* Start sample at its first frame. rate_hz is the source rate the sample plays at after pitch
 * (frames per second of the sample), env is the ADSR in seconds and sustain level 0..1. */
typedef struct P4SndEnv {
    float attack, decay, sustain, release; /* seconds, seconds, level 0..1, seconds */
    float sustain_decay;                   /* seconds to fall 60 dB while sustaining, 0 = hold */
    int release_linear;                    /* 1: the release falls linearly to 0 in `release` seconds (the SPU2's release mode 0);
                                              0: exponentially, 60 dB in `release` seconds */
} P4SndEnv;
void p4snd_sample_start(P4SndVoice *v, P4SndSample *s, double rate_hz, const P4SndEnv *env);

/* Sample-voice resampling. P4SND_INTERP_GAUSS (the default) is the SPU2's: a 12-bit pitch counter, the 4-point Gaussian
 * table indexed by counter bits 4..11, integer taps (tools/spu_gauss_table.py). P4SND_INTERP_LINEAR is the old two-point
 * linear path, kept for A/B comparison. The mode is read per voice when its sample starts; P4PC_SPU_INTERP=linear picks
 * linear at start-up, p4snd_set_sample_interp changes it for voices started afterwards. Streams always resample linearly. */
enum { P4SND_INTERP_LINEAR = 0, P4SND_INTERP_GAUSS = 1 };
void p4snd_set_sample_interp(int mode);

/* Key off: the envelope goes to release and the voice ends when it reaches silence. */
void p4snd_sample_release(P4SndVoice *v);

/* True once a sample voice has ended by itself (sample end without loop, or release finished).
 * Also true for a voice that was never started. */
int p4snd_sample_done(const P4SndVoice *v);

/* ------------------------------------------------------------------ common controls */

void p4snd_voice_destroy(P4SndVoice *v);

/* Source rate in frames per second (stream: ADX rate; sample: base rate x pitch).
 * Zero is a valid SPU pitch: freeze source position without stopping its envelope. */
void p4snd_voice_set_rate(P4SndVoice *v, double hz);

/* Output gains of channel ch (linear, 0..1 per side). */
void p4snd_voice_set_gain(P4SndVoice *v, int ch, float left, float right);

/* Routing of a sample voice: whether its left and right outputs reach the dry buses and the reverb's left and
 * right inputs (all four switches are the SPU2's VMIXL, VMIXR, VMIXEL, VMIXER bits of the voice). Default: dry
 * on, reverb off. */
void p4snd_voice_set_mix(P4SndVoice *v, int dry_l, int dry_r, int wet_l, int wet_r);

/* Run (1) or pause (0). A paused stream voice keeps its buffered data. */
void p4snd_voice_play(P4SndVoice *v, int on);
/* Change a producer-owned group together under the render lock, so layered
 * streams start on the same output frame. Returns that frame's clock value.
 * Null entries are ignored; a zero-sized group only snapshots the clock. */
uint64_t p4snd_voices_play(P4SndVoice *const *voices, uint32_t count, int on);
int p4snd_voice_playing(const P4SndVoice *v);

/* ------------------------------------------------------------------ helpers */

/* Gains for a CRI output: vol in 1/10 dB (0 = full, more negative = quieter) and pan in -15..15
 * (-15 left, 0 centre, 15 right). Constant power in the 8-bit steps of the retail IOP mixer. */
void p4snd_cri_gains(int32_t vol_db10, int32_t pan, float *left, float *right);

/* Golden-only cue seam. Inputs borrow the player's ACB/bank buffers until
 * destroy. Call update from the producer thread before the mixer consumes;
 * no decoder runs in the mixer/audio callback. PS2 refuses before reading
 * inputs/settings or creating a voice. Fixed-rate cue scheduling follows
 * docs/golden_mode/specs/re/acb-sequence-playback.md; OPEN variants refuse. */
struct P4GoldenAcb;
struct P4GoldenAwb;
typedef struct P4SndGoldenCue P4SndGoldenCue;
int p4snd_golden_cue_start(P4SndGoldenCue **out, const struct P4GoldenAcb *acb,
                           const struct P4GoldenAwb *stream_bank, uint32_t cue_id,
                           int category, int loop, char *reason, uint32_t reason_capacity);
/* Consume a successful plan from this same still-live ACB exactly once. The
 * caller must not mutate it. No second selector/probability draw occurs. */
struct P4GoldenCuePlan;
int p4snd_golden_cue_start_planned(P4SndGoldenCue **out, const struct P4GoldenAcb *acb,
                                   const struct P4GoldenAwb *stream_bank,
                                   const struct P4GoldenCuePlan *plan, int category, int loop,
                                   char *reason, uint32_t reason_capacity);
/* Explicit numeric entry from Golden's ADX voice AWBs; same producer lifetime. */
int p4snd_golden_awb_voice_start(P4SndGoldenCue **out, const struct P4GoldenAwb *bank,
                                 uint32_t wave_id, char *reason, uint32_t reason_capacity);
int p4snd_golden_cue_update(P4SndGoldenCue *cue);
int p4snd_golden_cue_done(const P4SndGoldenCue *cue);
/* Final emitted frame count once done, including qualified port DSP tails.
 * During DSP playback this is the number of frames already emitted. */
uint64_t p4snd_golden_cue_output_frames(const P4SndGoldenCue *cue);
/* NULL when this cue has no explicit fallback. The owner-authorized raw loop fallback
 * returns "fallback:legacy-dry-loop" and retains its pending refusal ID.
 * Returned strings are static; the fallback is still unproven. */
const char *p4snd_golden_cue_fallback(const P4SndGoldenCue *cue, const char **refusal_id);
void p4snd_golden_cue_destroy(P4SndGoldenCue *cue);

#endif /* P4PC_P4SND_H */
