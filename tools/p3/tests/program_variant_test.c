/* src/platform/files/program_variant.c on synthetic boot programs (and, when given, on real ELFs).
 *
 *   program_variant_test                      the synthetic cases
 *   program_variant_test retail.elf           ... and the US release's program must change nothing
 *   program_variant_test retail.elf mod.elf   ... and the report of a patched one (printed for the reader)
 *
 * Only guest.h is needed from the port: the test owns the guest block. Build: tools/p3/tests/program_variant.sh. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "p4pc/guest.h"
#include "p4pc/program_variant.h"

#define RAM 0x02000000u

#ifdef P4_GUEST64
uint8_t *p4_guest_base;
uint8_t *p4_guest_image;
size_t p4_guest_image_size;
void *p4_g2h_slow(uint32_t a) { return a == 0 ? NULL : (void *)(p4_guest_base + a); }
uint32_t p4_h2g_slow(const void *p) { return p == NULL ? 0 : (uint32_t)((const uint8_t *)p - p4_guest_base); }
#endif

static uint8_t *ram; /* host address of guest 0 (64-bit), or of the program's first byte, at its own address (32-bit) */
static uint32_t ram_base;
static int checks, failures;

#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint8_t *at(uint32_t a) { return (uint8_t *)P4_G2H(ram_base + a); }
static void put(uint32_t a, uint32_t w) { memcpy(at(a), &w, 4); }
static uint32_t get(uint32_t a) { uint32_t w; memcpy(&w, at(a), 4); return w; }
static uint32_t guest(uint32_t a) { return ram_base + a; }

/* a message file of `records` text records */
static void message(uint32_t a, uint32_t records)
{
    const uint32_t size = 0x20 + 8 * records + 0x40 * records;

    memset(at(a), 0, size);
    put(a + 4, size);
    put(a + 8, 0x3147534Du);
    put(a + 0x18, records);
    for (uint32_t i = 0; i < records; i++) {
        put(a + 0x24 + 8 * i, 8 * records + 0x40 * i);
    }
}

static void pair(uint32_t lui, uint32_t lo, uint32_t reg, uint32_t target)
{
    put(lui, 0x3C000000u | reg << 16 | (((target + 0x8000u) >> 16) & 0xFFFFu));
    put(lo, 0x24000000u | reg << 21 | reg << 16 | (target & 0xFFFFu));
}

static void retail_image(void)
{
    memset(at(0x00100000u), 0, 0x009B0000u - 0x00100000u);
    pair(0x0011A014u, 0x0011A018u, 4, 0x005D7AE0u);
    pair(0x0029C5E4u, 0x0029C5E8u, 4, 0x006935C0u);
    pair(0x0045DF48u, 0x0045DF4Cu, 4, 0x006B4C00u);
    pair(0x0016C434u, 0x0016C438u, 4, 0x0083AAA0u);
    pair(0x0015A278u, 0x0015A27Cu, 2, 0x0083AAA0u);
    put(0x0016C458u, 0x2CA30023u);
    message(0x005D7AE0u, 8);
    message(0x006935C0u, 2);
    message(0x006B4C00u, 2);
}

static void scan(uint32_t top) { p3_program_scan(at(0x00100000u), top); }
static void *msg(uint32_t a) { return p3_program_message(at(a)); }

