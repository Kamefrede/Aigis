/* The capture replay app: reads a recorded flip and the optional compiler bisect or bench request from ux0:data/p3replay, and hands them to
 * the GXM back half (src/render/gxm/). bench.txt names a capture in that folder (one word) and runs the GPU cost bench on it instead;
 * the numbers after it are the bench's sweep stops (draw indices, ascending; tools/p3vita/gpu-sweep.py stops), and the words floats, maps,
 * haze and programs ask for those groups of variants (P3GXM_BENCH_FLOATS and so on).
 * live.txt runs the capture through the live path instead (p3gxm_live_open, p3gxm_live_frame LIVE_FRAMES times, a shot of the last frame
 * as live.png): its first word "live" sends the capture's assets once and then only its draws, as a live flip does once its assets are
 * resident; "churn" sends the whole capture every frame and rewinds the asset numbers first, so every frame replaces, and frees, the
 * assets of the frame before while that frame may still be on the GPU (design-pipeline test 2). Later words NAME=VALUE are set in the
 * environment first (the Vita has none), for the back half's switches. fusion.txt names captures in that folder (words) and runs the fusion
 * probe on each (p3gxm_fusion_probe), logging to fusion.log, whose last line starts "fusion probe:" (tools/p3vita/fusion-probe/). */
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gxm.h"
#include "p4pkt.h"

#define DATA_DIR "ux0:data/p3replay"
#define CAPTURE DATA_DIR "/date94-1583-v4fmt.p3f"
#define VARIANT_FILE DATA_DIR "/variant.txt"
#define BENCH_FILE DATA_DIR "/bench.txt"
#define BENCH_LOG DATA_DIR "/bench.log"
#define LIVE_FILE DATA_DIR "/live.txt"
#define FUSION_FILE DATA_DIR "/fusion.txt"
#define FUSION_LOG DATA_DIR "/fusion.log"
#define LIVE_FRAMES 300
#define MAX_STOPS 256

/* gxm.c stamps a movie picture with the game's flip count, and logs the display clock against the game's host clock (os_vita.c's); the
 * replay app has no game and no movie. */
uint32_t p4pc_flip_count(void);
uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void);
uint64_t p4_os_now_ns(void) { return (uint64_t)sceKernelGetProcessTimeWide() * 1000u; }

/* The block counter's flip word (tools/p3vita/blockprof.py): the live loop's frames. */
volatile uint32_t p3live_flips;

/* A P3GXM_BENCH_ group by its word in bench.txt; 0 for any other word. */
static unsigned bench_group(const char *word)
{
    static const struct {
        const char *word;
        unsigned group;
    } kGroups[] = {{"floats", P3GXM_BENCH_FLOATS}, {"maps", P3GXM_BENCH_MAPS}, {"haze", P3GXM_BENCH_HAZE}, {"programs", P3GXM_BENCH_PROGRAMS}};
    for (unsigned g = 0; g < sizeof kGroups / sizeof *kGroups; g++)
        if (strcmp(word, kGroups[g].word) == 0) return kGroups[g].group;
    return 0;
}

static uint8_t *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    *size = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *data = malloc(*size);
    if (data != NULL && fread(data, 1, *size, f) != *size) {
        free(data);
        data = NULL;
    }
    fclose(f);
    return data;
}

/* The first word of a small text file into word; 0 when there is no file. */
static int first_word(const char *path, char *word, size_t size)
{
    size_t bytes = 0;
    char *text = (char *)read_file(path, &bytes);
    if (text == NULL) return 0;
    size_t length = 0;
    while (length < bytes && !isspace((unsigned char)text[length])) length++;
    snprintf(word, size, "%.*s", (int)length, text);
    free(text);
    return 1;
}

/* The stream without its asset chunks. */
static size_t strip_assets(const uint8_t *data, size_t size, uint8_t *out)
{
    size_t n = 0;
    for (size_t at = 0; at + sizeof(P4PktChunk) <= size;) {
        const P4PktChunk *c = (const P4PktChunk *)(data + at);
        const size_t whole = sizeof *c + c->size;
        if (c->tag != P4PKT_RASTER && c->tag != P4PKT_GEOMETRY && c->tag != P4PKT_RELEASE) {
            memcpy(out + n, data + at, whole);
            n += whole;
        }
        at += whole;
    }
    return n;
}

/* The fusion probe over every capture fusion.txt names. The last line gives each P3GXM_FUSE mode's verdict over all of them, and the mode
 * to build with: the first that passed everywhere (bit 1 << mode of p3gxm_fusion_probe). */
