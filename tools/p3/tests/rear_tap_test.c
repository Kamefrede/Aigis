/* The Vita's own controls: which touches of the rear pad press L2 or R2 (src/platform/pad/rear_tap.h), then every button, both sticks and the rear pad through
 * readVitaPad itself, with sceCtrl and sceTouch replaced by made-up data. A scripted run never reaches that function. Run by rear_tap_test.sh. */
#include "../../../src/platform/pad/pad_sdl.c"

#define SAMPLE_US 16683u
#define FRAME_US 33367u
#define START_US 1000000u
#define MS 1000u
#define MIDDLE 960

static int sFailed;

static void check(int ok, const char *name, const char *what, long got, long want)
{
    if (!ok) {
        fprintf(stderr, "FAIL %s: %s: got %ld, want %ld\n", name, what, got, want);
        sFailed = 1;
    }
}

/* A finger on the pad from `from` to `to` (milliseconds of the case), moving in a straight line. */
typedef struct { int id, x, y, from, to, toX; } Contact;

static RearSample sampleAt(const Contact *c, int n, uint64_t us)
{
    RearSample s = {.time = START_US + us};

    for (int i = 0; i < n; i++) {
        const uint64_t from = (uint64_t)c[i].from * MS, to = (uint64_t)c[i].to * MS;

        if (us < from || us >= to) continue;
        s.finger[s.count].id = c[i].id;
        s.finger[s.count].x = c[i].toX == 0 ? c[i].x : c[i].x + (int)((int64_t)(c[i].toX - c[i].x) * (int64_t)(us - from) / (int64_t)(to - from));
        s.finger[s.count++].y = c[i].y;
    }
    return s;
}

typedef struct {
    const char *name;
    Contact contact[8];
    int left, right;       /* the presses wanted */
    int stallFrom, stallTo; /* no read of the game in between */
    int hidden;            /* nor a sample of the pad */
    int frozen;            /* the pad's clock stands still too */
} Case;

/* The presses the game finds, comparing each read with the one before. `every`: the reads it looks at (2 in the 60 Hz mode). */
static void play(const Case *c, unsigned frame, int every, unsigned phase)
{
    RearTaps taps = {0};
    RearSample batch[16];
    int n = 0, pressed[2] = {0, 0}, reads = 0;
    unsigned before = 0;
    uint64_t sampled = 0;

    while (n < 8 && c->contact[n].to != 0) n++;
    for (uint64_t now = phase; now < 2500u * MS; now += frame) {
        int count = 0;
        unsigned down;

        if (now >= (uint64_t)c->stallFrom * MS && now < (uint64_t)c->stallTo * MS) continue;
        for (; sampled <= now; sampled += SAMPLE_US) {
            const int unseen = c->hidden && sampled >= (uint64_t)c->stallFrom * MS && sampled < (uint64_t)c->stallTo * MS;

            if (unseen) continue;
            if (count == 16) {
                memmove(batch, batch + 1, 15 * sizeof batch[0]);
                count--;
            }
            batch[count] = sampleAt(c->contact, n, sampled);
            if (c->frozen && sampled >= (uint64_t)c->stallTo * MS) batch[count].time -= (uint64_t)(c->stallTo - c->stallFrom) * MS;
            count++;
        }
        down = rear_tap_read(&taps, START_US + now, batch, count, MIDDLE);
        if (reads++ % every != 0) continue;
        pressed[0] += (down & ~before & REAR_TAP_LEFT) != 0;
        pressed[1] += (down & ~before & REAR_TAP_RIGHT) != 0;
        before = down;
    }
    check(pressed[0] == c->left, c->name, "L2 presses", pressed[0], c->left);
    check(pressed[1] == c->right, c->name, "R2 presses", pressed[1], c->right);
    check(before == 0, c->name, "still held at the end", before, 0);
}

