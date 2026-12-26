/* The disc image check (disc_check.h): the rules, and the sentences a player is told. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

#include "disc_check.h"
#include "iso9660.h"
#include "p4pc/game_profile.h"

#define SECTOR 2048LL
#define PVD_SECTOR 16LL
/* An image cannot be a disc when it ends before its volume descriptor's sector does. */
#define MIN_IMAGE_BYTES ((PVD_SECTOR + 1) * SECTOR)
/* SLUS_216.21 is 9,096,860 bytes; the bounds only keep out what is plainly not an executable (a stub, or a length that cannot be real). */
#define EXE_MIN_BYTES (512LL << 10)
#define EXE_MAX_BYTES (64LL << 20)

typedef struct {
    long long offset, size;
    int found;
} ExeFind;

static void visit_root(void *ctx, const char *path, long long offset, long long size)
{
    ExeFind *f = ctx;

    if (!f->found && strcmp(path, P4_GAME_ELF) == 0) {
        f->offset = offset;
        f->size = size;
        f->found = 1;
    }
}

const char *p4_disc_status_name(P4DiscStatus status)
{
    switch (status) {
    case P4_DISC_OK: return "ok";
    case P4_DISC_UNREADABLE: return "unreadable";
    case P4_DISC_TOO_SMALL: return "too-small";
    case P4_DISC_NOT_ISO: return "not-iso";
    case P4_DISC_INCOMPLETE: return "incomplete";
    case P4_DISC_BAD_SECTORS: return "bad-sectors";
    case P4_DISC_DAMAGED: return "damaged";
    case P4_DISC_WRONG_DISC: return "wrong-disc";
    case P4_DISC_BAD_EXE: return "bad-exe";
    }
    return "unknown";
}

void p4_disc_format_size(long long bytes, char *out, size_t cap)
{
    if (bytes >= 1000000000LL) {
        snprintf(out, cap, "%.1f GB", (double)bytes / 1e9);
    } else if (bytes >= 1000000LL) {
        snprintf(out, cap, "%.0f MB", (double)bytes / 1e6);
    } else if (bytes >= 1000LL) {
        snprintf(out, cap, "%.0f KB", (double)bytes / 1e3);
    } else {
        snprintf(out, cap, "%lld bytes", bytes < 0 ? 0LL : bytes);
    }
}

/* The name of a compressed or archived format that starts with `head`, or NULL: those are the files a player most often picks by mistake. */
static const char *packed_format(const unsigned char *head)
{
    if (memcmp(head, "CISO", 4) == 0) return "CSO";
    if (memcmp(head, "ZISO", 4) == 0) return "ZSO";
    if (memcmp(head, "MComprHD", 8) == 0) return "CHD";
    if (memcmp(head, "PK\3\4", 4) == 0) return "ZIP";
    if (memcmp(head, "7z\xBC\xAF\x27\x1C", 6) == 0) return "7z";
    if (memcmp(head, "Rar!", 4) == 0) return "RAR";
    if (head[0] == 0x1f && head[1] == 0x8b) return "gzip";
    return NULL;
}

/* How long the disc should be, for "X of Y": what the volume says, else the retail size; 0 when neither is longer than the file. */
static long long whole_size(const P4DiscReport *r)
{
    if (r->volume_bytes > r->file_size) return r->volume_bytes;
    if (P4_GAME_DISC_BYTES > r->file_size) return P4_GAME_DISC_BYTES;
    return 0;
}

static void say_incomplete(P4DiscReport *r)
{
    char have[32], whole[32];
    long long total = whole_size(r);

    p4_disc_format_size(r->file_size, have, sizeof have);
    if (total > 0) {
        p4_disc_format_size(total, whole, sizeof whole);
        snprintf(r->message, sizeof r->message, "This file is incomplete: %s of %s. Copy it again.", have, whole);
    } else {
        snprintf(r->message, sizeof r->message, "This file is incomplete: it ends inside the disc. Copy it again.");
    }
}

static int fail(P4DiscReport *r, P4DiscStatus status, const unsigned char *head)
{
    char have[32], whole[32];

    r->status = status;
    switch (status) {
    case P4_DISC_UNREADABLE:
        snprintf(r->message, sizeof r->message, "Orpheus can't read this file. Check that it is still there, then pick it again.");
        break;
    case P4_DISC_TOO_SMALL:
        if (r->file_size <= 0) {
            snprintf(r->message, sizeof r->message, "This file is empty. Copy it again.");
        } else {
            p4_disc_format_size(r->file_size, have, sizeof have);
            p4_disc_format_size(P4_GAME_DISC_BYTES, whole, sizeof whole);
            snprintf(r->message, sizeof r->message, "This file is too small to be a disc image (%s of %s). If it should be the whole disc, copy it again.", have, whole);
        }
        break;
    case P4_DISC_NOT_ISO: {
        const char *packed = head != NULL ? packed_format(head) : NULL;

        if (packed != NULL) {
            snprintf(r->message, sizeof r->message, "This is a compressed %s file, not a plain .iso. Extract or convert it to a .iso first, then pick that.", packed);
        } else {
            snprintf(r->message, sizeof r->message, "This file isn't a disc image Orpheus can read. Pick the .iso of your " P4_GAME_SHORT_TITLE " (" P4_GAME_REGION ") disc.");
        }
        break;
    }
    case P4_DISC_INCOMPLETE:
        say_incomplete(r);
        break;
    case P4_DISC_BAD_SECTORS:
        p4_disc_format_size(r->file_size, have, sizeof have);
        snprintf(r->message, sizeof r->message,
                 "This file isn't a standard .iso disc image: its size (%s) isn't a whole number of 2048-byte sectors. Pick the .iso of your " P4_GAME_SHORT_TITLE " (" P4_GAME_REGION
                 ") disc, not a raw .bin copy.",
                 have);
        break;
    case P4_DISC_DAMAGED:
        snprintf(r->message, sizeof r->message, "This disc image looks damaged: its list of files can't be read. Copy it again.");
        break;
    case P4_DISC_WRONG_DISC:
        snprintf(r->message, sizeof r->message,
                 "This isn't the " P4_GAME_REGION_SHORT " " P4_GAME_SHORT_TITLE " disc (" P4_GAME_ELF " not found). Pick the .iso of your own " P4_GAME_REGION " disc (" P4_GAME_SERIAL ").");
        break;
    case P4_DISC_BAD_EXE:
        snprintf(r->message, sizeof r->message, "The game file on this disc image (" P4_GAME_ELF ") is damaged. Copy the disc image again.");
        break;
    case P4_DISC_OK:
        break;
    }
    return -1;
}