static void cases(void)
{
    static const char names[70 * 0x20] = "";

    printf("== the retail shape\n");
    retail_image();
    CHECK(get(0x0011A014u) == 0x3C04005Du && get(0x0011A018u) == 0x24847AE0u);
    scan(0x009ACC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005D7AE0u));
    CHECK(!p3_program_names_changed());
    CHECK(p3_program_notice() == NULL);

    printf("== a translation: the camp's messages moved, the old place blank, 70 event names in another table\n");
    retail_image();
    memset(at(0x005D7AE0u), 0, 0x400);
    message(0x005E2B30u, 8);
    pair(0x0011A014u, 0x0011A018u, 4, 0x005E2B30u);
    pair(0x0016C434u, 0x0016C438u, 4, 0x007C8530u);
    pair(0x0015A278u, 0x0015A27Cu, 2, 0x007C8530u);
    put(0x0016C458u, 0x2CA30046u);
    scan(0x009AFC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005E2B30u));
    CHECK(msg(0x006935C0u) == at(0x006935C0u));
    CHECK(msg(0x005E2B30u) == at(0x005E2B30u));
    CHECK(p3_program_notice() == NULL);
    CHECK(p3_program_names_changed());
    memcpy(at(0x00A00000u), names, sizeof names);
    strcpy((char *)at(0x00A00000u + 69 * 0x20), "last");
    strcpy((char *)at(0x00A00000u), "first");
    p3_program_event_names(at(0x00A00000u));
    CHECK(get(0x007C8530u) == guest(0x00A00000u) && get(0x007C8530u + 4 * 69) == guest(0x00A00000u + 69 * 0x20));
    CHECK(get(0x007C8530u + 4 * 70) == 0);
    CHECK(strcmp(p3_program_event_name(0), "first") == 0);
    CHECK(strcmp(p3_program_event_name(69), "last") == 0);
    CHECK(strcmp(p3_program_event_name(70), "") == 0);
    CHECK(strcmp(p3_program_event_name(-1), "") == 0);

    printf("== ori instead of addiu\n");
    retail_image();
    message(0x005E2B30u, 8);
    put(0x0011A014u, 0x3C04005Eu);
    put(0x0011A018u, 0x34842B30u);
    scan(0x009ACC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005E2B30u));

    printf("== moved to something that is not a message file: the retail one stays\n");
    retail_image();
    pair(0x0011A014u, 0x0011A018u, 4, 0x005E2B30u);
    scan(0x009ACC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005D7AE0u));
    CHECK(p3_program_notice() == NULL);

    printf("== too few records, a record without data, outside the image: not followed\n");
    retail_image();
    message(0x005E2B30u, 3);
    pair(0x0011A014u, 0x0011A018u, 4, 0x005E2B30u);
    memset(at(0x005D7AE0u), 0, 0x400);
    scan(0x009ACC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005D7AE0u));
    CHECK(p3_program_notice() != NULL);
    message(0x005E2B30u, 8);
    put(0x005E2B30u + 0x24 + 8 * 3, 0);
    scan(0x009ACC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005D7AE0u));
    message(0x009ACC00u, 8);
    pair(0x0011A014u, 0x0011A018u, 4, 0x009ACC00u);
    scan(0x009ACC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005D7AE0u));
    scan(0x009AFC80u);
    CHECK(msg(0x005D7AE0u) == at(0x009ACC00u));

    printf("== instructions of another shape: kept, and the player is told only when something is missing\n");
    retail_image();
    put(0x0011A014u, 0x0C1F0000u); /* a jal in its place */
    scan(0x009ACC80u);
    CHECK(msg(0x005D7AE0u) == at(0x005D7AE0u));
    CHECK(p3_program_notice() == NULL);
    memset(at(0x005D7AE0u), 0, 0x400);
    scan(0x009ACC80u);
    CHECK(p3_program_notice() != NULL);

    printf("== event names that cannot be followed keep the first 35\n");
    retail_image();
    put(0x0016C458u, 0x2CA30046u); /* 70 names, table not moved */
    scan(0x009ACC80u);
    CHECK(p3_program_names_changed());
    memset(at(0x0083AAA0u), 0, 4 * 80);
    p3_program_event_names(at(0x00A00000u));
    CHECK(get(0x0083AAA0u) == 0);
    CHECK(strcmp(p3_program_event_name(40), "") == 0);
    pair(0x0016C434u, 0x0016C438u, 4, 0x007C8530u);
    pair(0x0015A278u, 0x0015A27Cu, 2, 0x007C8534u); /* the two places disagree */
    scan(0x009ACC80u);
    p3_program_event_names(at(0x00A00000u));
    CHECK(get(0x007C8530u) == 0);
    CHECK(strcmp(p3_program_event_name(40), "") == 0);
    pair(0x0016C434u, 0x0016C438u, 4, 0x00200000u); /* in the code */
    pair(0x0015A278u, 0x0015A27Cu, 2, 0x00200000u);
    scan(0x009ACC80u);
    p3_program_event_names(at(0x00A00000u));
    CHECK(get(0x00200000u) == 0);

    printf("== a record without data\n");
    p3_program_prompt_begin();
    CHECK(!p3_program_prompt_skipped());
    p3_program_missing_record(3);
    CHECK(p3_program_prompt_skipped());
    p3_program_prompt_begin();
    CHECK(!p3_program_prompt_skipped());
}

