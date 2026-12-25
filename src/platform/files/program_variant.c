/* The boot program on a player's disc is not always the US release's: fan translations patch it (docs/p3/TRANSLATED-DISCS.md).
 * Orpheus runs its own compiled copy of the program, so a patch's instructions never run, while its data does: the whole ELF
 * is loaded into guest memory. This file reads the loaded image once, before the game starts:
 *   - where it ends: a translation may append a segment above the game's own memory, so the heap has to start after it;
 *   - which functions of the program differ from the US release, logged so that a player's log shows a changed program;
 *   - the data addresses a translation moves by rewriting the two instructions that form them (the message files the
 *     program carries, the calendar's table of event names). An address is taken from the disc only when the instructions
 *     have the retail shape and the target holds what the game expects there; anything else keeps the retail address.
 * With the US disc nothing changes and nothing is printed. GitHub Orpheus#7: a Spanish disc moves the camp's messages and
 * blanks their old place; reading the old place made every yes/no question of the camp a crash. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "p4pc/guest.h"
#include "p4pc/program_variant.h"
#include "program_retail.inc" /* tools/p3/program_retail.py: a CRC of every function of the US release's program */

#define IMAGE_LO 0x00100000u
#define MSG0 0x3047534Du
#define MSG1 0x3147534Du

static const uint8_t *image; /* host address of guest IMAGE_LO */
static uint32_t image_top;
static const char *notice;

static int in_image(uint32_t a, uint32_t size) { return a >= IMAGE_LO && a <= image_top && size <= image_top - a; }

static uint32_t word(uint32_t a)
{
    uint32_t w;
    memcpy(&w, image + (a - IMAGE_LO), sizeof w);
    return w;
}

/* `lui reg,hi` and `addiu|ori reg,reg,lo` */
typedef struct {
    uint32_t lui, lo, reg, retail;
} AddressSite;

/* 0 = the instructions have another shape; 1 = *target holds the address they form */
static int site_target(const AddressSite *s, uint32_t *target)
{
    const uint32_t high = word(s->lui), low = word(s->lo);
    const uint32_t rs = s->reg << 21 | s->reg << 16;

    if ((high & 0xFFFF0000u) != (0x3C000000u | s->reg << 16)) {
        return 0;
    }
    if ((low & 0xFFFF0000u) == (0x24000000u | rs)) {
        *target = (high << 16) + (uint32_t)(int32_t)(int16_t)(low & 0xFFFFu);
    } else if ((low & 0xFFFF0000u) == (0x34000000u | rs)) {
        *target = (high << 16) | (low & 0xFFFFu);
    } else {
        return 0;
    }
    return 1;
}

/* ---- message files the program carries --------------------------------------------------------------------------- */

static const struct {
    AddressSite site;
    uint32_t records; /* how many the program asks for */
    const char *what;
} messages[] = {
    {{0x0011A014u, 0x0011A018u, 4, 0x005D7AE0u}, 8, "the camp's messages"},
    {{0x0029C5E4u, 0x0029C5E8u, 4, 0x006935C0u}, 2, "the battle revival message"},
    {{0x0045DF48u, 0x0045DF4Cu, 4, 0x006B4C00u}, 2, "the name entry messages"},
};
#define MESSAGES (sizeof messages / sizeof messages[0])
static uint32_t moved_to[MESSAGES]; /* 0 = at the retail address */

/* A message file as the program expects it: the magic, a size inside the image, at least `records` records, each with data. */
static int message_file(uint32_t a, uint32_t records)
{
    uint32_t size, count, i;

    if ((a & 3u) != 0 || !in_image(a, 0x20)) {
        return 0;
    }
    if (word(a + 8) != MSG1 && word(a + 8) != MSG0) {
        return 0;
    }
    size = word(a + 4);
    count = word(a + 0x18);
    if (size < 0x20 || !in_image(a, size) || count < records || count > 4096 || count > (size - 0x20) / 8 || (word(a + 0x1C) & 0xFFu) != 0) {
        return 0;
    }
    for (i = 0; i < records; i++) {
        const uint32_t kind = word(a + 0x20 + 8 * i), data = word(a + 0x24 + 8 * i);
        if (kind > 1 || data == 0 || data >= size) {
            return 0;
        }
    }
    return 1;
}