static const Case kCases[] = {
    {"tap left", {{1, 300, 500, 500, 600, 0}}, 1, 0, 0, 0, 0, 0},
    {"tap right", {{1, 1500, 500, 500, 600, 0}}, 0, 1, 0, 0, 0, 0},
    {"both at once", {{1, 300, 500, 500, 600, 0}, {2, 1500, 500, 510, 620, 0}}, 1, 1, 0, 0, 0, 0},
    {"a slow tap", {{1, 300, 500, 500, 670, 0}}, 1, 0, 0, 0, 0, 0},
    {"a tap of 200 ms", {{1, 300, 500, 500, 700, 0}}, 1, 0, 0, 0, 0, 0},
    {"a touch just too long", {{1, 300, 500, 500, 750, 0}}, 0, 0, 0, 0, 0, 0},
    {"rest", {{1, 300, 500, 500, 1800, 0}}, 0, 0, 0, 0, 0, 0},
    {"two taps in one place", {{1, 300, 500, 500, 580, 0}, {2, 310, 505, 660, 740, 0}}, 2, 0, 0, 0, 0, 0},
    {"three fingers rest, a fourth taps", {{1, 300, 300, 400, 2000, 0}, {2, 300, 500, 400, 2000, 0}, {3, 300, 700, 400, 2000, 0}, {4, 1500, 500, 900, 1000, 0}}, 0, 1, 0, 0, 0, 0},
    {"a tap beside a resting finger's place", {{1, 300, 300, 400, 2000, 0}, {2, 300, 560, 900, 1000, 0}}, 1, 0, 0, 0, 0, 0},
    {"slide", {{1, 300, 500, 500, 620, 700}}, 0, 0, 0, 0, 0, 0},
    {"slide over the middle", {{1, 800, 500, 500, 620, 1200}}, 0, 0, 0, 0, 0, 0},
    {"a tap that rolls over the middle", {{1, 930, 500, 500, 600, 990}}, 1, 0, 0, 0, 0, 0},
    {"flicker of a resting finger", {{1, 300, 500, 400, 900, 0}, {2, 310, 500, 930, 1000, 0}, {3, 295, 505, 1060, 1120, 0}, {4, 300, 500, 1270, 1330, 0}, {5, 300, 500, 1370, 1900, 0}}, 0, 0, 0, 0, 0, 0},
    {"flicker as a finger comes to rest", {{1, 300, 500, 500, 560, 0}, {2, 300, 500, 590, 1500, 0}}, 0, 0, 0, 0, 0, 0},
    {"flicker within a tap", {{1, 300, 500, 500, 540, 0}, {2, 300, 500, 565, 620, 0}}, 1, 0, 0, 0, 0, 0},
    {"one finger seen as two", {{1, 300, 500, 500, 600, 0}, {2, 360, 500, 520, 580, 0}}, 1, 0, 0, 0, 0, 0},
    {"one of the two stays", {{1, 300, 500, 500, 600, 0}, {2, 360, 500, 520, 1500, 0}}, 0, 0, 0, 0, 0, 0},
    {"lift a resting finger and tap with it", {{1, 300, 500, 400, 900, 0}, {2, 300, 500, 1130, 1220, 0}}, 1, 0, 0, 0, 0, 0},
    {"id used again after a rest", {{1, 300, 500, 400, 900, 0}, {1, 1500, 500, 950, 1050, 0}}, 0, 1, 0, 0, 0, 0},
    {"id used again after a tap", {{1, 300, 500, 500, 600, 0}, {1, 1500, 500, 650, 1800, 0}}, 1, 0, 0, 0, 0, 0},
    {"id used again without a pause", {{1, 300, 500, 400, 900, 0}, {1, 1500, 500, 900, 960, 0}}, 0, 0, 0, 0, 0, 0},
    {"a tap within one frame", {{1, 300, 500, 701, 718, 0}}, 1, 0, 0, 0, 0, 0},
    {"a tap within a late frame", {{1, 300, 500, 720, 800, 0}}, 1, 0, 700, 900, 0, 0},
    {"two taps within a late frame", {{1, 300, 500, 705, 745, 0}, {2, 300, 500, 815, 855, 0}}, 2, 0, 700, 900, 0, 0},
    {"a rest over a late frame", {{1, 300, 500, 710, 1000, 0}}, 0, 0, 700, 900, 0, 0},
    {"there at the start", {{1, 300, 500, 0, 120, 0}}, 0, 0, 0, 0, 0, 0},
    {"found late at the start", {{1, 300, 500, 60, 150, 0}}, 0, 0, 0, 0, 0, 0},
    {"there after a load", {{1, 300, 500, 1000, 1550, 0}}, 0, 0, 600, 1450, 0, 0},
    {"there after a resume", {{1, 300, 500, 1000, 1550, 0}}, 0, 0, 600, 1450, 1, 0},
    {"there after a resume, the pad's clock stopped", {{1, 300, 500, 1000, 1550, 0}}, 0, 0, 600, 1450, 1, 1},
    {"lifted during a suspend, the pad's clock stopped", {{1, 300, 500, 550, 900, 0}}, 0, 0, 600, 1450, 1, 1},
    {"a tap well after a resume", {{1, 300, 500, 1800, 1900, 0}}, 1, 0, 600, 1450, 1, 0},
};