static uint32_t load_elf(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint8_t eh[52], ph[32];
    uint32_t phoff, top = 0;
    uint16_t num;

    if (f == NULL || fread(eh, 1, sizeof eh, f) != sizeof eh) {
        printf("cannot read %s\n", path);
        exit(2);
    }
    memcpy(&phoff, eh + 28, 4);
    memcpy(&num, eh + 44, 2);
    memset(at(0x00100000u), 0, 0x009B0000u - 0x00100000u);
    for (unsigned i = 0; i < num; i++) {
        uint32_t type, offset, vaddr, filesz, memsz;

        fseek(f, (long)(phoff + 32 * i), SEEK_SET);
        if (fread(ph, 1, sizeof ph, f) != sizeof ph) {
            exit(2);
        }
        memcpy(&type, ph, 4), memcpy(&offset, ph + 4, 4), memcpy(&vaddr, ph + 8, 4), memcpy(&filesz, ph + 16, 4), memcpy(&memsz, ph + 20, 4);
        if (type != 1 || memsz == 0) {
            continue;
        }
        fseek(f, (long)offset, SEEK_SET);
        if (fread(at(vaddr), 1, filesz, f) != filesz) {
            exit(2);
        }
        if (vaddr + memsz > top) {
            top = vaddr + memsz;
        }
    }
    fclose(f);
    return top;
}

int main(int argc, char **argv)
{
#ifdef P4_GUEST64
    ram = calloc(1, P4_GUEST_SIZE);
    if (ram == NULL) {
        return 2;
    }
    p4_guest_base = ram;
    ram_base = 0;
#else
    /* 32-bit: guest addresses are host addresses, and the code under test names the program's own */
    ram = mmap((void *)0x00100000u, RAM - 0x00100000u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (ram != (void *)0x00100000u) {
        perror("the guest's memory at 0x00100000");
        return 2;
    }
    ram_base = 0;
#endif
    cases();
    if (argc > 1) {
        uint32_t top = load_elf(argv[1]);

        printf("== %s (to %08x): nothing may be said\n", argv[1], (unsigned)top);
        fflush(stdout);
        scan(top);
        CHECK(top == 0x009ACC80u);
        CHECK(msg(0x005D7AE0u) == at(0x005D7AE0u) && !p3_program_names_changed() && p3_program_notice() == NULL);
        CHECK(msg(0x006935C0u) == at(0x006935C0u) && msg(0x006B4C00u) == at(0x006B4C00u));
    }
    if (argc > 2) {
        uint32_t top = load_elf(argv[2]);

        printf("== %s (to %08x)\n", argv[2], (unsigned)top);
        fflush(stdout);
        scan(top);
        printf("messages: camp %+lld, revival %+lld, name entry %+lld; names changed %d; notice %s\n",
               (long long)((uint8_t *)msg(0x005D7AE0u) - at(0x005D7AE0u)), (long long)((uint8_t *)msg(0x006935C0u) - at(0x006935C0u)),
               (long long)((uint8_t *)msg(0x006B4C00u) - at(0x006B4C00u)), p3_program_names_changed(),
               p3_program_notice() != NULL ? p3_program_notice() : "(none)");
    }
    printf("program_variant_test: %s (%d checks, %d failed)\n", failures == 0 ? "ok" : "FAILED", checks, failures);
    return failures == 0 ? 0 : 1;
}
