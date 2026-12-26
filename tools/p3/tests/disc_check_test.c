/* The disc image check (src/platform/files/disc_check.c): every way a disc image can be wrong, on synthetic images, and what the player is told.
 *
 * Builds small ISO 9660 images in the working directory (sectors 0-15 empty, a primary volume descriptor at 16, a root directory at 18, an optional subdirectory at 19, the
 * executable at 20) and checks each case's status and its sentence, word for word (these are the sentences of the launcher's setup screen and of the game's message box):
 *   - a good image: passes; a whole image that is not the retail size: passes, no warning; the retail size exactly (a sparse 4,594,302,976-byte file, Linux hosts): passes, no warning;
 *   - truncated: ends inside a sector (the 3,142,743,584 bytes of Raikaru/Orpheus#1: a sparse file on Linux hosts), ends between sectors inside the executable, ends before the root directory;
 *   - not an ISO: random bytes, a CSO / ZIP / CHD header (named), an empty file, a stub, a volume whose blocks are not 2048 bytes;
 *   - another disc: the Persona 4 executable in the root, SLUS_216.21 only in a subdirectory;
 *   - a bad executable: too small, not an ELF; a size that is not a whole number of sectors with no shortfall (a raw .bin);
 *   - an executable named in lower case with a version suffix passes (the walker's names); a file that cannot be opened is "unreadable".
 * Prints "disc_check_test: ok (N checks)" and exits 0, or the failing lines and exits 1. With a disc image as the argument it also checks that real disc (passes, no warning) and a
 * copy of its first 64 MB made the reporter's length, and a sector shorter (Linux hosts: sparse copies; the executable is the last file of the retail disc, so both are cut inside it): the
 * files it writes are left in the working directory (disc_check_*.img), overwritten by the next run.
 * Links disc_check.c and iso9660.c only (no SDL, no settings). Run on a build host: tools/p3/tests/disc_check.sh. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "disc_check.h"
#include "p4pc/game_profile.h"

static int checks, failures;

#define CHECK(c)                                                         \
    do {                                                                 \
        checks++;                                                        \
        if (!(c)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                                  \
        }                                                                \
    } while (0)

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
    p[4] = (unsigned char)(v >> 24);
    p[5] = (unsigned char)(v >> 16);
    p[6] = (unsigned char)(v >> 8);
    p[7] = (unsigned char)v;
}

/* A directory record: `name` (NULL: the "." / "..": `dot`) of `length` bytes at sector `extent`. Returns its length. */
static unsigned dir_record(unsigned char *rec, unsigned extent, unsigned length, int is_dir, const char *name, unsigned dot)
{
    unsigned name_len = name != NULL ? (unsigned)strlen(name) : 1u, len = 33u + name_len;

    len += len & 1u;
    memset(rec, 0, len);
    rec[0] = (unsigned char)len;
    put32(rec + 2, extent);
    put32(rec + 10, length);
    rec[25] = is_dir ? 2 : 0;
    rec[32] = (unsigned char)name_len;
    if (name != NULL) {
        memcpy(rec + 33, name, name_len);
    } else {
        rec[33] = (unsigned char)dot;
    }
    return len;
}

enum { EXE_SECTORS = 300, EXE_BYTES = EXE_SECTORS * 2048 - 100, EXE_AT = 20 };

typedef struct {
    const char *exe_name;     /* the record of the executable (NULL: none) */
    int in_subdir;            /* the executable is in a subdirectory (sector 19), not the root */
    unsigned exe_bytes;       /* its size (0: EXE_BYTES) */
    int elf;                  /* its first bytes are the ELF magic */
    unsigned volume_sectors;  /* the volume size the descriptor claims (0: the image's own length) */
    unsigned block_size;      /* the descriptor's block size (0: 2048) */
    unsigned cut;             /* bytes dropped from the end of the file */
    unsigned extra;           /* bytes added to the end of the file */
} Spec;

static const Spec good = {"SLUS_216.21;1", 0, 0, 1, 0, 0, 0, 0};