/* ---- readVitaPad ---- */
static SceCtrlData sCtrl;
static SceTouchData sTouch[64]; /* what the pad sampled since the last read, oldest first */
static int sTouchCount, sMulti, sBlocked, sFrontAsked, sCtrlResult, sTouchReads;
static uint64_t sNow = START_US;

int sceCtrlSetSamplingModeExt(SceCtrlPadInputMode mode) { return mode == SCE_CTRL_MODE_ANALOG_WIDE ? 0 : -1; }
int sceCtrlIsMultiControllerSupported(void) { return sMulti; }
int sceCtrlPeekBufferPositiveExt2(int port, SceCtrlData *data, int count)
{
    (void)port, (void)count;
    if (sCtrlResult >= 0) *data = sCtrl;
    return sCtrlResult;
}
int sceRtcGetCurrentTick(SceRtcTick *tick) { tick->tick = sNow; return 0; }
int sceTouchGetPanelInfo(SceUInt32 port, SceTouchPanelInfo *info)
{
    sFrontAsked |= port != SCE_TOUCH_PORT_BACK;
    *info = (SceTouchPanelInfo){.minAaX = 0, .minAaY = 108, .maxAaX = 1919, .maxAaY = 889};
    return 0;
}
int sceTouchSetSamplingState(SceUInt32 port, SceTouchSamplingState state)
{
    (void)state;
    sFrontAsked |= port != SCE_TOUCH_PORT_BACK;
    return 0;
}
static SceTouchData sNewest;
int sceTouchPeek(SceUInt32 port, SceTouchData *data, SceUInt32 count)
{
    sFrontAsked |= port != SCE_TOUCH_PORT_BACK;
    for (SceUInt32 i = 0; i < count; i++) data[i] = sNewest; /* as Vita3K has it: the newest sample, over and over */
    return (int)count;
}
int sceTouchRead(SceUInt32 port, SceTouchData *data, SceUInt32 count)
{
    const int given = sTouchCount < (int)count ? sTouchCount : (int)count;

    sFrontAsked |= port != SCE_TOUCH_PORT_BACK;
    sTouchReads++;
    if (given == 0) sBlocked = 1;
    memcpy(data, sTouch + sTouchCount - given, (size_t)given * sizeof data[0]);
    sTouchCount = 0;
    return given;
}

static void sample(int fingers, int x)
{
    SceTouchData *s = &sTouch[sTouchCount++];

    memset(s, 0, sizeof *s);
    s->timeStamp = sNow;
    s->reportNum = (SceUInt32)fingers;
    s->report[0] = (SceTouchReport){.id = 5, .x = (SceInt16)x, .y = 500};
    sNewest = *s;
    sNow += SAMPLE_US;
}

static P4PadSnapshot readPad(void)
{
    P4PadSnapshot out;

    memset(&out, 0, sizeof out);
    readVitaPad(&out);
    return out;
}

static void centre(void) { sCtrl = (SceCtrlData){.lx = 128, .ly = 128, .rx = 128, .ry = 128}; }

/* Two samples a frame; the first `frames` with the finger down. Returns the frames each of L2 and R2 was down. */
static void touchFor(int frames, int x, int *l2, int *r2)
{
    *l2 = *r2 = 0;
    for (int i = 0; i < frames + 12; i++) {
        P4PadSnapshot out;

        sample(i < frames, x);
        sample(i < frames, x);
        out = readPad();
        *l2 += (out.buttons & P4PC_PAD_L2) != 0;
        *r2 += (out.buttons & P4PC_PAD_R2) != 0;
        check(((out.buttons & P4PC_PAD_L2) != 0) == (out.pressure[P4PC_PRESS_L2] == 0xFF), "readVitaPad", "L2 pressure", out.pressure[P4PC_PRESS_L2], 0);
    }
}

