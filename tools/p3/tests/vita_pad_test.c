/* The Vita's controls as a player uses them. A made-up hand gives sceCtrl its samples; the port reads them (pad_sdl.c), packs them (ps2_pad.c), and the game's own
 * code takes the packet (decomp/src/h_pad.c, then the field's pad task, vita_pad_game.c). The same hand on a PS2's DualShock 2 is the measure: every frame's
 * presses, edges and repeats must be the same. The rear pad has its own test (rear_tap_test.c). Run by vita_pad_test.sh; -v prints the tables. */
#include "../../../src/platform/pad/pad_sdl.c"

#include <stdarg.h>
#include <sys/mman.h>

#include "vita_pad_game.h"

int32_t func_005119e0(int32_t port, int32_t slot, uint8_t *packet);

#define SAMPLE_US 16683u /* both consoles sample the pad once a vertical blank */
#define FRAME_US 33367u
#define MS 1000u
#define FRAMES 90
#define FOREVER 100000

static int sFailed, sVerbose;

static void fail(const char *name, const char *format, ...)
{
    va_list args;

    printf("FAIL %s: ", name);
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
    sFailed = 1;
}

/* ---- the hand ---- */
static const struct Button { const char *name; uint32_t vita; uint16_t game; } kButtons[] = {
    {"up", SCE_CTRL_UP, GAME_UP}, {"down", SCE_CTRL_DOWN, GAME_DOWN}, {"left", SCE_CTRL_LEFT, GAME_LEFT}, {"right", SCE_CTRL_RIGHT, GAME_RIGHT},
    {"cross", SCE_CTRL_CROSS, GAME_CROSS}, {"circle", SCE_CTRL_CIRCLE, GAME_CIRCLE}, {"square", SCE_CTRL_SQUARE, GAME_SQUARE},
    {"triangle", SCE_CTRL_TRIANGLE, GAME_TRIANGLE}, {"L1", SCE_CTRL_L1, GAME_L1}, {"R1", SCE_CTRL_R1, GAME_R1}, {"START", SCE_CTRL_START, GAME_START},
    {"SELECT", SCE_CTRL_SELECT, GAME_SELECT}, /* those of the handheld; the rest are a PS TV controller's */
    {"L2", SCE_CTRL_L2, GAME_L2}, {"R2", SCE_CTRL_R2, GAME_R2}, {"L3", SCE_CTRL_L3, GAME_L3}, {"R3", SCE_CTRL_R3, GAME_R3},
};
enum { UP, DOWN, LEFT, RIGHT, CROSS, CIRCLE, SQUARE, TRIANGLE, L1, R1, START, SELECT, L2, R2, L3, R3, BUTTONS };

typedef struct { int button; unsigned from, to; } Press; /* microseconds */
typedef struct {
    Press press[4];
    int presses;
    int lx, ly, rx, ry;        /* away from the middle, -128 to 127 */
    unsigned gapFrom, gapTo;   /* the game does not run: the console sleeps, or a dialog holds it */
} Hand;

static const Hand *sHand;
static uint64_t sNow;

static SceCtrlData sampled(void)
{
    const uint64_t at = sNow / SAMPLE_US * SAMPLE_US;
    SceCtrlData data = {.lx = (uint8_t)(128 + sHand->lx), .ly = (uint8_t)(128 + sHand->ly), .rx = (uint8_t)(128 + sHand->rx), .ry = (uint8_t)(128 + sHand->ry)};

    for (int i = 0; i < sHand->presses; i++) {
        const Press *p = &sHand->press[i];

        if (at >= p->from && at < p->to) data.buttons |= kButtons[p->button].vita;
    }
    return data;
}

int sceCtrlSetSamplingModeExt(SceCtrlPadInputMode mode) { (void)mode; return 0; }
static int sPsTv;
int sceCtrlIsMultiControllerSupported(void) { return sPsTv; }
int sceCtrlPeekBufferPositiveExt2(int port, SceCtrlData *data, int count) { (void)port, (void)count; *data = sampled(); return 1; }
int sceRtcGetCurrentTick(SceRtcTick *tick) { tick->tick = sNow; return 0; }
int sceTouchGetPanelInfo(SceUInt32 port, SceTouchPanelInfo *info) { (void)port; *info = (SceTouchPanelInfo){.maxAaX = 1919}; return 0; }
int sceTouchSetSamplingState(SceUInt32 port, SceTouchSamplingState state) { (void)port, (void)state; return 0; }
int sceTouchPeek(SceUInt32 port, SceTouchData *data, SceUInt32 count) { (void)port, (void)data, (void)count; return 0; }
int sceTouchRead(SceUInt32 port, SceTouchData *data, SceUInt32 count) { (void)port, (void)data, (void)count; return 0; }

