/* The disc image check: is this file a usable copy of the player's USA Persona 3 FES disc, and if not, what is wrong with it, in words a player can act on.
 *
 * One check for every place a disc image is taken: the desktop start (src/platform/config/p4iso.c), the Android game start (src/platform/android/android_main.c) and the
 * Android launcher's setup screen (src/platform/android/disc_check_jni.c, libdisccheck.so, which only the launcher loads). It reads a few sectors (the volume descriptor, the
 * root directory, the first bytes of the executable), never the whole disc, so it is fast on a 4.6 GB file behind a content:// descriptor.
 *
 * The rules, in this order (the first that fails names the problem):
 *   1. the stream's size is known, and the file is not too small to hold a volume descriptor (sector 16);
 *   2. an ISO 9660 primary volume descriptor is there ("CD001", 2048-byte blocks): else the file is not a plain .iso (a compressed CSO / CHD / ZIP is named as such);
 *   3. the size is a whole number of 2048-byte sectors: else it is a copy cut short (when the volume says it should be longer) or another image format;
 *   4. the root directory lists SLUS_216.21 (the US disc's executable): else it is another disc, or a copy cut short before its directory;
 *   5. SLUS_216.21 has a plausible size, lies inside the file and starts with the ELF magic.
 * A disc image that is shorter than its own volume descriptor says passes with a warning, not a failure: trimmed dumps exist, and when the executable is found the game is tried. One of
 * another size than the retail 4,594,302,976 bytes that is as long as its descriptor says is whole (a rebuilt image). Nothing here writes anything. */
#ifndef P4PC_PLATFORM_FILES_DISC_CHECK_H
#define P4PC_PLATFORM_FILES_DISC_CHECK_H

#include <stddef.h>
#include <stdio.h>

typedef enum {
    P4_DISC_OK = 0,      /* usable (possibly with a warning) */
    P4_DISC_UNREADABLE,  /* the file cannot be read (not there, no permission, not seekable) */
    P4_DISC_TOO_SMALL,   /* too short to hold a disc's first sectors: empty, a stub or the start of a copy */
    P4_DISC_NOT_ISO,     /* no ISO 9660 volume: not a plain .iso (or a compressed image) */
    P4_DISC_INCOMPLETE,  /* a copy cut short: shorter than the disc it holds, or cut inside its executable */
    P4_DISC_BAD_SECTORS, /* not a whole number of 2048-byte sectors, and not shorter than its disc: another image format */
    P4_DISC_DAMAGED,     /* a volume whose file list cannot be read */
    P4_DISC_WRONG_DISC,  /* a disc, but not the US Persona 3 FES: SLUS_216.21 is not in its root */
    P4_DISC_BAD_EXE      /* SLUS_216.21 is listed but is not a plausible game executable */
} P4DiscStatus;

typedef struct {
    P4DiscStatus status;
    long long file_size;            /* bytes; -1 when it could not be told */
    long long volume_bytes;         /* the size the volume descriptor states for the disc; 0 when there is no volume */
    long long exe_offset, exe_size; /* where SLUS_216.21 is in the file, once it was found; else 0 */
    char message[320];              /* status != P4_DISC_OK: what is wrong and what to do, plain English, as shown to the player; else "" */
    char warning[320];              /* status == P4_DISC_OK: a note for the player that does not stop the game, else "" */
} P4DiscReport;

/* Checks the disc image open as `fp` (read-only, seekable). Returns 0 when it is usable (`report->warning` may carry a note), else -1. Always fills `report`. `fp` is not closed, and its position is not kept. */
int p4_disc_check(FILE *fp, P4DiscReport *report);

/* How p4_disc_check sizes the file: `size_fn` returns its length in bytes, or -1. NULL (the default) seeks to the end with fseeko, which is
 * 32-bit on the Vita (newlib's off_t is long), where the game's start passes the OS layer's 64-bit size instead (p4iso.c). */
void p4_disc_set_size(long long (*size_fn)(FILE *fp));

/* "unreadable", "too-small", "not-iso", "incomplete", "bad-sectors", "damaged", "wrong-disc", "bad-exe" or "ok": for logs and the Java side. */
const char *p4_disc_status_name(P4DiscStatus status);

/* A size as a player reads it: "3.1 GB", "812 MB", "36 KB", "12 bytes" (decimal units, as a file manager shows them). */
void p4_disc_format_size(long long bytes, char *out, size_t cap);

#endif