static void scan_messages(void)
{
    for (size_t i = 0; i < MESSAGES; i++) {
        const uint32_t retail = messages[i].site.retail;
        uint32_t target = 0;
        const int shape = site_target(&messages[i].site, &target);

        moved_to[i] = 0;
        if (shape && target == retail) {
            if (!message_file(retail, messages[i].records)) {
                fprintf(stderr, "p3pc: program: %s at %08x are not there on this disc\n", messages[i].what, (unsigned)retail);
                notice = "This disc's game program was changed (a translation or a patch) and Orpheus can't follow one of its changes: some yes/no questions will be skipped.";
            }
            continue;
        }
        if (shape && message_file(target, messages[i].records)) {
            moved_to[i] = target;
            fprintf(stderr, "p3pc: program: %s: this disc keeps them at %08x\n", messages[i].what, (unsigned)target);
            continue;
        }
        fprintf(stderr, "p3pc: program: %s: this disc's program asks for them in a way Orpheus can't follow (%08x %08x); using %08x\n",
                messages[i].what, (unsigned)word(messages[i].site.lui), (unsigned)word(messages[i].site.lo), (unsigned)retail);
        if (!message_file(retail, messages[i].records)) {
            notice = "This disc's game program was changed (a translation or a patch) and Orpheus can't follow one of its changes: some yes/no questions will be skipped.";
        }
    }
}

void *p3_program_message(void *bmd)
{
    const uint32_t a = P4_H2G(bmd);

    for (size_t i = 0; i < MESSAGES; i++) {
        if (moved_to[i] != 0 && a == messages[i].site.retail) {
            return P4_G2H(moved_to[i]);
        }
    }
    return bmd;
}

/* ---- the calendar's event names ---------------------------------------------------------------------------------- */

#define NAMES_RETAIL 0x0083AAA0u /* gDatCalendarEventNames: 35 pointers, filled from a table file */
#define NAMES_COUNT 35u
#define NAMES_MAX 128u
#define NAME_STRIDE 0x20u
#define NAMES_COUNT_SITE 0x0016C458u /* sltiu v1,a1,35: the loop that fills them */
#define SLTIU_V1_A1 0x2CA30000u

static const AddressSite names_fill = {0x0016C434u, 0x0016C438u, 4, NAMES_RETAIL};
static const AddressSite names_read = {0x0015A278u, 0x0015A27Cu, 2, NAMES_RETAIL};
static uint32_t names_table = NAMES_RETAIL, names_count = NAMES_COUNT;
static int names_changed;

static void scan_names(void)
{
    uint32_t fill = 0, read = 0;
    const int shape = site_target(&names_fill, &fill) && site_target(&names_read, &read);
    const uint32_t loop = word(NAMES_COUNT_SITE);
    const uint32_t count = loop & 0xFFFFu;
    int ok;

    names_table = NAMES_RETAIL;
    names_count = NAMES_COUNT;
    names_changed = !(shape && fill == NAMES_RETAIL && read == NAMES_RETAIL && loop == (SLTIU_V1_A1 | NAMES_COUNT));
    if (!names_changed) {
        return;
    }
    ok = shape && fill == read && (loop & 0xFFFF0000u) == SLTIU_V1_A1 && count >= NAMES_COUNT && count <= NAMES_MAX;
    if (ok && fill == NAMES_RETAIL) {
        ok = count == NAMES_COUNT; /* the retail table has no room for more */
    } else if (ok) {
        /* in the program's data. It need not be blank: the Spanish disc puts its 70 names over error texts of the movie
         * library, which the game overwrites on the console too */
        ok = (fill & 3u) == 0 && fill >= P3_CODE_HI && in_image(fill, 4 * count);
    }
    if (!ok) {
        fprintf(stderr, "p3pc: program: the calendar's event names: this disc's program keeps them in a way Orpheus can't follow; using the first %u\n",
                (unsigned)NAMES_COUNT);
        return;
    }
    names_table = fill;
    names_count = count;
    fprintf(stderr, "p3pc: program: the calendar's event names: %u at %08x on this disc\n", (unsigned)count, (unsigned)fill);
}

