/* When a touch of the Vita's rear pad is a tap. Fingers rest there while the player holds the console, so only a short touch that stays in its place counts,
 * and only once the finger has left. The times are those of the samples (microseconds), not of the game's frames: the pad is sampled about 60 times a
 * second, the game reads about 30. Apart from pad_sdl.c so that a host test reaches it (tools/p3/tests/rear_tap_test.c). */
#ifndef P3_REAR_TAP_H
#define P3_REAR_TAP_H

#include <stdint.h>
#include <stdlib.h>

/* The longest tap, 200 ms and a margin: twelve steps of the pad's samples take 200.2 ms. A deliberate tap takes about 50 to 150 ms; the rest is for a slow
 * finger and for a sample's error at either end. */
#define REAR_TAP_LONGEST_US 208000u
/* How far a tap may move, and how near a new contact is the same finger: about 6 mm, the pad being 1920 units wide. Neighbouring fingertips are further apart. */
#define REAR_TAP_REACH 100
/* The pad can lose a finger for a sample or two. A contact back in its place sooner than this goes on as the same touch, so a tap is only sure after it. */
#define REAR_TAP_SETTLE_US 40000u
/* The same for a touch that was no tap. Longer, because a gripping finger can flicker slowly, but short enough to lift that finger and tap with it. */
#define REAR_TAP_RESTED_US 200000u
/* Samples further apart than this, or reads further apart than the second (a load, the LiveArea), leave time in which a finger could come down unseen. */
#define REAR_TAP_SAMPLE_GAP_US 50000u
#define REAR_TAP_READ_GAP_US 250000u
/* After such a gap every contact is a resting one for this long: the pad may need some samples to find the fingers that lie on it. */
#define REAR_TAP_BLIND_US 200000u
/* The reads a press lasts, and the fewest between two. The game compares a read with the one before; in the 60 Hz mode only every second read counts. */
#define REAR_TAP_READS 2

#define REAR_TAP_FINGERS 8
#define REAR_TAP_TOUCHES 32
#define REAR_TAP_LEFT 1u
#define REAR_TAP_RIGHT 2u

typedef struct {
    uint64_t time;
    int count;
    struct { int id, x, y; } finger[REAR_TAP_FINGERS];
} RearSample;

typedef struct {
    enum { REAR_TOUCH_NONE, REAR_TOUCH_DOWN, REAR_TOUCH_LIFTED } state;
    int id;
    int startX, startY, x, y;
    uint64_t start, lifted;
    int tap; /* it can still be one */
} RearTouch;

typedef struct {
    uint64_t lastSample, lastRead;
    uint64_t trusted; /* the sample time from which a new contact is a finger that just came down */
    int blind;
    RearTouch touch[REAR_TAP_TOUCHES];
    int taps[2];  /* left, right: those the game has yet to see */
    int phase[2]; /* the reads left of the press and of the pause after it */
} RearTaps;

static inline int rear_tap_near(int ax, int ay, int bx, int by)
{
    return abs(ax - bx) <= REAR_TAP_REACH && abs(ay - by) <= REAR_TAP_REACH;
}

/* The touch a finger that just appeared belongs to: one lifted a moment ago in the same place, or a new one. */
static inline RearTouch *rear_tap_land(RearTaps *t, uint64_t time, int x, int y)
{
    RearTouch *unused = NULL;
    int beside = 0;

    for (int i = 0; i < REAR_TAP_TOUCHES; i++) {
        RearTouch *touch = &t->touch[i];

        if (touch->state == REAR_TOUCH_NONE) {
            unused = touch;
        } else if (rear_tap_near(touch->x, touch->y, x, y)) {
            if (touch->state == REAR_TOUCH_LIFTED) return touch;
            beside = 1;
        }
    }
    if (unused != NULL) {
        /* Beside a finger that is down there is no room for another: the pad sees that finger as two. */
        *unused = (RearTouch){.startX = x, .startY = y, .start = time, .tap = time >= t->trusted && !beside};
    }
    return unused;
}

static inline void rear_tap_settle(RearTaps *t, uint64_t time, int middle)
{
    for (int i = 0; i < REAR_TAP_TOUCHES; i++) {
        RearTouch *touch = &t->touch[i];
        int beside = 0;

        if (touch->state != REAR_TOUCH_LIFTED || time - touch->lifted < (touch->tap ? REAR_TAP_SETTLE_US : REAR_TAP_RESTED_US)) continue;
        for (int j = 0; j < REAR_TAP_TOUCHES; j++) {
            beside |= t->touch[j].state == REAR_TOUCH_DOWN && rear_tap_near(t->touch[j].x, t->touch[j].y, touch->x, touch->y);
        }
        if (touch->tap && !beside) t->taps[touch->startX >= middle]++;
        touch->state = REAR_TOUCH_NONE;
    }
}

static inline void rear_tap_sample(RearTaps *t, const RearSample *s, int middle)
{
    unsigned known = 0;

    if (t->blind || s->time - t->lastSample > REAR_TAP_SAMPLE_GAP_US) t->trusted = s->time + REAR_TAP_BLIND_US;
    t->blind = 0;
    t->lastSample = s->time;
    if (s->time < t->trusted) {
        t->taps[0] = t->taps[1] = 0;
        for (int i = 0; i < REAR_TAP_TOUCHES; i++) t->touch[i].tap = 0;
    }
    for (int i = 0; i < REAR_TAP_TOUCHES; i++) {
        RearTouch *touch = &t->touch[i];
        int f = 0;

        if (touch->state != REAR_TOUCH_DOWN) continue;
        while (f < s->count && s->finger[f].id != touch->id) f++;
        if (f < s->count) {
            known |= 1u << f;
            touch->x = s->finger[f].x;
            touch->y = s->finger[f].y;
        } else {
            touch->state = REAR_TOUCH_LIFTED;
            touch->lifted = s->time;
        }
        if (s->time - touch->start > REAR_TAP_LONGEST_US || !rear_tap_near(touch->startX, touch->startY, touch->x, touch->y)) touch->tap = 0;
    }
    rear_tap_settle(t, s->time, middle);
    for (int f = 0; f < s->count; f++) {
        RearTouch *touch;

        if (known & 1u << f) continue;
        touch = rear_tap_land(t, s->time, s->finger[f].x, s->finger[f].y);
        if (touch == NULL) continue;
        touch->state = REAR_TOUCH_DOWN;
        touch->id = s->finger[f].id;
        touch->x = s->finger[f].x;
        touch->y = s->finger[f].y;
    }
}

/* One read of the pad by the game at `now` (microseconds, any clock that runs on while the game is suspended), with the samples since the last one, oldest
 * first. Returns the halves whose button is down for this read. `middle` is the first x of the right half. */
static inline unsigned rear_tap_read(RearTaps *t, uint64_t now, const RearSample *samples, int count, int middle)
{
    unsigned down = 0;

    if (now - t->lastRead > REAR_TAP_READ_GAP_US) t->blind = 1;
    t->lastRead = now;
    for (int i = 0; i < count; i++) {
        if (samples[i].time > t->lastSample) rear_tap_sample(t, &samples[i], middle);
    }
    for (int half = 0; half < 2; half++) {
        if (t->phase[half] == 0 && t->taps[half] > 0) {
            t->taps[half]--;
            t->phase[half] = 2 * REAR_TAP_READS;
        }
        if (t->phase[half] > 0 && t->phase[half]-- > REAR_TAP_READS) down |= half == 0 ? REAR_TAP_LEFT : REAR_TAP_RIGHT;
    }
    return down;
}

#endif
