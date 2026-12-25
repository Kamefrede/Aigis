/* See mods_check.h. */
#include "mods_check.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "iso9660.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"

#define AFS_MEMBER_MAX 0x7fff800 /* a table entry holds the size in 65,535 sectors at most */
#define ACX_SOUNDS_MAX 1024      /* the disc's largest has 17 */
#define HEADER 256
/* The room of the sound banks (h_sndcom.c: H_SndCom_Init, sIopTransferStagingBuffer) */
#define ENEMY_SAMPLES_MAX 0x19000
#define COMSE_SAMPLES_MAX 0x96000
#define BSE_SAMPLES_MAX 0xaf000
#define BANK_HEADER_MAX 0x10000

typedef struct {
    FILE *fp;
    long long size;
    char *why;
    size_t cap;
    P4ModsCheckCost *cost;
} Archive;

static uint32_t le32(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t be32(const unsigned char *p) { return p[3] | (uint32_t)p[2] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[0] << 24; }

static int damaged(Archive *a, const char *what)
{
    snprintf(a->why, a->cap, "%s", what);
    return -1;
}

static int read_at(Archive *a, long long offset, void *out, size_t n)
{
    if (offset < 0 || offset + (long long)n > a->size) return damaged(a, "it ends too early");
    a->cost->bytes += (long long)n;
    return iso_read_at(a->fp, offset, out, n) == 0 ? 0 : damaged(a, "it cannot be read");
}

static int ends_with(const char *text, const char *suffix)
{
    const size_t n = strlen(text), m = strlen(suffix);
    if (n < m) return 0;
    for (size_t i = 0; i < m; i++) {
        char c = text[n - m + i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != suffix[i]) return 0;
    }
    return 1;
}

/* The members the game has room for: its table buffer is 284 bytes and 2 per member. */
static uint32_t afs_room(const char *key)
{
    static const struct { const char *name; uint32_t bytes; } buffers[] = {
        {"/V450001.AFS", 0xacc}, {"/V451001.AFS", 0x540}, {"/V452001.AFS", 0xa0c}, /* btlVoiceLoadAfs */
        {"/V490001.AFS", 0x34c},                                                   /* k_data.c, sSoundStreamWork */
    };
    uint32_t bytes = 0x8f0; /* gSndAfsDefaultPartitionWork, up to the next object */
    for (size_t i = 0; i < sizeof buffers / sizeof buffers[0]; i++)
        if (ends_with(key, buffers[i].name)) bytes = buffers[i].bytes;
    return (bytes - 284) / 2;
}

static int check_afs(Archive *a, const char *key)
{
    unsigned char table[8 * 128], sound[2];
    long long next = -1, last = -1;
    uint32_t count;

    if (read_at(a, 0, table, 8) != 0) return -1;
    if (memcmp(table, "AFS", 4) != 0) return damaged(a, "it is not an AFS archive");
    count = le32(table + 4);
    if (count == 0 || count > afs_room(key)) return damaged(a, "it holds more sounds than the game has room for, or none");
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t slot = i % 128, left = count - i;
        if (slot == 0 && read_at(a, 8 + 8LL * i, table, 8 * (left < 128 ? left : 128)) != 0) return -1;
        const long long offset = le32(table + 8 * slot), size = le32(table + 8 * slot + 4);
        if (size > AFS_MEMBER_MAX || offset + size > a->size) return damaged(a, "it ends too early");
        /* the game finds a sound by adding up the sizes before it (func_0053dd98) */
        if (offset % 2048 != 0 || (next >= 0 && offset != next)) return damaged(a, "its sounds are not where the game looks for them");
        next = offset + (size + 2047) / 2048 * 2048;
        if (size >= 2) last = offset;
    }
    /* a copy that stopped can have its full size and nothing at its end */
    if (last >= 0 && read_at(a, last, sound, 2) != 0) return -1;
    return last < 0 || (sound[0] == 0x80 && sound[1] == 0) ? 0 : damaged(a, "its last sound is empty");
}

