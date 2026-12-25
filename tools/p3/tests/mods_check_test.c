/* p4mods_check_file (src/platform/files/mods_check.c) on synthetic sound files, no disc: each format whole, cut, zero-filled at its end and larger
 * than the game's room. modgate.sh builds and runs it.
 *
 *   mods_check_test FILE     FILE is written over */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mods_check.h"

static unsigned char image[0xb0000];
static const char *file;
static int checks, failures;

static void le(size_t at, uint32_t v) { for (int i = 0; i < 4; i++) image[at + (size_t)i] = (unsigned char)(v >> 8 * i); }
static void be(size_t at, uint32_t v) { for (int i = 0; i < 4; i++) image[at + (size_t)i] = (unsigned char)(v >> (24 - 8 * i)); }

/* `want`: a part of the reason, or NULL for a file that passes */
static void expect(int line, const char *key, size_t size, const char *want)
{
    P4ModsCheckCost cost = {0};
    char why[160] = "";
    FILE *f = fopen(file, "wb");
    if (f == NULL || fwrite(image, 1, size, f) != size || fclose(f) != 0) { fprintf(stderr, "cannot write %s\n", file); exit(2); }
    const int rc = p4mods_check_file(file, key, why, sizeof why, &cost);
    checks++;
    if (want ? rc != -1 || strstr(why, want) == NULL : rc != 0) {
        failures++;
        fprintf(stderr, "mods_check_test: FAIL line %d: %s: rc %d, \"%s\", expected \"%s\"\n", line, key, rc, why, want ? want : "no error");
    }
}
#define EXPECT(key, size, want) expect(__LINE__, key, size, want)

/* `count` sounds of 3000 bytes; the size of the archive */
static size_t afs(uint32_t count)
{
    size_t at = (8 + 8 * (size_t)count + 2047) / 2048 * 2048;
    memset(image, 0, sizeof image);
    memcpy(image, "AFS", 4);
    le(4, count);
    for (uint32_t i = 0; i < count; i++, at += 4096) {
        le(8 + 8 * i, (uint32_t)at);
        le(12 + 8 * i, 3000);
        if (at + 4096 <= sizeof image) image[at] = 0x80;
    }
    return at;
}

/* two sounds of 100 bytes at `base`; the size of the ACX */
static size_t acx(size_t base)
{
    be(base, 0);
    be(base + 4, 2);
    for (uint32_t i = 0; i < 2; i++) {
        be(base + 8 + 8 * i, 32 + 100 * i);
        be(base + 12 + 8 * i, 100);
        image[base + 32 + 100 * i] = 0x80;
    }
    return 232;
}

static size_t member(size_t at, const char *name, uint32_t size)
{
    snprintf((char *)image + at, 252, "%s", name);
    le(at + 252, size);
    return at + 256;
}

static size_t padded(size_t size) { return (size + 63) / 64 * 64; }

static size_t bank(const char *type, uint32_t size)
{
    memset(image, 0, sizeof image);
    memcpy(image, "IECSsreV", 8);
    memcpy(image + 16, type, 8);
    le(28, size);
    return size;
}

