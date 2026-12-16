/* The capture replay app: reads a recorded flip and the optional compiler bisect or bench request from ux0:data/p3replay, and hands them to
 * the GXM back half (src/render/gxm/). bench.txt names a capture in that folder (one word) and runs the GPU cost bench on it instead. */
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#include "gxm.h"

#define DATA_DIR "ux0:data/p3replay"
#define CAPTURE DATA_DIR "/date94-1583-v4fmt.p3f"
#define VARIANT_FILE DATA_DIR "/variant.txt"
#define BENCH_FILE DATA_DIR "/bench.txt"
#define BENCH_LOG DATA_DIR "/bench.log"

/* gxm.c stamps a movie picture with the game's flip count; the replay app has no game and no movie. */
uint32_t p4pc_flip_count(void);
uint32_t p4pc_flip_count(void) { return 0; }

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
    char capture[128];
    if (first_word(BENCH_FILE, name, sizeof name)) {
        p3gxm_log_to(BENCH_LOG);
        snprintf(capture, sizeof capture, DATA_DIR "/%s", name);
        uint8_t *data = read_file(capture, &size);
        if (data == NULL) {
            p3gxm_say("p3replay: no capture at %s\n", capture);
            return 1;
        }
        const int rc = p3gxm_bench(data, size, capture);
        sceKernelExitProcess(0);
        return rc;
    }
    uint8_t *data = read_file(CAPTURE, &size);
    if (data == NULL) {
        p3gxm_say("p3replay: no capture at %s\n", CAPTURE);
        return 1;
    }
    const int rc = p3gxm_replay(data, size, CAPTURE);
    sceKernelExitProcess(0);
    return rc;
}