static void buttons(const char *name)
{
    static const struct { uint32_t vita; uint16_t bit; } kWant[] = {
        {SCE_CTRL_SELECT, 0x0001}, {SCE_CTRL_L3, 0x0002}, {SCE_CTRL_R3, 0x0004}, {SCE_CTRL_START, 0x0008}, {SCE_CTRL_UP, 0x0010}, {SCE_CTRL_RIGHT, 0x0020},
        {SCE_CTRL_DOWN, 0x0040}, {SCE_CTRL_LEFT, 0x0080}, {SCE_CTRL_L2, 0x0100}, {SCE_CTRL_R2, 0x0200}, {SCE_CTRL_L1, 0x0400}, {SCE_CTRL_R1, 0x0800},
        {SCE_CTRL_TRIANGLE, 0x1000}, {SCE_CTRL_CIRCLE, 0x2000}, {SCE_CTRL_CROSS, 0x4000}, {SCE_CTRL_SQUARE, 0x8000},
    };

    for (size_t i = 0; i < sizeof kWant / sizeof kWant[0]; i++) {
        centre();
        sCtrl.buttons = kWant[i].vita;
        for (int held = 0; held < 20; held++) {
            const P4PadSnapshot out = readPad();
            const int p = pressureIndex(kWant[i].bit);

            check(out.buttons == kWant[i].bit, name, "button", out.buttons, kWant[i].bit);
            check(p < 0 || out.pressure[p] == 0xFF, name, "pressure", p < 0 ? 0 : out.pressure[p], 0xFF);
        }
    }
    centre();
    check(readPad().buttons == 0, name, "nothing held", readPad().buttons, 0);
}

/* The byte the settings' axis_scale of 1.33 gives a stick `away` from the middle: full at three quarters of the way. */
static int scaled(int away, int byte)
{
    const double part = away / (byte < 128 ? 32768.0 : 32767.0) * 1.33;
    const int half = part > 1.0 ? 255 : (int)(part * 255.0);

    return byte > 128 ? 127 + (half + 1) / 2 : 127 - half / 2;
}

static void sticks(int percent)
{
    char name[40];

    snprintf(name, sizeof name, "dead zone %d", percent);
    sStickDead = percent * 32767 / 100;
    for (int axis = 0; axis < 4; axis++) {
        for (int byte = 0; byte < 256; byte++) {
            const int away = byte < 128 ? (128 - byte) * 256 : (byte - 128) * 32767 / 127;
            const int want = away > sStickDead ? scaled(away, byte) : 127;
            P4PadSnapshot out;
            int got[4];

            centre();
            *(axis == 0 ? &sCtrl.lx : axis == 1 ? &sCtrl.ly : axis == 2 ? &sCtrl.rx : &sCtrl.ry) = (uint8_t)byte;
            out = readPad();
            got[0] = out.lx, got[1] = out.ly, got[2] = out.rx, got[3] = out.ry;
            for (int i = 0; i < 4; i++) check(got[i] == (i == axis ? want : 127), name, i == axis ? "stick" : "another axis", got[i], i == axis ? want : 127);
            check(out.buttons == 0, name, "a stick is no button", out.buttons, 0);
        }
    }
    sStickDead = 0;
}

int main(void)
{
    int l2, r2, reads;

    for (size_t i = 0; i < sizeof kCases / sizeof kCases[0]; i++) {
        for (unsigned phase = 0; phase < FRAME_US; phase += 1500u) {
            play(&kCases[i], FRAME_US, 1, phase);
            play(&kCases[i], FRAME_US / 2u, 2, phase);
        }
    }

    sCtrlResult = 1;
    sMulti = 0;
    vitaPadInit();
    centre();
    sample(0, 0);
    buttons("handheld");
    sticks(0);
    sticks(20);
    touchFor(20, 300, &l2, &r2); /* past the start, which counts no touch */
    check(l2 == 0 && r2 == 0, "readVitaPad", "a resting finger", l2 + r2, 0);
    touchFor(3, 300, &l2, &r2);
    check(l2 == REAR_TAP_READS && r2 == 0, "readVitaPad", "a tap on the left", l2, REAR_TAP_READS);
    touchFor(3, 1500, &l2, &r2);
    check(r2 == REAR_TAP_READS && l2 == 0, "readVitaPad", "a tap on the right", r2, REAR_TAP_READS);
    check(!sBlocked, "readVitaPad", "sceTouchRead with no new sample waits", sBlocked, 0);
    sCtrlResult = -1;
    sCtrl.buttons = SCE_CTRL_CROSS;
    check(readPad().buttons == 0, "readVitaPad", "a failed read", readPad().buttons, 0);
    sCtrlResult = 1;

    sMulti = 1;
    vitaPadInit();
    reads = sTouchReads;
    buttons("PS TV");
    centre();
    touchFor(3, 300, &l2, &r2);
    check(l2 == 0 && r2 == 0 && sTouchReads == reads, "PS TV", "the rear pad is not read", sTouchReads, reads);
    check(!sFrontAsked, "readVitaPad", "the front pad is not used", sFrontAsked, 0);
    if (!sFailed) puts("PASS rear_tap");
    return sFailed;
}