int main(int argc, char **argv)
{
    size_t size, voices, samples;

    if (argc < 2) return 2;
    file = argv[1];

    EXPECT("DATA/SOUND/README.TXT", 0, NULL);

    size = afs(130); /* more than one read of the table */
    EXPECT("DATA/SOUND/V100001.AFS", size, NULL);
    EXPECT("DATA/SOUND/V100001.AFS", size / 2, "ends too early");
    EXPECT("DATA/SOUND/V100001.AFS", 500, "ends too early");
    image[size - 4096] = 0;
    EXPECT("DATA/SOUND/V100001.AFS", size, "last sound is empty");
    size = afs(3);
    le(8 + 8, 0x2800);
    EXPECT("DATA/SOUND/V100001.AFS", size, "not where the game looks");
    memset(image, 0, 4);
    EXPECT("DATA/SOUND/V100001.AFS", size, "not an AFS");
    afs(1002); /* (0x8f0 - 284) / 2 */
    EXPECT("DATA/SOUND/V100001.AFS", sizeof image, "ends too early"); /* the count passes */
    afs(1003);
    EXPECT("DATA/SOUND/V100001.AFS", sizeof image, "more sounds than the game has room for");
    afs(281); /* (0x34c - 284) / 2 is 280 */
    EXPECT("DATA/SOUND/V490001.AFS", sizeof image, "more sounds than the game has room for");
    afs(0);
    EXPECT("DATA/SOUND/V100001.AFS", 2048, "or none");

    memset(image, 0, sizeof image);
    size = acx(0);
    EXPECT("BTL/X.ACX", size, NULL);
    EXPECT("BTL/X.ACX", size - 50, "cut off");
    EXPECT("BTL/X.ACX", 4, "cut off");
    image[132] = 0;
    EXPECT("BTL/X.ACX", size, "last voice is empty");
    be(4, 1025);
    EXPECT("BTL/X.ACX", sizeof image, "voices are damaged");

    /* a plain archive: one member of voices */
    memset(image, 0, sizeof image);
    voices = member(0, "voice.acx", 232);
    size = padded(voices + acx(voices)) + 256;
    EXPECT("BTL/SND_BENC/A.PAC", size, NULL);
    EXPECT("BTL/SND_BENC/A.PAK", size, NULL);
    EXPECT("BTL/SND_BENC/A.PAC", 300, "ends too early");
    image[voices + 132] = 0;
    EXPECT("BTL/SND_BENC/A.PAC", size, "last voice is empty");
    EXPECT("BTL/MODEL/PACK/BC001F.PAC", size, "last voice is empty");
    image[voices + 132] = 0x80;
    EXPECT("BTL/MODEL/PACK/BC001F.PAC", size, "a part of it is missing"); /* a battle model has two members */

    /* an enemy model: a model, then a bank of three members */
    memset(image, 0, sizeof image);
    size = padded(member(0, "em001.rmd", 64) + 64);
    voices = member(size, "em001.se", 0);
    samples = member(voices, "a.hd", 64) + 64;
    size = padded(member(samples, "a.bd", 0x19000) + 0x19000);
    size = padded(member(size, "a.sq", 64) + 64);
    le(voices - 4, (uint32_t)(size - voices));
    EXPECT("BTL/MODEL/PACK/EM001.PAC", size, NULL);
    le(samples + 252, 0x19001);
    EXPECT("BTL/MODEL/PACK/EM001.PAC", size, "larger than the game has room for");
    le(voices - 4, 576); /* its second member ends it */
    le(samples + 252, 0);
    EXPECT("BTL/MODEL/PACK/EM001.PAC", size, "is missing");

    memset(image, 1, sizeof image);
    EXPECT("DATA/SOUND/SPU/BSE.BD", 0xaf000, NULL);
    EXPECT("DATA/SOUND/SPU/BSE.BD", 0xaf001, "larger than the game has room for");
    EXPECT("DATA/SOUND/SPU/COMSE.BD", 0x96000, NULL);
    EXPECT("DATA/SOUND/SPU/COMSE.BD", 0x96001, "larger than the game has room for");
    EXPECT("DATA/SOUND/SPU/COMSE.BD", 0, "it is empty");
    size = bank("IECSdaeH", 0x10000);
    EXPECT("DATA/SOUND/SPU/BSE.HD", size, NULL);
    EXPECT("DATA/SOUND/SPU/BSE.HD", size - 1, "ends too early");
    EXPECT("DATA/SOUND/SPU/BSE.SQ", size, "not a sound bank");
    EXPECT("DATA/SOUND/SPU/BSE.HD", bank("IECSdaeH", 0x10010), "larger than the game has room for");
    size = bank("IECSuqeS", 0x2de0);
    EXPECT("DATA/SOUND/SPU/BSE.SQ", size, NULL);
    EXPECT("DATA/SOUND/SPU/BSE.SQ", size / 2, "ends too early");
    EXPECT("DATA/SOUND/SPU/BSE.SQ", 16, "ends too early");

    remove(file);
    printf("mods_check_test: %s (%d checks, %d failed)\n", failures ? "FAILED" : "ok", checks, failures);
    return failures != 0;
}