/* The packet of a DualShock 2 in the same hand: the sticks as they are, and the d-pad on its buttons only. */
static int32_t dualshock(int32_t port, int32_t slot, uint8_t *packet)
{
    const SceCtrlData data = sampled();
    unsigned held = 0;

    (void)slot;
    if (port != 0) return 0;
    for (int i = 0; i < BUTTONS; i++) if (data.buttons & kButtons[i].vita) held |= kButtons[i].game;
    memset(packet, 0, 32);
    packet[1] = 0x79;
    packet[2] = (uint8_t)~(held >> 8);
    packet[3] = (uint8_t)~held;
    packet[4] = data.rx, packet[5] = data.ry, packet[6] = data.lx, packet[7] = data.ly;
    return 32;
}

/* ---- what the port's files call and this test does not play ---- */
int p4_battle_sim_renderless;
void p4_settings_service(void) {}
uint32_t p3_no_counterpart_soft(uint32_t address, const char *site) { (void)site; return address; }
int p4pc_input_script_active(void) { return 0; }
uint16_t p4pc_input_script_buttons(uint32_t flip) { (void)flip; return 0; }

/* ---- playing it ---- */
#define FRAME_COUNT ((uint32_t *)0x007CE108u) /* the game's, which the pad's start-up waits on */

static void start(GamePadRead read)
{
    static const Hand kNothing;

    sHand = &kNothing;
    game_start(read);
    for (int i = 0; i < 20; i++, ++*FRAME_COUNT) game_frame();
}

static int play(const Hand *hand, GamePadRead read, unsigned phase, GamePad *frames)
{
    int n = 0;

    start(read);
    sHand = hand;
    for (int i = 0; i < FRAMES; i++) {
        sNow = phase + (uint64_t)i * FRAME_US;
        if (sNow >= hand->gapFrom && sNow < hand->gapTo) continue;
        frames[n++] = game_frame();
        ++*FRAME_COUNT;
    }
    return n;
}

static int presses(const GamePad *frames, int n, uint16_t bits)
{
    int count = 0;

    for (int i = 0; i < n; i++) count += (frames[i].justPressed & bits) != 0;
    return count;
}

/* The same hand on both, the game's frames anywhere between the samples. The menus read both sets of a frame, so both must be the PS2's. */
static void same(const char *name, const Hand *hand)
{
    static GamePad vita[FRAMES], ps2[FRAMES];

    for (unsigned phase = 0; phase < FRAME_US; phase += 3000u) {
        const int n = play(hand, dualshock, phase, ps2);

        play(hand, func_005119e0, phase, vita);
        for (int i = 0; i < n; i++) {
            const GamePad *v = &vita[i], *p = &ps2[i];

            if (v->pressed != p->pressed || v->justPressed != p->justPressed || v->repeat != p->repeat || v->stickPressed != p->stickPressed ||
                v->stickJustPressed != p->stickJustPressed || v->stickRepeat != p->stickRepeat) {
                fail(name, "frame %d: held %04x new %04x repeat %04x, of the stick %04x %04x %04x; a PS2 has %04x %04x %04x, %04x %04x %04x", i, v->pressed, v->justPressed,
                     v->repeat, v->stickPressed, v->stickJustPressed, v->stickRepeat, p->pressed, p->justPressed, p->repeat, p->stickPressed, p->stickJustPressed, p->stickRepeat);
                return;
            }
        }
        if (vita[n - 1].pressed != 0 && hand->press[0].to < FOREVER * MS) fail(name, "%04x sticks after its release", vita[n - 1].pressed);
    }
}