static void fusion_probe(char *names)
{
    p3gxm_log_to(FUSION_LOG);
    int exact = 2 | 4 | 8, probed = 0;
    for (const char *name = strtok(names, " \t\r\n"); name != NULL; name = strtok(NULL, " \t\r\n")) {
        char path[128];
        size_t size = 0;
        snprintf(path, sizeof path, DATA_DIR "/%s", name);
        uint8_t *data = read_file(path, &size);
        const int got = data != NULL ? p3gxm_fusion_probe(data, size, name) : -1;
        if (got < 0) p3gxm_say("fusion %s: no verdict (%s)\n", name, data == NULL ? "no such file" : "nothing drawn, or the control differed");
        exact &= got < 0 ? 0 : got;
        probed++;
    }
    const int mode = exact & 2 ? 1 : exact & 4 ? 2 : exact & 8 ? 3 : 0;
    char build[40] = "";
    if (mode != 0) snprintf(build, sizeof build, "; build with -DP3GXM_FUSE=%d", mode);
    p3gxm_say("fusion probe: %s over %d captures: raw %s, round %s, floor %s%s\n", mode != 0 ? "PASS" : "FAIL", probed, exact & 2 ? "PASS" : "FAIL",
              exact & 4 ? "PASS" : "FAIL", exact & 8 ? "PASS" : "FAIL", build);
}

static void live_loop(const char *mode, const uint8_t *data, size_t size)
{
    const int churn = strcmp(mode, "churn") == 0;
    p3gxm_live_open(1, 0, 0);
    p3gxm_live_frame(data, size, 0);
    uint8_t *draws = malloc(size);
    const size_t drawBytes = churn ? size : strip_assets(data, size, draws);
    p3gxm_say("p3replay: live loop (%s), %u of %u bytes a frame\n", mode, (unsigned)drawBytes, (unsigned)size);
    for (int f = 0; f < LIVE_FRAMES; f++) {
        if (churn) p3gxm_live_rewind_assets();
        p3gxm_live_frame(churn ? data : draws, drawBytes, (uint32_t)f + 1u);
        p3live_flips++;
    }
    p3gxm_live_shot(DATA_DIR "/live.png");
    p3gxm_live_close();
    p3gxm_say("p3replay: live loop done, %u frames\n", (unsigned)p3live_flips + 1u);
}

int main(void)
{
    size_t size = 0;

    sceIoMkdir(DATA_DIR, 0777);
    sceIoMkdir(DATA_DIR "/gxp", 0777);
    char name[48];
    if (first_word(VARIANT_FILE, name, sizeof name)) {
        p3gxm_compile_variant(name);
        sceKernelExitProcess(0);
    }
    size_t fusionBytes = 0;
    char *fusion = (char *)read_file(FUSION_FILE, &fusionBytes);
    if (fusion != NULL) {
        fusion = realloc(fusion, fusionBytes + 1);
        fusion[fusionBytes] = '\0';
        fusion_probe(fusion);
        sceKernelExitProcess(0);
        return 0;
    }
    char capture[128];
    size_t benchBytes = 0;
    char *bench = (char *)read_file(BENCH_FILE, &benchBytes);
    if (bench != NULL) {
        bench = realloc(bench, benchBytes + 1);
        bench[benchBytes] = '\0';
        p3gxm_log_to(BENCH_LOG);
        const char *word = strtok(bench, " \t\r\n");
        snprintf(name, sizeof name, "%s", word != NULL ? word : "");
        static unsigned stops[MAX_STOPS];
        unsigned stopCount = 0, asks = 0;
        for (word = strtok(NULL, " \t\r\n"); word != NULL; word = strtok(NULL, " \t\r\n")) {
            const unsigned group = bench_group(word);
            asks |= group;
            if (group == 0 && !isdigit((unsigned char)*word)) p3gxm_say("p3replay: bench.txt: unknown word %s\n", word);
            else if (group == 0 && stopCount < MAX_STOPS) stops[stopCount++] = (unsigned)strtoul(word, NULL, 10);
        }
        snprintf(capture, sizeof capture, DATA_DIR "/%s", name);
        uint8_t *data = read_file(capture, &size);
        if (data == NULL) {
            p3gxm_say("p3replay: no capture at %s\n", capture);
            return 1;
        }
        const int rc = p3gxm_bench(data, size, capture, stops, stopCount, asks);
        sceKernelExitProcess(0);
        return rc;
    }
    uint8_t *data = read_file(CAPTURE, &size);
    if (data == NULL) {
        p3gxm_say("p3replay: no capture at %s\n", CAPTURE);
        return 1;
    }
    size_t liveBytes = 0;
    char *live = (char *)read_file(LIVE_FILE, &liveBytes);
    if (live != NULL) {
        live = realloc(live, liveBytes + 1);
        live[liveBytes] = '\0';
        const char *mode = strtok(live, " \t\r\n");
        for (char *word = strtok(NULL, " \t\r\n"); word != NULL; word = strtok(NULL, " \t\r\n")) {
            char *equals = strchr(word, '=');
            if (equals == NULL) continue;
            *equals = '\0';
            setenv(word, equals + 1, 1);
            p3gxm_say("p3replay: %s=%s\n", word, equals + 1);
        }
        live_loop(mode != NULL ? mode : "live", data, size);
        sceKernelExitProcess(0);
        return 0;
    }
    const int rc = p3gxm_replay(data, size, CAPTURE);
    sceKernelExitProcess(0);
    return rc;
}