/* An ACX of `size` bytes at `base`: a zero word, the count, then an offset and a size for each ADX sound, big-endian. */
static int check_acx(Archive *a, long long base, long long size)
{
    unsigned char table[8 * ACX_SOUNDS_MAX], sound[2];
    uint32_t count;

    if (size < 8) return damaged(a, "its voices are cut off");
    if (read_at(a, base, table, 8) != 0) return -1;
    count = be32(table + 4);
    if (be32(table) != 0 || count == 0 || count > ACX_SOUNDS_MAX || 8 + 8LL * count > size) return damaged(a, "its voices are damaged");
    if (read_at(a, base + 8, table, 8 * count) != 0) return -1;
    for (uint32_t i = 0; i < count; i++)
        if ((long long)be32(table + 8 * i) + be32(table + 8 * i + 4) > size) return damaged(a, "its voices are cut off");
    const uint32_t last = be32(table + 8 * (count - 1));
    if (be32(table + 8 * (count - 1) + 4) < 2) return 0;
    if (read_at(a, base + last, sound, 2) != 0) return -1;
    return sound[0] == 0x80 && sound[1] == 0 ? 0 : damaged(a, "its last voice is empty");
}

/* Members one after another, each behind a header with its name and, in the last word, its size; an empty name ends them. */
static int check_pac(Archive *a, const char *key, long long base, long long size, int enemy_bank)
{
    const int model = !enemy_bank && strncmp(key, "BTL/MODEL/PACK/", 15) == 0;
    long long pos = 0;
    int members = 0;

    while (size - pos >= HEADER) {
        unsigned char header[HEADER];
        char name[HEADER - 4 + 1];
        if (read_at(a, base + pos, header, sizeof header) != 0) return -1;
        if (header[0] == '\0') break;
        const long long bytes = le32(header + HEADER - 4);
        pos += HEADER;
        if (bytes > size - pos) return damaged(a, "it ends too early");
        memcpy(name, header, HEADER - 4);
        name[HEADER - 4] = '\0';
        if (ends_with(name, ".ACX") && check_acx(a, base + pos, bytes) != 0) return -1;
        if (enemy_bank && members == 1 && bytes > ENEMY_SAMPLES_MAX) return damaged(a, "its sounds are larger than the game has room for");
        if (model && members == 1 && ends_with(name, ".SE") && check_pac(a, key, base + pos, bytes, 1) != 0) return -1;
        pos += (bytes + 63) / 64 * 64;
        members++;
    }
    if (members == 0 && !model && !enemy_bank && size >= HEADER) return 0; /* the disc has empty ones */
    if (size - pos > 0 && size - pos < HEADER) return damaged(a, "it ends too early");
    /* the game takes a battle model's members, and a bank's, by their position */
    return (model && members < 2) || (enemy_bank && members < 3) ? damaged(a, "a part of it is missing") : 0;
}

static int check_samples(Archive *a, const char *key)
{
    const long long room = ends_with(key, "/COMSE.BD") ? COMSE_SAMPLES_MAX : ends_with(key, "/BSE.BD") ? BSE_SAMPLES_MAX : a->size;

    if (a->size == 0) return damaged(a, "it is empty");
    return a->size > room ? damaged(a, "its sounds are larger than the game has room for") : 0;
}

/* A bank's .HD or .SQ: a version chunk, then a chunk whose last word is the size of the file. */
static int check_bank(Archive *a, const char *type, long long room)
{
    unsigned char head[32];

    if (read_at(a, 0, head, sizeof head) != 0) return -1;
    if (memcmp(head, "IECSsreV", 8) != 0 || memcmp(head + 16, type, 8) != 0) return damaged(a, "it is not a sound bank");
    if (le32(head + 28) > a->size) return damaged(a, "it ends too early");
    return a->size > room ? damaged(a, "it is larger than the game has room for") : 0;
}

int p4mods_check_file(const char *host, const char *key, char *why, size_t cap, P4ModsCheckCost *cost)
{
    const int afs = ends_with(key, ".AFS"), acx = ends_with(key, ".ACX"), pac = ends_with(key, ".PAC") || ends_with(key, ".PAK");
    const int bd = ends_with(key, ".BD"), hd = ends_with(key, ".HD"), sq = ends_with(key, ".SQ");
    Archive a = {.why = why, .cap = cap, .cost = cost};
    P4OSFileIdentity identity;
    int rc;

    if (!afs && !acx && !pac && !bd && !hd && !sq) return 0;
    if ((a.fp = p4_os_fopen_rb(host)) == NULL) return damaged(&a, "it cannot be opened");
    cost->files++;
    a.size = p4_os_file_identity(a.fp, &identity) == 0 ? (long long)identity.size : 0;
    if (afs) rc = check_afs(&a, key);
    else if (acx) rc = check_acx(&a, 0, a.size);
    else if (pac) rc = check_pac(&a, key, 0, a.size, 0);
    else if (bd) rc = check_samples(&a, key);
    else rc = hd ? check_bank(&a, "IECSdaeH", BANK_HEADER_MAX) : check_bank(&a, "IECSuqeS", a.size);
    fclose(a.fp);
    return rc;
}