static void buttons(void)
{
    static const int kPairs[][2] = {{UP, CIRCLE}, {LEFT, CIRCLE}, {UP, CROSS}, {UP, L1}, {DOWN, L1}, {LEFT, R1}, {RIGHT, R1}, {L1, CIRCLE}, {R1, CIRCLE}, {UP, LEFT},
                                    {UP, RIGHT}, {DOWN, LEFT}, {DOWN, RIGHT}, {L1, R1}, {START, SELECT}, {CROSS, CIRCLE}, {UP, TRIANGLE}, {UP, SQUARE}};
    static const unsigned kHeld[] = {20, 60, 150, 700, 1500};
    char name[80];

    for (int b = 0; b < (sPsTv ? BUTTONS : L2); b++) {
        for (size_t i = 0; i < sizeof kHeld / sizeof kHeld[0]; i++) {
            const Hand hand = {.press = {{b, 200 * MS, (200 + kHeld[i]) * MS}}, .presses = 1};
            GamePad frames[FRAMES];
            const int n = play(&hand, func_005119e0, 0, frames);

            snprintf(name, sizeof name, "%s for %u ms", kButtons[b].name, kHeld[i]);
            same(name, &hand);
            if (kHeld[i] >= 60 && presses(frames, n, kButtons[b].game) != 1) fail(name, "%d presses", presses(frames, n, kButtons[b].game));
            for (int f = 0; f < n; f++) if (frames[f].pressed & ~kButtons[b].game) fail(name, "another button: %04x", frames[f].pressed);
        }
    }
    for (size_t i = 0; i < sizeof kPairs / sizeof kPairs[0]; i++) {
        const int a = kPairs[i][0], b = kPairs[i][1];
        const Hand hand = {.press = {{a, 200 * MS, 1800 * MS}, {b, 500 * MS, 900 * MS}, {b, 1100 * MS, 1200 * MS}}, .presses = 3};
        GamePad frames[FRAMES];
        const int n = play(&hand, func_005119e0, 0, frames);

        snprintf(name, sizeof name, "%s held, %s twice", kButtons[a].name, kButtons[b].name);
        same(name, &hand);
        if (presses(frames, n, kButtons[a].game) != 1 || presses(frames, n, kButtons[b].game) != 2) fail(name, "the wrong number of presses");
    }
}

/* A press shorter than the game's frame: found or lost with the moment it falls on, as on the PS2; from one frame on never lost. */
static void shortPresses(void)
{
    for (unsigned ms = 5; ms <= 45; ms += 5) {
        int tried = 0, found = 0;

        for (unsigned at = 0; at < FRAME_US; at += 500u, tried++) {
            const Hand hand = {.press = {{CROSS, 200 * MS + at, 200 * MS + at + ms * MS}}, .presses = 1};
            GamePad frames[FRAMES];
            int here, there;

            here = presses(frames, play(&hand, func_005119e0, 0, frames), GAME_CROSS);
            there = presses(frames, play(&hand, dualshock, 0, frames), GAME_CROSS);
            if (here != there) fail("a short press", "%u ms: %d presses, on a PS2 %d", ms, here, there);
            found += here;
        }
        if (sVerbose) printf("a press of %2u ms reaches the game %3d times in 100\n", ms, found * 100 / tried);
        if (ms > 33 && found != tried) fail("a short press", "%u ms lost %d times", ms, tried - found);
    }
}

/* The frames at which a menu's cursor moves while a button is held. */
static void repeats(void)
{
    static const int kHeld[] = {DOWN, CROSS, L1};

    for (int s = 0; s < 4; s++) {
        const int b = s < 3 ? kHeld[s] : DOWN;
        const Hand hand = {.press = {{b, 0, FOREVER * MS}}, .presses = s < 3, .ly = s < 3 ? 0 : 127};
        GamePad frames[FRAMES];
        char got[200] = "";

        play(&hand, func_005119e0, 0, frames);
        for (int i = 0; i < 24; i++) {
            if ((frames[i].repeat | frames[i].stickRepeat) & kButtons[b].game) snprintf(got + strlen(got), sizeof got - strlen(got), " %d", i);
        }
        if (strcmp(got, " 0 7 10 13 16 19 22") != 0) fail("repeat", "%s%s moves the cursor in frames%s", s < 3 ? "" : "stick ", kButtons[b].name, got);
        if (sVerbose) printf("%s%s held moves the cursor in frames%s\n", s < 3 ? "" : "stick ", kButtons[b].name, got);
    }
}

/* ---- the sticks ---- */
static GameField field(const Hand *hand, GamePadRead read, int invert)
{
    start(read);
    sHand = hand;
    for (sNow = 0; sNow < 3u * FRAME_US; sNow += FRAME_US) game_frame();
    return game_field(invert);
}

/* The hand at `away` of 127 in a direction (degrees, 0 up, clockwise); the Vita's stick moves in a circle, as the DualShock's. */
static Hand pushed(int away, int degrees)
{
    const double angle = degrees * M_PI / 180.0;

    return (Hand){.lx = (int)lround(away * sin(angle)), .ly = (int)lround(-away * cos(angle))};
}

static const char *pace(float speed) { return speed == 0.0f ? "stands" : speed <= 13.0f ? "walks" : "runs"; }

static void setSticks(const char *scale, const char *dead)
{
    setenv("P4PC_AXIS_SCALE", scale, 1);
    setenv("P4PC_STICK_DEADZONE", dead, 1);
    p4pc_pad_reload_bindings();
}