/* Writes the image to `path`; returns the length it wrote, or 0. `want_len` > 0: the file is made that long afterwards (sparse where the system allows: POSIX hosts). */
static unsigned long long make_image(const char *path, Spec s, unsigned long long want_len)
{
    unsigned exe_bytes = s.exe_bytes != 0 ? s.exe_bytes : EXE_BYTES;
    unsigned total = (EXE_AT + (exe_bytes + 2047u) / 2048u) * 2048u + s.extra, pos = 0;
    unsigned char *img = calloc(total + 4096, 1);
    unsigned char *pvd;
    FILE *f;
    unsigned long long written = 0;

    if (img == NULL) {
        return 0;
    }
    pvd = img + 16 * 2048;
    pvd[0] = 1;
    memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    put32(pvd + 80, s.volume_sectors != 0 ? s.volume_sectors : total / 2048u);
    pvd[128] = (unsigned char)((s.block_size != 0 ? s.block_size : 2048u) & 0xff);
    pvd[129] = (unsigned char)((s.block_size != 0 ? s.block_size : 2048u) >> 8);
    dir_record(pvd + 156, 18, 2048, 1, NULL, 0);
    pos += dir_record(img + 18 * 2048 + pos, 18, 2048, 1, NULL, 0);
    pos += dir_record(img + 18 * 2048 + pos, 18, 2048, 1, NULL, 1);
    if (s.exe_name != NULL && s.in_subdir) {
        unsigned sub = 0;

        pos += dir_record(img + 18 * 2048 + pos, 19, 2048, 1, "GAME", 0);
        sub += dir_record(img + 19 * 2048 + sub, 19, 2048, 1, NULL, 0);
        sub += dir_record(img + 19 * 2048 + sub, 19, 2048, 1, NULL, 1);
        dir_record(img + 19 * 2048 + sub, EXE_AT, exe_bytes, 0, s.exe_name, 0);
    } else if (s.exe_name != NULL) {
        dir_record(img + 18 * 2048 + pos, EXE_AT, exe_bytes, 0, s.exe_name, 0);
    }
    if (s.elf) {
        memcpy(img + EXE_AT * 2048, "\x7f" "ELF\1\1\1", 7);
    } else {
        memset(img + EXE_AT * 2048, 0x41, 64);
    }
    f = fopen(path, "wb");
    if (f != NULL && total > s.cut) {
        written = fwrite(img, 1, total - s.cut, f) == total - s.cut ? total - s.cut : 0;
    }
#ifndef _WIN32
    if (f != NULL && want_len > 0 && written > 0) {
        fflush(f);
        written = ftruncate(fileno(f), (off_t)want_len) == 0 ? want_len : 0;
    }
#else
    (void)want_len;
#endif
    if (f != NULL && fclose(f) != 0) {
        written = 0;
    }
    free(img);
    return written;
}

static int run_check(const char *path, P4DiscReport *r)
{
    FILE *fp = fopen(path, "rb");
    int rc = p4_disc_check(fp, r);

    if (fp != NULL) {
        fclose(fp);
    }
    return rc;
}

static void expect(const char *what, const char *path, P4DiscStatus status, const char *message, const char *warning)
{
    P4DiscReport r;
    int rc = run_check(path, &r);

    checks++;
    if (r.status != status || (rc == 0) != (status == P4_DISC_OK)) {
        fprintf(stderr, "FAIL %s: status %s (rc %d), wanted %s; message \"%s\"\n", what, p4_disc_status_name(r.status), rc, p4_disc_status_name(status), r.message);
        failures++;
        return;
    }
    if (message != NULL && strcmp(r.message, message) != 0) {
        fprintf(stderr, "FAIL %s: message \"%s\", wanted \"%s\"\n", what, r.message, message);
        failures++;
    }
    if (warning != NULL && strstr(r.warning, warning) == NULL) {
        fprintf(stderr, "FAIL %s: warning \"%s\" lacks \"%s\"\n", what, r.warning, warning);
        failures++;
    }
    if (status == P4_DISC_OK && message != NULL && r.message[0] != '\0') {
        fprintf(stderr, "FAIL %s: a usable image has the message \"%s\"\n", what, r.message);
        failures++;
    }
    if (status != P4_DISC_OK && r.warning[0] != '\0') {
        fprintf(stderr, "FAIL %s: a refused image has the warning \"%s\"\n", what, r.warning);
        failures++;
    }
}

