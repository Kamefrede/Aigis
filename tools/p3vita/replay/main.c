/* The capture replay app: reads a recorded flip (format 4) and the optional compiler bisect request from ux0:data/p3replay, and hands them to
 * the GXM back half (src/render/gxm/). */
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#include "gxm.h"

#define DATA_DIR "ux0:data/p3replay"
#define CAPTURE DATA_DIR "/date94-1583-v4fmt.p3f"
#define VARIANT_FILE DATA_DIR "/variant.txt"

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

int main(void)
{
    size_t size = 0;

    sceIoMkdir(DATA_DIR, 0777);
    sceIoMkdir(DATA_DIR "/gxp", 0777);
    char *variant = (char *)read_file(VARIANT_FILE, &size);
    if (variant != NULL) {
        size_t length = 0;
        while (length < size && !isspace((unsigned char)variant[length])) length++;
        char name[48];
        snprintf(name, sizeof name, "%.*s", (int)length, variant);
        p3gxm_compile_variant(name);
        sceKernelExitProcess(0);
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