/* The first deflection in a direction from which the hero walks, and runs; 128 when never. */
static void thresholds(GamePadRead read, int degrees, int *walk, int *run)
{
    *walk = *run = 128;
    for (int away = 127; away >= 0; away--) {
        const Hand hand = pushed(away, degrees);
        const float speed = field(&hand, read, 0).speed;

        if (speed > 0.0f) *walk = away;
        if (speed > 13.0f) *run = away;
    }
}

static void sticks(void)
{
    static const struct { const char *scale, *dead; int runs; } kSettings[] = {{"1.33", "0", 1}, {"1.33", "20", 1}, {"1.33", "50", 1}, {"1.0", "0", 1}, {"2.0", "0", 1}, {"0.9", "0", 0}, {"0.5", "0", 0}};

    for (size_t s = 0; s < sizeof kSettings / sizeof kSettings[0]; s++) {
        char name[60];

        snprintf(name, sizeof name, "axis_scale %s, deadzone %s", kSettings[s].scale, kSettings[s].dead);
        setSticks(kSettings[s].scale, kSettings[s].dead);
        for (int degrees = 0; degrees < 360; degrees += 45) {
            int walk, run, ps2Walk, ps2Run;

            thresholds(func_005119e0, degrees, &walk, &run);
            thresholds(dualshock, degrees, &ps2Walk, &ps2Run);
            if (sVerbose) printf("%s, %3d degrees: walks from %3d, runs from %3d of 127; a PS2 from %3d and %3d\n", name, degrees, walk, run, ps2Walk, ps2Run);
            if (kSettings[s].runs != (run <= 127) && degrees % 90 == 0) fail(name, "%d degrees: runs from %d", degrees, run);
        }
    }
    setSticks("1.33", "0");
    for (int away = 0; away <= 20; away++) { /* a stick that does not come back to its middle */
        for (int degrees = 0; degrees < 360; degrees += 15) {
            Hand hand = pushed(away, degrees);
            GamePad frames[FRAMES];
            GameField f;

            hand.rx = hand.lx, hand.ry = hand.ly;
            f = field(&hand, func_005119e0, 0);
            if (f.speed != 0.0f || f.camera != 0.0f) fail("drift", "%d at %d degrees: %s, camera %.1f", away, degrees, pace(f.speed), f.camera);
            play(&hand, func_005119e0, 0, frames);
            if (frames[FRAMES - 1].stickPressed != 0) fail("drift", "%d at %d degrees moves a menu's cursor", away, degrees);
        }
    }
    for (int degrees = 0; degrees < 360; degrees += 45) { /* the way the hero faces is the hand's */
        for (int away = 64; away <= 127; away += 63) {
            const Hand hand = pushed(away, degrees);
            const float got = field(&hand, func_005119e0, 0).heading, want = field(&hand, dualshock, 0).heading;

            if (want != 0.0f && fabsf(remainderf(got - want, 360.0f)) > 1.0f) fail("heading", "%d at %d degrees: %.1f, a PS2 %.1f", away, degrees, got, want);
        }
    }
    for (int side = -1; side <= 1; side += 2) { /* both ends of each axis give the whole range */
        const Hand hand = {.lx = side < 0 ? -128 : 127, .ly = side < 0 ? -128 : 127, .rx = side < 0 ? -128 : 127, .ry = side < 0 ? -128 : 127};
        GamePad frames[FRAMES];
        const uint8_t want = side < 0 ? 0 : 255;

        play(&hand, func_005119e0, 0, frames);
        if (frames[5].lx != want || frames[5].ly != want || frames[5].rx != want || frames[5].ry != want) fail("full", "%02x %02x %02x %02x", frames[5].lx, frames[5].ly, frames[5].rx, frames[5].ry);
    }
}