/* "4,594,302,976 bytes" */
static void exact_size(long long bytes, char *out, size_t cap)
{
    char digits[24];
    const int n = snprintf(digits, sizeof digits, "%lld", bytes);
    size_t at = 0;

    for (int i = 0; i < n && at + 9 < cap; i++) {
        if (i != 0 && (n - i) % 3 == 0) out[at++] = ',';
        out[at++] = digits[i];
    }
    snprintf(out + at, cap - at, " bytes");
}

/* An image's size and the size it is compared with: as a player reads them, or to the byte when the two would read the same
 * ("4.6 GB of 4.6 GB" says nothing). */
static void two_sizes(long long a, long long b, char *as, char *bs, size_t cap)
{
    p4_disc_format_size(a, as, cap);
    p4_disc_format_size(b, bs, cap);
    if (strcmp(as, bs) == 0) {
        exact_size(a, as, cap);
        exact_size(b, bs, cap);
    }
}

/* The note for an image that passes but ends before its own volume descriptor says. An image of another size than the retail disc's that is as long as
 * its descriptor says is whole: a rebuilt image, such as a community patch's. */
static void note_cut_short(P4DiscReport *r)
{
    char have[32], whole[32];

    if (r->volume_bytes <= r->file_size) {
        return;
    }
    two_sizes(r->file_size, r->volume_bytes, have, whole, sizeof have);
    snprintf(r->warning, sizeof r->warning, "This disc image looks cut short (%s of %s). Orpheus will try to start it, but if the game stops partway, copy the file again.", have, whole);
}

static long long (*sSize)(FILE *);

void p4_disc_set_size(long long (*size_fn)(FILE *fp))
{
    sSize = size_fn;
}

static long long stream_size(FILE *fp)
{
    off_t end;

    if (sSize != NULL) {
        return sSize(fp);
    }
    if (fseeko(fp, 0, SEEK_END) != 0) {
        return -1;
    }
    end = ftello(fp);
    return end < 0 ? -1 : (long long)end;
}

int p4_disc_check(FILE *fp, P4DiscReport *r)
{
    IsoVolumeInfo volume;
    ExeFind exe = {0, 0, 0};
    unsigned char head[16], magic[4];
    int walked;

    memset(r, 0, sizeof *r);
    r->file_size = -1;
    if (fp == NULL) {
        return fail(r, P4_DISC_UNREADABLE, NULL);
    }
    r->file_size = stream_size(fp);
    if (r->file_size < 0) {
        return fail(r, P4_DISC_UNREADABLE, NULL);
    }
    if (r->file_size < MIN_IMAGE_BYTES) {
        return fail(r, P4_DISC_TOO_SMALL, NULL);
    }
    if (iso_volume_info(fp, 0, &volume) != 0) {
        memset(head, 0, sizeof head);
        if (iso_read_at(fp, 0, head, sizeof head) != 0) {
            return fail(r, P4_DISC_UNREADABLE, NULL);
        }
        return fail(r, P4_DISC_NOT_ISO, head);
    }
    r->volume_bytes = volume.volume_bytes;
    if (r->file_size % SECTOR != 0) {
        return fail(r, r->volume_bytes > r->file_size ? P4_DISC_INCOMPLETE : P4_DISC_BAD_SECTORS, NULL);
    }
    walked = iso_walk_root(fp, 0, visit_root, &exe);
    if (walked != 0) {
        return fail(r, r->volume_bytes > r->file_size ? P4_DISC_INCOMPLETE : P4_DISC_DAMAGED, NULL);
    }
    if (!exe.found) {
        return fail(r, r->volume_bytes > r->file_size ? P4_DISC_INCOMPLETE : P4_DISC_WRONG_DISC, NULL);
    }
    if (exe.size < EXE_MIN_BYTES || exe.size > EXE_MAX_BYTES) {
        return fail(r, P4_DISC_BAD_EXE, NULL);
    }
    if (exe.offset < 0 || exe.offset + exe.size > r->file_size) {
        return fail(r, P4_DISC_INCOMPLETE, NULL);
    }
    r->exe_offset = exe.offset;
    r->exe_size = exe.size;
    if (iso_read_at(fp, exe.offset, magic, sizeof magic) != 0) {
        return fail(r, P4_DISC_UNREADABLE, NULL);
    }
    if (memcmp(magic, "\x7f" "ELF", 4) != 0) {
        return fail(r, P4_DISC_BAD_EXE, NULL);
    }
    r->status = P4_DISC_OK;
    note_cut_short(r);
    return 0;
}