int p3_program_names_changed(void) { return names_changed; }

void p3_program_event_names(const void *first)
{
    if (names_table == NAMES_RETAIL) {
        return; /* the program's own loop filled them */
    }
    const uint32_t base = P4_H2G(first);
    for (uint32_t i = 0; i < names_count; i++) {
        const uint32_t name = base + NAME_STRIDE * i;
        memcpy(P4_G2H(names_table + 4 * i), &name, sizeof name);
    }
}

const char *p3_program_event_name(int type)
{
    uint32_t name = 0;

    if (type >= 0 && (uint32_t)type < names_count) {
        memcpy(&name, P4_G2H(names_table + 4 * (uint32_t)type), sizeof name);
    }
    if (name == 0) {
        static int said;
        if (!said) {
            said = 1;
            fprintf(stderr, "p3pc: program: the calendar asks for event name %d, which Orpheus does not have\n", type);
        }
        return "";
    }
    return (const char *)P4_G2H(name);
}

/* ---- a message record with no data ------------------------------------------------------------------------------- */

static int prompt_skipped;

void p3_program_missing_record(int record)
{
    static int said;

    prompt_skipped = 1;
    if (!said) {
        said = 1;
        fprintf(stderr, "p3pc: message record %d has no text on this disc: it is skipped, a question is answered No\n", record);
    }
}

void p3_program_prompt_begin(void) { prompt_skipped = 0; }
int p3_program_prompt_skipped(void) { return prompt_skipped; }

/* ---- which functions differ --------------------------------------------------------------------------------------- */

#ifndef __vita__
static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    static uint32_t table[256];
    uint32_t c = 0xFFFFFFFFu;

    if (table[1] == 0) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) {
                v = v & 1u ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            }
            table[i] = v;
        }
    }
    while (n-- != 0) {
        c = table[(c ^ *p++) & 0xFFu] ^ (c >> 8);
    }
    return ~c;
}

#define LIST_MAX 120u

static void scan_functions(void)
{
    const uint32_t functions = (uint32_t)(sizeof p3_retail_functions / sizeof p3_retail_functions[0]);
    uint32_t changed[LIST_MAX];
    uint32_t n = 0;

    for (uint32_t i = 0; i < functions; i++) {
        const uint32_t begin = p3_retail_functions[i].start;
        const uint32_t end = i + 1 < functions ? p3_retail_functions[i + 1].start : P3_CODE_HI;

        if (in_image(begin, end - begin) && crc32_of(image + (begin - IMAGE_LO), end - begin) == p3_retail_functions[i].crc) {
            continue;
        }
        if (n < LIST_MAX) {
            changed[n] = begin;
        }
        n++;
    }
    if (n == 0) {
        return;
    }
    fprintf(stderr,
            "p3pc: program: this disc's game program differs from the US release (a translation or a patch) in %u of %u functions. "
            "Orpheus runs its own copy of the program: changes made to the program itself are not applied.\n",
            (unsigned)n, (unsigned)functions);
    for (uint32_t i = 0; i < n && i < LIST_MAX; i += 10) {
        fprintf(stderr, "p3pc: program: changed functions at");
        for (uint32_t k = i; k < i + 10 && k < n && k < LIST_MAX; k++) {
            fprintf(stderr, " %08x", (unsigned)changed[k]);
        }
        fprintf(stderr, "%s\n", i + 10 >= LIST_MAX && n > LIST_MAX ? " and more" : "");
    }
}

#endif

void p3_program_scan(const uint8_t *loaded, uint32_t top)
{
    image = loaded;
    image_top = top;
    notice = NULL;
    if (!in_image(IMAGE_LO, P3_CODE_HI - IMAGE_LO)) {
        fprintf(stderr, "p3pc: program: the boot program ends at %08x, before the US release's code does\n", (unsigned)top);
        return;
    }
#ifndef __vita__
    scan_functions();
#endif
    scan_messages();
    scan_names();
    if (top > P3_IMAGE_HI) {
        fprintf(stderr, "p3pc: program: this disc loads data above the game's memory (to %08x): the heap starts after it\n", (unsigned)top);
    }
}

const char *p3_program_notice(void) { return notice; }