/* What the field does with a hand that holds more than one thing. */
static void together(void)
{
    static const struct { const char *name; Hand hand; } kHands[] = {
        {"d-pad up", {.press = {{UP, 0, FOREVER * MS}}, .presses = 1}},
        {"d-pad up and left", {.press = {{UP, 0, FOREVER * MS}, {LEFT, 0, FOREVER * MS}}, .presses = 2}},
        {"stick right, d-pad up", {.press = {{UP, 0, FOREVER * MS}}, .presses = 1, .lx = 127}},
        {"stick down, d-pad up", {.press = {{UP, 0, FOREVER * MS}}, .presses = 1, .ly = 127}},
        {"stick up, d-pad up", {.press = {{UP, 0, FOREVER * MS}}, .presses = 1, .ly = -128}},
        {"drift right, d-pad up", {.press = {{UP, 0, FOREVER * MS}}, .presses = 1, .lx = 20}},
        {"stick up, Circle", {.press = {{CIRCLE, 60 * MS, FOREVER * MS}}, .presses = 1, .ly = -128}},
        {"stick up, L1", {.press = {{L1, 0, FOREVER * MS}}, .presses = 1, .ly = -128}},
        {"stick up, R1", {.press = {{R1, 0, FOREVER * MS}}, .presses = 1, .ly = -128}},
        {"L1 and Circle", {.press = {{L1, 0, FOREVER * MS}, {CIRCLE, 0, FOREVER * MS}}, .presses = 2}},
        {"R1 and Circle", {.press = {{R1, 0, FOREVER * MS}, {CIRCLE, 0, FOREVER * MS}}, .presses = 2}},
        {"right stick left", {.rx = -128}},
        {"right stick right", {.rx = 127}},
        {"both sticks", {.ly = -128, .rx = 127}},
    };

    for (size_t i = 0; i < sizeof kHands / sizeof kHands[0]; i++) {
        for (int invert = 0; invert < 2; invert++) {
            const GameField v = field(&kHands[i].hand, func_005119e0, invert), p = field(&kHands[i].hand, dualshock, invert);

            if (sVerbose) printf("%s%s: %s at %.0f degrees, camera %+.0f, step %d\n", kHands[i].name, invert ? ", camera inverted" : "", pace(v.speed), v.heading, v.camera, v.step);
            if (strcmp(pace(v.speed), pace(p.speed)) != 0 || fabsf(remainderf(v.heading - p.heading, 360.0f)) > 1.0f || v.camera != p.camera || v.step != p.step) {
                fail(kHands[i].name, "%s at %.1f, camera %.1f, step %d; a PS2 %s at %.1f, %.1f, %d", pace(v.speed), v.heading, v.camera, v.step, pace(p.speed), p.heading, p.camera, p.step);
            }
        }
        same(kHands[i].name, &kHands[i].hand);
    }
}

/* The game stops for a second and a half: the console slept, or a dialog was over the game. */
static void gaps(void)
{
    const unsigned from = 500 * MS, to = 2000 * MS;
    const struct { const char *name; Press press[2]; int presses, wanted, held; } kGaps[] = {
        {"let go in the gap", {{CROSS, 400 * MS, 1000 * MS}}, 1, 1, 0},
        {"held through the gap", {{CROSS, 400 * MS, 2200 * MS}}, 1, 1, 1},
        {"pressed and let go in the gap", {{CROSS, 700 * MS, 1000 * MS}}, 1, 0, 0},
        {"pressed in the gap, held after it", {{CROSS, 1500 * MS, 2200 * MS}}, 1, 1, 1},
        {"let go and pressed again in the gap", {{CROSS, 400 * MS, 800 * MS}, {CROSS, 1500 * MS, 2200 * MS}}, 2, 1, 1},
        {"a direction let go in the gap", {{UP, 100 * MS, 1000 * MS}}, 1, 1, 0},
    };

    for (size_t i = 0; i < sizeof kGaps / sizeof kGaps[0]; i++) {
        const uint16_t bit = kButtons[kGaps[i].press[0].button].game;
        Hand hand = {.presses = kGaps[i].presses, .gapFrom = from, .gapTo = to};
        GamePad frames[FRAMES];
        int n, back = 0;

        memcpy(hand.press, kGaps[i].press, sizeof kGaps[i].press);
        n = play(&hand, func_005119e0, 0, frames);
        while (back * FRAME_US < from) back++;
        if (((frames[back].pressed & bit) != 0) != kGaps[i].held) fail(kGaps[i].name, "held in the first frame after: %04x", frames[back].pressed);
        if (presses(frames, n, bit) != kGaps[i].wanted) fail(kGaps[i].name, "%d presses", presses(frames, n, bit));
        if (frames[n - 1].pressed != 0 || frames[n - 1].stickPressed != 0) fail(kGaps[i].name, "sticks: %04x", frames[n - 1].pressed);
        same(kGaps[i].name, &hand);
    }
}

int main(int argc, char **argv)
{
    sVerbose = argc > 1 && strcmp(argv[1], "-v") == 0;
    if (mmap((void *)0x007CE000u, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == MAP_FAILED) {
        perror("the game's frame counter");
        return 2;
    }
    if (freopen("/dev/null", "w", stderr) == NULL) return 2; /* the port's own log */
    for (sPsTv = 0; sPsTv < 2; sPsTv++) {
        start(func_005119e0);
        if (sPsTv) vitaPadInit();
        buttons();
    }
    shortPresses();
    repeats();
    sticks();
    together();
    gaps();
    if (!sFailed) puts("PASS vita_pad");
    return sFailed;
}