static void write_raw(const char *path, const void *data, size_t n)
{
    FILE *f = fopen(path, "wb");

    if (f != NULL) {
        fwrite(data, 1, n, f);
        fclose(f);
    }
}

static void sizes(void)
{
    char out[32];

    p4_disc_format_size(3142743584LL, out, sizeof out);
    CHECK(strcmp(out, "3.1 GB") == 0);
    p4_disc_format_size(P4_GAME_DISC_BYTES, out, sizeof out);
    CHECK(strcmp(out, "4.6 GB") == 0);
    p4_disc_format_size(812345678LL, out, sizeof out);
    CHECK(strcmp(out, "812 MB") == 0);
    p4_disc_format_size(36864, out, sizeof out);
    CHECK(strcmp(out, "37 KB") == 0);
    p4_disc_format_size(12, out, sizeof out);
    CHECK(strcmp(out, "12 bytes") == 0);
    CHECK(strcmp(p4_disc_status_name(P4_DISC_INCOMPLETE), "incomplete") == 0);
    CHECK(strcmp(p4_disc_status_name(P4_DISC_OK), "ok") == 0);
}

#define IMG "disc_check_case.img"

int main(int argc, char **argv)
{
    Spec s;
    unsigned char junk[100 * 1024];
    P4DiscReport r;

    sizes();

    /* usable */
    CHECK(make_image(IMG, good, 0) != 0);
    expect("a whole image, not the retail size", IMG, P4_DISC_OK, "", "");
    CHECK(run_check(IMG, &r) == 0 && r.warning[0] == '\0');
    CHECK(run_check(IMG, &r) == 0 && r.exe_offset == EXE_AT * 2048 && r.exe_size == EXE_BYTES);
    s = good;
    s.exe_name = "slus_216.21;1";
    CHECK(make_image(IMG, s, 0) != 0);
    expect("lower-case executable name with a version suffix", IMG, P4_DISC_OK, "", NULL);
    s = good;
    s.volume_sectors = 2243312u;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("cut short but the executable is whole: passes with a warning", IMG, P4_DISC_OK, "", "This disc image looks cut short (655 KB of 4.6 GB).");

    /* truncated */
    s = good;
    s.volume_sectors = 2243312u;
    s.cut = 700;
    s.exe_bytes = 0;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("ends inside a sector, the volume says it is longer", IMG, P4_DISC_INCOMPLETE, "This file is incomplete: 655 KB of 4.6 GB. Copy it again.", NULL);
    s.cut = 2048u * 150u;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("ends between sectors inside the executable", IMG, P4_DISC_INCOMPLETE, "This file is incomplete: 348 KB of 4.6 GB. Copy it again.", NULL);
    s = good;
    s.volume_sectors = 2243312u;
    s.cut = 2048u * (EXE_SECTORS + 2u);
    CHECK(make_image(IMG, s, 0) != 0);
    expect("ends before the root directory (the volume says it is longer)", IMG, P4_DISC_INCOMPLETE, "This file is incomplete: 37 KB of 4.6 GB. Copy it again.", NULL);
    s = good;
    s.volume_sectors = 18u;
    s.cut = 2048u * (EXE_SECTORS + 2u);
    CHECK(make_image(IMG, s, 0) != 0);
    expect("ends before the root directory (the volume says nothing more)", IMG, P4_DISC_DAMAGED, "This disc image looks damaged: its list of files can't be read. Copy it again.", NULL);
    s = good;
    s.exe_bytes = 0;
    s.cut = 2048u * 100u;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("cut inside the executable, the volume says it is as long as the whole image", IMG, P4_DISC_INCOMPLETE, NULL, NULL);

    /* not an ISO */
    memset(junk, 0x55, sizeof junk);
    write_raw(IMG, junk, sizeof junk);
    expect("random bytes", IMG, P4_DISC_NOT_ISO, "This file isn't a disc image Orpheus can read. Pick the .iso of your Persona 3 FES (USA) disc.", NULL);
    memcpy(junk, "CISO", 4);
    write_raw(IMG, junk, sizeof junk);
    expect("a CSO", IMG, P4_DISC_NOT_ISO, "This is a compressed CSO file, not a plain .iso. Extract or convert it to a .iso first, then pick that.", NULL);
    memcpy(junk, "PK\3\4", 4);
    write_raw(IMG, junk, sizeof junk);
    expect("a ZIP", IMG, P4_DISC_NOT_ISO, "This is a compressed ZIP file, not a plain .iso. Extract or convert it to a .iso first, then pick that.", NULL);
    memcpy(junk, "MComprHD", 8);
    write_raw(IMG, junk, sizeof junk);
    expect("a CHD", IMG, P4_DISC_NOT_ISO, "This is a compressed CHD file, not a plain .iso. Extract or convert it to a .iso first, then pick that.", NULL);
    write_raw(IMG, "", 0);
    expect("empty", IMG, P4_DISC_TOO_SMALL, "This file is empty. Copy it again.", NULL);
    write_raw(IMG, junk, 1000);
    expect("a stub", IMG, P4_DISC_TOO_SMALL, "This file is too small to be a disc image (1 KB of 4.6 GB). If it should be the whole disc, copy it again.", NULL);
    s = good;
    s.block_size = 512;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("a volume of 512-byte blocks", IMG, P4_DISC_NOT_ISO, NULL, NULL);

    /* another disc, a bad executable */
    s = good;
    s.exe_name = "SLUS_217.82;1";
    CHECK(make_image(IMG, s, 0) != 0);
    expect("Persona 4's executable", IMG, P4_DISC_WRONG_DISC, "This isn't the US Persona 3 FES disc (SLUS_216.21 not found). Pick the .iso of your own USA disc (SLUS-21621).", NULL);
    s = good;
    s.in_subdir = 1;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("the executable is in a subdirectory, not the root", IMG, P4_DISC_WRONG_DISC, NULL, NULL);
    s = good;
    s.exe_name = NULL;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("no executable at all", IMG, P4_DISC_WRONG_DISC, NULL, NULL);
    s = good;
    s.exe_bytes = 100;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("an executable of 100 bytes", IMG, P4_DISC_BAD_EXE, "The game file on this disc image (SLUS_216.21) is damaged. Copy the disc image again.", NULL);
    s = good;
    s.elf = 0;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("an executable that is not an ELF", IMG, P4_DISC_BAD_EXE, NULL, NULL);
    s = good;
    s.exe_bytes = 80u << 20;
    s.cut = ((80u << 20) / 2048u + EXE_AT - 25u) * 2048u; /* the file is only 25 sectors long: the length the record claims is what is wrong */
    CHECK(make_image(IMG, s, 0) != 0);
    expect("an executable of 80 MB", IMG, P4_DISC_BAD_EXE, NULL, NULL);

    /* a size that is not whole sectors, with nothing missing: another image format */
    s = good;
    s.extra = 100;
    CHECK(make_image(IMG, s, 0) != 0);
    expect("a whole volume plus 100 bytes", IMG, P4_DISC_BAD_SECTORS,
           "This file isn't a standard .iso disc image: its size (655 KB) isn't a whole number of 2048-byte sectors. Pick the .iso of your Persona 3 FES (USA) disc, not a raw .bin copy.", NULL);

    /* a file that cannot be opened */
    expect("a file that is not there", "disc_check_no_such_file.img", P4_DISC_UNREADABLE, "Orpheus can't read this file. Check that it is still there, then pick it again.", NULL);
    CHECK(p4_disc_check(NULL, &r) == -1 && r.status == P4_DISC_UNREADABLE);

#ifndef _WIN32
    /* the sizes of the real thing, as sparse files: the retail length, and the reporter's (Raikaru/Orpheus#1: 3,142,743,584 bytes, 1568 bytes into a sector) */
    s = good;
    s.volume_sectors = 2243312u;
    CHECK(make_image(IMG, s, (unsigned long long)P4_GAME_DISC_BYTES) == (unsigned long long)P4_GAME_DISC_BYTES);
    expect("the retail size, exactly", IMG, P4_DISC_OK, "", "");
    CHECK(run_check(IMG, &r) == 0 && r.warning[0] == '\0');
    /* a whole image of another size (a translated disc, Raikaru/Orpheus#7) has no note */
    CHECK(make_image(IMG, s, (unsigned long long)P4_GAME_DISC_BYTES + 2048u) == (unsigned long long)P4_GAME_DISC_BYTES + 2048u);
    expect("a sector longer than the retail disc", IMG, P4_DISC_OK, "", "");
    CHECK(run_check(IMG, &r) == 0 && r.warning[0] == '\0');
    /* cut short by so little that both sizes read the same in GB: said to the byte */
    CHECK(make_image(IMG, s, (unsigned long long)P4_GAME_DISC_BYTES - 2048u) == (unsigned long long)P4_GAME_DISC_BYTES - 2048u);
    expect("a sector shorter than its volume", IMG, P4_DISC_OK, "", "This disc image looks cut short (4,594,300,928 bytes of 4,594,302,976 bytes).");
    CHECK(make_image(IMG, s, 3142743584ULL) == 3142743584ULL);
    expect("the reporter's file: 3,142,743,584 bytes", IMG, P4_DISC_INCOMPLETE, "This file is incomplete: 3.1 GB of 4.6 GB. Copy it again.", NULL);
    CHECK(make_image(IMG, s, 3142742016ULL) == 3142742016ULL);
    expect("the reporter's file, cut at a sector", IMG, P4_DISC_OK, "", "looks cut short (3.1 GB of 4.6 GB)");
#endif

    if (argc > 1) {
        /* a real disc image: passes with no warning; its first 64 MB cut to the reporter's length: the sentence of the issue */
        FILE *in = fopen(argv[1], "rb");

        CHECK(in != NULL);
        if (in != NULL) {
            CHECK(p4_disc_check(in, &r) == 0 && r.warning[0] == '\0');
            fprintf(stderr, "real disc: %lld bytes, volume %lld, %s %lld bytes at %lld, \"%s\"\n", r.file_size, r.volume_bytes, P4_GAME_ELF, r.exe_size, r.exe_offset, r.warning);
#ifndef _WIN32
            {
                FILE *out = fopen("disc_check_real_cut.img", "wb");
                static unsigned char buf[1 << 20];
                int i;

                CHECK(out != NULL);
                rewind(in);
                for (i = 0; out != NULL && i < 64; i++) {
                    CHECK(fread(buf, 1, sizeof buf, in) == sizeof buf);
                    CHECK(fwrite(buf, 1, sizeof buf, out) == sizeof buf);
                }
                if (out != NULL) {
                    fflush(out);
                    CHECK(ftruncate(fileno(out), 3142743584LL) == 0);
                    fclose(out);
                    expect("the real disc cut to the reporter's length", "disc_check_real_cut.img", P4_DISC_INCOMPLETE, "This file is incomplete: 3.1 GB of 4.6 GB. Copy it again.", NULL);
                    out = fopen("disc_check_real_cut.img", "r+b");
                    if (out != NULL) {
                        fflush(out);
                        CHECK(ftruncate(fileno(out), 3142742016LL) == 0);
                        fclose(out);
                        /* (SLUS_216.21 is the last file of the retail disc, at 4,564,203,520: a copy cut at a sector, where the directory is intact, is cut inside the executable) */
                        expect("the real disc cut at a sector", "disc_check_real_cut.img", P4_DISC_INCOMPLETE, "This file is incomplete: 3.1 GB of 4.6 GB. Copy it again.", NULL);
                    }
                }
            }
#endif
            fclose(in);
        }
    }

    if (failures != 0) {
        fprintf(stderr, "disc_check_test: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("disc_check_test: ok (%d checks)\n", checks);
    return 0;
}
