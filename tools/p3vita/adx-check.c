/* The host half of adx-check.py, which builds and runs it: decodes ADX files from the disc with the port's decoder and with the retail one and compares them.
 *
 *     adx-check ISO ELF PROCESSES < list      a line of the list: place and size on the disc, then the name
 *
 * A name that ends in .SFD is a movie: its sound is taken out of the film and decoded as the movie player does (src/movie), packet by packet.
 *
 * The retail side is the retail code itself: the functions of the game's own executable run instruction by instruction. An instruction that step() does not
 * know stops the program. */
#include <fenv.h>
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "adx_dec.h"
#include "p4pc/hostmath.h"
#include "sfd_demux.h"

/* ---- the port */

int32_t ADX_DecodeInfo(const uint8_t *, int32_t, int16_t *, int8_t *, int8_t *, int8_t *, int8_t *, int32_t *, int32_t *, int32_t *);
int32_t p3dup_ADX_DecodeInfoExADPCM2(const uint8_t *, int32_t, uint16_t *);
int32_t ADX_DecodeInfoExVer(const uint8_t *, int32_t, uint8_t *, uint8_t *);
int32_t ADX_DecodeInfoExIdly(const uint8_t *, int32_t, int16_t *, int16_t *);
int32_t ADX_DecodeInfoExLoop(const uint8_t *, int32_t, int32_t *, int16_t *, int16_t *, int32_t *, int32_t *, int32_t *, int32_t *);
int32_t ADX_DecodeInfoAinf(const uint8_t *, int32_t, int32_t *, uint8_t *, int16_t *, int16_t *);
int32_t ADX_DecodeFooter(const uint8_t *, int32_t, int16_t *);
float func_00539858(int32_t, int32_t, void *, void *);
int32_t func_0053a410(void *, int32_t, void *, void *, int32_t, int32_t, void *, int32_t, int32_t);
int32_t func_0053a9b8(void *, int32_t, void *, void *, void *, void *, int32_t, int32_t, void *, int32_t, int32_t);
int32_t func_0053a5f0(void *, int32_t, void *, void *, void *, void *, int32_t, int32_t, void *, int32_t, int32_t);
void sound_adx(const uint8_t *data, long blocks, int channels, int rate, int cutoff, int16_t *out);

/* ---- the retail code */

#define RAM 0x10000000u         /* more than the console has: a whole file and its samples fit beside the code */
#define CODE_END 0x00600000u
#define STACK 0x00f00000u
#define SCRATCH 0x00f10000u
#define FILE_AT 0x01000000u
#define LEFT_AT 0x04000000u
#define RIGHT_AT 0x08000000u
#define OUT_ROOM 0x04000000u

enum { ADX_INFO = 0x539ae0, ADX_CUTOFF = 0x539be0, ADX_VERSION = 0x539c60, ADX_DELAYS = 0x539cd8, ADX_LOOP = 0x539ed8, ADX_AINF = 0x53a138,
       ADX_FOOTER = 0x53a358, ADX_COEFFICIENTS = 0x539858, ADX_MONO = 0x53a410, ADX_STEREO = 0x53a9b8, ADX_MIXED = 0x53a5f0 };

typedef struct {
    uint8_t *ram;
    int64_t r[32], hi, lo, hi1, lo1;
    uint32_t f[32], sum;
    uint32_t jump;
    int flag;
} Ee;

#define MEM(T, a) (*(T *)(ee->ram + ((uint32_t)(a) & (RAM - 1))))

static __attribute__((noreturn, cold)) void unknown(uint32_t pc, uint32_t word)
{
    fprintf(stderr, "adx-check: no such instruction yet: %08x at %06x\n", word, pc);
    exit(2);
}

static float to_float(uint32_t bits)
{
    float v;

    if ((bits & 0x7f800000) == 0) {
        bits &= 0x80000000;     /* the EE has no denormals */
    }
    memcpy(&v, &bits, 4);
    return v;
}

/* The nearest single, or the one towards zero. */
static uint32_t to_single(double v, int nearest)
{
    uint64_t bits;
    float single;
    uint32_t out;

    memcpy(&bits, &v, 8);
    bits = (bits + (nearest ? UINT64_C(1) << 28 : 0)) & ~UINT64_C(0x1fffffff);
    memcpy(&v, &bits, 8);
    single = (float)v;
    memcpy(&out, &single, 4);
    return (out & 0x7f800000) == 0 ? out & 0x80000000 : out;
}

/* The adder keeps one bit below the larger operand's last and drops what lies under it. */
static uint32_t ee_add(uint32_t a, uint32_t b)
{
    if ((a & 0x7fffffff) < (b & 0x7fffffff)) {
        const uint32_t t = a;

        a = b;
        b = t;
    }
    const int apart = (int)(a >> 23 & 255) - (int)(b >> 23 & 255);

    if (apart >= 25) {
        return a;
    }
    if (apart > 1) {
        b &= ~0u << (apart - 1);
    }
    return to_single((double)to_float(a) + (double)to_float(b), 0);
}

static inline __attribute__((always_inline)) void run_float(Ee *ee, uint32_t w, uint32_t pc)
{
    const int ft = w >> 16 & 31, fs = w >> 11 & 31, fd = w >> 6 & 31;
    const uint32_t a = ee->f[fs], b = ee->f[ft];

    if ((w >> 21 & 31) == 20) {         /* from an integer */
        if ((w & 63) != 32) {
            unknown(pc, w);
        }
        ee->f[fd] = to_single((double)(int32_t)a, 0);
        return;
    }
    switch (w & 63) {
    case 0: ee->f[fd] = ee_add(a, b); break;
    case 1: ee->f[fd] = ee_add(a, b ^ 0x80000000); break;
    case 2: ee->f[fd] = to_single((double)to_float(a) * (double)to_float(b), 0); break;
    case 3: ee->f[fd] = to_single((double)to_float(a) / (double)to_float(b), 1); break;
    case 4: ee->f[fd] = to_single(sqrt(fabs((double)to_float(b))), 1); break;
    case 5: ee->f[fd] = a & 0x7fffffff; break;
    case 6: ee->f[fd] = a; break;
    case 7: ee->f[fd] = a ^ 0x80000000; break;
    case 24: ee->sum = ee_add(a, b); break;
    case 26: ee->sum = to_single((double)to_float(a) * (double)to_float(b), 0); break;
    case 28: ee->f[fd] = ee_add(ee->sum, to_single((double)to_float(a) * (double)to_float(b), 0)); break;
    case 29: ee->f[fd] = ee_add(ee->sum, to_single((double)to_float(a) * (double)to_float(b), 0) ^ 0x80000000); break;
    case 30: ee->sum = ee_add(ee->sum, to_single((double)to_float(a) * (double)to_float(b), 0)); break;
    case 36: ee->f[fd] = (uint32_t)(int32_t)to_float(a); break;
    case 50: ee->flag = to_float(a) == to_float(b); break;
    case 52: ee->flag = to_float(a) < to_float(b); break;
    case 54: ee->flag = to_float(a) <= to_float(b); break;
    default: unknown(pc, w);
    }
}

enum { ON, JUMP, STAY, SKIP };     /* what follows an instruction: the next one, a jump after it, no jump, no jump and not the next one either */

/* One instruction. With a word that is known at compile time only its own work is left. */
static inline __attribute__((always_inline)) int step(Ee *ee, uint32_t at, uint32_t w)
{
    int64_t *const r = ee->r;
    const int rs = w >> 21 & 31, rt = w >> 16 & 31, rd = w >> 11 & 31, sa = w >> 6 & 31;
    const int32_t imm = (int16_t)w;
    const uint32_t ea = (uint32_t)r[rs] + (uint32_t)imm;
    int taken = -1, likely = 0;

    switch (w >> 26) {
    case 0:
        switch (w & 63) {
        case 0: r[rd] = (int32_t)((uint32_t)r[rt] << sa); break;
        case 2: r[rd] = (int32_t)((uint32_t)r[rt] >> sa); break;
        case 3: r[rd] = (int32_t)r[rt] >> sa; break;
        case 4: r[rd] = (int32_t)((uint32_t)r[rt] << (r[rs] & 31)); break;
        case 6: r[rd] = (int32_t)((uint32_t)r[rt] >> (r[rs] & 31)); break;
        case 7: r[rd] = (int32_t)r[rt] >> (r[rs] & 31); break;
        case 8: ee->jump = (uint32_t)r[rs]; return JUMP;
        case 10: if (r[rt] == 0) r[rd] = r[rs]; break;
        case 11: if (r[rt] != 0) r[rd] = r[rs]; break;
        case 17: ee->hi = r[rs]; break;
        case 18: r[rd] = ee->lo; break;
        case 19: ee->lo = r[rs]; break;
        case 16: r[rd] = ee->hi; break;
        case 24: {
            const int64_t v = (int64_t)(int32_t)r[rs] * (int32_t)r[rt];

            r[rd] = ee->lo = (int32_t)v;
            ee->hi = (int32_t)(v >> 32);
            break;
        }
        case 26:
            if ((int32_t)r[rt] == 0) unknown(at, w);
            ee->lo = (int32_t)((int64_t)(int32_t)r[rs] / (int32_t)r[rt]);
            ee->hi = (int32_t)((int64_t)(int32_t)r[rs] % (int32_t)r[rt]);
            break;
        case 33: r[rd] = (int32_t)((uint32_t)r[rs] + (uint32_t)r[rt]); break;
        case 35: r[rd] = (int32_t)((uint32_t)r[rs] - (uint32_t)r[rt]); break;
        case 36: r[rd] = r[rs] & r[rt]; break;
        case 37: r[rd] = r[rs] | r[rt]; break;
        case 38: r[rd] = r[rs] ^ r[rt]; break;
        case 39: r[rd] = ~(r[rs] | r[rt]); break;
        case 42: r[rd] = r[rs] < r[rt]; break;
        case 43: r[rd] = (uint64_t)r[rs] < (uint64_t)r[rt]; break;
        case 45: r[rd] = (int64_t)((uint64_t)r[rs] + (uint64_t)r[rt]); break;
        case 56: r[rd] = (int64_t)((uint64_t)r[rt] << sa); break;
        case 60: r[rd] = (int64_t)((uint64_t)r[rt] << (sa + 32)); break;
        case 62: r[rd] = (int64_t)((uint64_t)r[rt] >> (sa + 32)); break;
        case 63: r[rd] = r[rt] >> (sa + 32); break;
        default: unknown(at, w);
        }
        break;
    case 1:
        if (rt > 3) unknown(at, w);
        taken = (rt & 1) ? r[rs] >= 0 : r[rs] < 0;
        likely = rt & 2;
        break;
    case 3: r[31] = at + 8; /* fall through */
    case 2: ee->jump = (at & 0xf0000000) | (w & 0x3ffffff) << 2; return JUMP;
    case 4: case 20: taken = r[rs] == r[rt]; likely = w >> 30; break;
    case 5: case 21: taken = r[rs] != r[rt]; likely = w >> 30; break;
    case 6: case 22: taken = r[rs] <= 0; likely = w >> 30; break;
    case 7: case 23: taken = r[rs] > 0; likely = w >> 30; break;
    case 9: r[rt] = (int32_t)ea; break;
    case 10: r[rt] = r[rs] < imm; break;
    case 11: r[rt] = (uint64_t)r[rs] < (uint64_t)(int64_t)imm; break;
    case 12: r[rt] = r[rs] & (w & 0xffff); break;
    case 13: r[rt] = r[rs] | (w & 0xffff); break;
    case 14: r[rt] = r[rs] ^ (w & 0xffff); break;
    case 15: r[rt] = (int32_t)(w << 16); break;
    case 17:
        if (rs == 0) r[rt] = (int32_t)ee->f[rd];
        else if (rs == 4) ee->f[rd] = (uint32_t)r[rt];
        else if (rs == 8) { taken = (rt & 1) == ee->flag; likely = rt & 2; }
        else run_float(ee, w, at);
        break;
    case 25: r[rt] = r[rs] + imm; break;
    case 28: {                      /* the second multiplier */
        const int64_t v = (int64_t)(int32_t)r[rs] * (int32_t)r[rt];

        if ((w & 63) == 0) {
            const int64_t sum = v + (int64_t)((uint64_t)ee->hi << 32 | (uint32_t)ee->lo);

            r[rd] = ee->lo = (int32_t)sum;
            ee->hi = (int32_t)(sum >> 32);
        } else if ((w & 63) == 32) {
            const int64_t sum = v + (int64_t)((uint64_t)ee->hi1 << 32 | (uint32_t)ee->lo1);

            r[rd] = ee->lo1 = (int32_t)sum;
            ee->hi1 = (int32_t)(sum >> 32);
        } else if ((w & 63) == 24) {
            r[rd] = ee->lo1 = (int32_t)v;
            ee->hi1 = (int32_t)(v >> 32);
        } else if ((w & 63) == 16) {
            r[rd] = ee->hi1;
        } else if ((w & 63) == 17) {
            ee->hi1 = r[rs];
        } else if ((w & 63) == 18) {
            r[rd] = ee->lo1;
        } else if ((w & 63) == 19) {
            ee->lo1 = r[rs];
        } else {
            unknown(at, w);
        }
        break;
    }
    case 32: r[rt] = MEM(int8_t, ea); break;
    case 33: r[rt] = MEM(int16_t, ea); break;
    case 35: r[rt] = MEM(int32_t, ea); break;
    case 36: r[rt] = MEM(uint8_t, ea); break;
    case 37: r[rt] = MEM(uint16_t, ea); break;
    case 40: MEM(uint8_t, ea) = (uint8_t)r[rt]; break;
    case 41: MEM(uint16_t, ea) = (uint16_t)r[rt]; break;
    case 43: MEM(uint32_t, ea) = (uint32_t)r[rt]; break;
    case 49: ee->f[rt] = MEM(uint32_t, ea); break;
    case 55: r[rt] = MEM(int64_t, ea); break;
    case 57: MEM(uint32_t, ea) = ee->f[rt]; break;
    case 63: MEM(int64_t, ea) = r[rt]; break;
    default: unknown(at, w);
    }
    r[0] = 0;
    if (taken < 0) {
        return ON;
    }
    ee->jump = at + 4 + ((uint32_t)imm << 2);
    return taken ? JUMP : likely ? SKIP : STAY;
}

/* Runs from pc until the code returns to address 0. */
static void run(Ee *ee, uint32_t pc)
{
    ee->r[31] = 0;
    while (pc != 0) {
        if (pc >= CODE_END) {
            unknown(pc, 0);
        }
        const int after = step(ee, pc, MEM(uint32_t, pc));

        if (after == JUMP) {
            const uint32_t target = ee->jump;

            step(ee, pc + 4, MEM(uint32_t, pc + 4));
            pc = target;
        } else {
            pc += after == SKIP ? 8 : 4;
        }
    }
}

/* The decoders themselves are too slow for that. adx-check.py writes their instructions as lines of these, so that the compiler makes one function of each. */
#define STEP(at, word) at_##at: step(ee, 0x##at, 0x##word);
#define BRANCH(at, word, after, target, next)                 \
    at_##at: {                                                \
        const int then = step(ee, 0x##at, 0x##word);          \
                                                              \
        if (then != SKIP) step(ee, 0x##at + 4, 0x##after);    \
        if (then == JUMP) goto at_##target;                   \
        goto at_##next;                                       \
    }
#define RETURN(at, after) at_##at: step(ee, 0x##at + 4, 0x##after); *all = here; return;
#define FUNCTION(at) static void run_##at(Ee *all) { Ee here = *all, *const ee = &here;
#include "adx-check-retail.h"

/* The first eight arguments go in registers, the rest on the stack, eight bytes apart. */
static int32_t retail(Ee *ee, uint32_t function, int count, const uint32_t *args)
{
    memset(ee->r, 0, sizeof ee->r);
    ee->r[29] = STACK;
    for (int i = 0; i < count; i++) {
        if (i < 8) {
            ee->r[4 + i] = (int32_t)args[i];
        } else {
            MEM(int64_t, STACK + 8 * (uint32_t)(i - 8)) = (int32_t)args[i];
        }
    }
    switch (function) {
    case ADX_MONO: run_53a410(ee); break;
    case ADX_STEREO: run_53a9b8(ee); break;
    case ADX_MIXED: run_53a5f0(ee); break;
    default: run(ee, function);
    }
    return (int32_t)ee->r[2];
}

#define RETAIL(function, ...) retail(ee, function, sizeof((uint32_t[]){__VA_ARGS__}) / 4, (uint32_t[]){__VA_ARGS__})

static void load_elf(Ee *ee, const char *path)
{
    FILE *file = fopen(path, "rb");
    uint8_t head[52], entry[32];
    uint32_t table;
    uint16_t count;

    ee->ram = mmap(NULL, RAM, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (file == NULL || ee->ram == MAP_FAILED || fread(head, sizeof head, 1, file) != 1) {
        perror(path);
        exit(2);
    }
    memcpy(&table, head + 28, 4);
    memcpy(&count, head + 44, 2);
    for (int i = 0; i < count; i++) {
        uint32_t p[8];

        fseek(file, (long)table + 32 * i, SEEK_SET);
        if (fread(entry, sizeof entry, 1, file) != 1) exit(2);
        memcpy(p, entry, sizeof p);
        if (p[0] == 1 && p[4] != 0) {
            fseek(file, (long)p[1], SEEK_SET);
            if (p[2] + p[4] > SCRATCH || fread(ee->ram + p[2], p[4], 1, file) != 1) exit(2);
        }
    }
    fclose(file);
}

/* ---- the comparison */

/* What the header readers give, in the same order on both sides. */
typedef struct {
    int32_t results[7];
    int16_t length, footer;
    int8_t code, bits, block, channels;
    int32_t rate, total, block_samples;
    uint16_t cutoff;
    uint8_t version, revision;
    int16_t delays[4];
    int32_t inserted, loop_start, loop_start_at, loop_end, loop_end_at, ainf;
    int16_t loops, loop_type, volume, pan[2];
    uint8_t id[16];
} Header;

#define AT(field) (SCRATCH + (uint32_t)offsetof(Header, field))

static Header port_header(const uint8_t *d, int32_t size)
{
    Header h = {0};

    h.results[0] = ADX_DecodeInfo(d, size, &h.length, &h.code, &h.bits, &h.block, &h.channels, &h.rate, &h.total, &h.block_samples);
    h.results[1] = p3dup_ADX_DecodeInfoExADPCM2(d, size, &h.cutoff);
    h.results[2] = ADX_DecodeInfoExVer(d, size, &h.version, &h.revision);
    h.results[3] = ADX_DecodeInfoExIdly(d, size, h.delays, h.delays + 2);
    h.results[4] = ADX_DecodeInfoExLoop(d, size, &h.inserted, &h.loops, &h.loop_type, &h.loop_start, &h.loop_start_at, &h.loop_end, &h.loop_end_at);
    h.results[5] = ADX_DecodeInfoAinf(d, size, &h.ainf, h.id, &h.volume, h.pan);
    return h;
}

static Header retail_header(Ee *ee, int32_t size)
{
    Header h = {0};
    int32_t results[6];

    memset(ee->ram + SCRATCH, 0, sizeof h);
    results[0] = RETAIL(ADX_INFO, FILE_AT, size, AT(length), AT(code), AT(bits), AT(block), AT(channels), AT(rate), AT(total), AT(block_samples));
    results[1] = RETAIL(ADX_CUTOFF, FILE_AT, size, AT(cutoff));
    results[2] = RETAIL(ADX_VERSION, FILE_AT, size, AT(version), AT(revision));
    results[3] = RETAIL(ADX_DELAYS, FILE_AT, size, AT(delays), AT(delays) + 4);
    results[4] = RETAIL(ADX_LOOP, FILE_AT, size, AT(inserted), AT(loops), AT(loop_type), AT(loop_start), AT(loop_start_at), AT(loop_end), AT(loop_end_at));
    results[5] = RETAIL(ADX_AINF, FILE_AT, size, AT(ainf), AT(id), AT(volume), AT(pan));
    memcpy(&h, ee->ram + SCRATCH, sizeof h);
    memcpy(h.results, results, sizeof results);
    return h;
}

typedef struct {
    int16_t history[2][2], key, first, second;
} Decoder;

#define STATE (SCRATCH + 0x1000)

static int32_t port_decode(Decoder *d, uint8_t *in, int32_t frames, int channels, int mix, int16_t *left, int16_t *right)
{
    if (channels == 1) {
        return func_0053a410(in, frames, left, d->history[0], d->first, d->second, &d->key, 0, 0);
    }
    return (mix ? func_0053a5f0 : func_0053a9b8)(in, frames, left, d->history[0], right, d->history[1], d->first, d->second, &d->key, 0, 0);
}

static int32_t retail_decode(Ee *ee, Decoder *d, uint32_t in, int32_t frames, int channels, int mix)
{
    int32_t done;

    MEM(Decoder, STATE) = *d;
    if (channels == 1) {
        done = RETAIL(ADX_MONO, in, frames, LEFT_AT, STATE, d->first, d->second, STATE + 8, 0, 0);
    } else {
        done = RETAIL(mix ? ADX_MIXED : ADX_STEREO, in, frames, LEFT_AT, STATE, RIGHT_AT, STATE + 4, d->first, d->second, STATE + 8, 0, 0);
    }
    *d = MEM(Decoder, STATE);
    return done;
}

typedef struct {
    long differing, largest;
} Difference;

static void count_differences(Difference *sum, const int16_t *a, const int16_t *b, long samples)
{
    if (memcmp(a, b, (size_t)samples * 2) == 0) {
        return;
    }
    for (long i = 0; i < samples; i++) {
        const long apart = labs((long)a[i] - b[i]);

        sum->differing += apart != 0;
        sum->largest = apart > sum->largest ? apart : sum->largest;
    }
}

/* The port decodes in requests of changing size, as the ring makes them, the retail code in one. Both run into the frame that ends the file. */
static int32_t port_in_requests(Decoder *d, uint8_t *in, int32_t frames, int channels, int mix, int16_t *left, int16_t *right)
{
    int32_t done = 0;

    for (uint32_t turn = 1; done < frames; turn++) {
        int32_t request = (int32_t)(turn * 37 % 61 + 1) * channels;

        request = request < frames - done ? request : frames - done;
        const int32_t got = port_decode(d, in + 18 * done, request, channels, mix, left + done / channels * 32, right + done / channels * 32);

        done += got;
        if (got < request) {
            break;
        }
    }
    return done;
}

static void check(Ee *ee, uint8_t *data, int32_t size, const char *name, FILE *out)
{
    static int16_t *left, *right, *third;
    const Header ours = port_header(data, size), theirs = retail_header(ee, size);
    const Header *h = &theirs;
    Decoder a = {0}, b = {0};
    Difference samples = {0}, mixed = {0}, model = {0};
    char faults[256] = "";

    if (memcmp(&ours, &theirs, sizeof ours) != 0) {
        strcat(faults, " header");
    }
    if (h->results[0] != 0 || h->code != 3 || h->block != 18 || h->bits != 4 || h->channels < 1 || h->channels > 2 || h->revision != 0) {
        fprintf(out, "%s\tkind\tcode=%d block=%d bits=%d channels=%d revision=%d\n", name, h->code, h->block, h->bits, h->channels, h->revision);
        return;
    }
    if (left == NULL) {
        left = malloc(OUT_ROOM);
        right = malloc(OUT_ROOM);
        third = malloc(2 * (size_t)OUT_ROOM);
    }
    func_00539858(h->cutoff, h->rate, &a.first, &a.second);
    RETAIL(ADX_COEFFICIENTS, h->cutoff, h->rate, STATE + 10, STATE + 12);
    b.first = MEM(int16_t, STATE + 10);
    b.second = MEM(int16_t, STATE + 12);
    if (a.first != b.first || a.second != b.second) {
        strcat(faults, " coefficients");
    }
    const Decoder start_a = a, start_b = b;
    const int channels = h->channels;
    const int32_t frames = (size - h->length) / 18 / channels * channels;

    if (h->length + 18 > size || (uint32_t)(frames / channels) * 64u > OUT_ROOM) {
        fprintf(out, "%s\tkind\tsize=%d\n", name, size);
        return;
    }
    const int32_t done_a = port_in_requests(&a, data + h->length, frames, channels, 0, left, right);
    const int32_t done_b = retail_decode(ee, &b, FILE_AT + (uint32_t)h->length, frames, channels, 0);
    const long length = (long)done_b / channels * 32;

    if (done_a != done_b) {
        strcat(faults, " length");
    } else {
        count_differences(&samples, left, (int16_t *)(ee->ram + LEFT_AT), length);
        if (channels == 2) {
            count_differences(&samples, right, (int16_t *)(ee->ram + RIGHT_AT), length);
        }
    }
    if (a.key != b.key || (done_b == frames && memcmp(a.history, b.history, 4 * (size_t)channels) != 0)) {
        strcat(faults, " state");
    }
    sound_adx(data + h->length, done_b / channels, channels, h->rate, h->cutoff, third);
    for (int c = 0; c < channels; c++) {
        int16_t *side = c == 0 ? left : right;

        for (long i = 0; i < length; i++) {
            side[i] = third[i * channels + c];
        }
        count_differences(&model, side, (int16_t *)(ee->ram + (c == 0 ? LEFT_AT : RIGHT_AT)), length);
    }
    if (h->loops == 1) {
        /* A second pass starts with the state of the first at the loop's start, in the middle of a frame or not; the retail trap keeps it there. */
        Decoder at_a = start_a, at_b = start_b;
        const int32_t before = (h->loop_start_at - h->length) / 18, all = (h->loop_end + 31) / 32 * channels;

        if (h->loop_start_at < h->length || (h->loop_start_at - h->length) % (18 * channels) != 0 || before / channels != (h->loop_start + 31) / 32 ||
            h->loop_start % 32 != 0 || all > done_b || h->loop_end > h->total) {
            strcat(faults, " loop-place");
        } else {
            port_in_requests(&at_a, data + h->length, before, channels, 0, left, right);
            retail_decode(ee, &at_b, FILE_AT + (uint32_t)h->length, before, channels, 0);
            port_in_requests(&at_a, data + h->loop_start_at, all - before, channels, 0, left, right);
            retail_decode(ee, &at_b, FILE_AT + (uint32_t)h->loop_start_at, all - before, channels, 0);
            count_differences(&samples, left, (int16_t *)(ee->ram + LEFT_AT), h->loop_end - h->loop_start);
            if (channels == 2) {
                count_differences(&samples, right, (int16_t *)(ee->ram + RIGHT_AT), h->loop_end - h->loop_start);
            }
        }
    }
    if (channels == 2) {                /* the game's mono option */
        a = start_a;
        b = start_b;
        port_in_requests(&a, data + h->length, frames, channels, 1, left, right);
        retail_decode(ee, &b, FILE_AT + (uint32_t)h->length, frames, channels, 1);
        count_differences(&mixed, left, (int16_t *)(ee->ram + LEFT_AT), length);
        count_differences(&mixed, right, (int16_t *)(ee->ram + RIGHT_AT), length);
    }
    if (length < h->total) {
        strcat(faults, " short");
    }
    if (samples.differing != 0) strcat(faults, " samples");
    if (mixed.differing != 0) strcat(faults, " mixed");
    if (model.differing != 0) strcat(faults, " model");
    fprintf(out, "%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%ld\t%d\t%d\t%ld\t%ld\t%ld\t%ld\t%ld\t%ld\n", name, *faults ? faults + 1 : "same", channels, h->rate, h->cutoff,
            h->version, h->loops, h->loop_start, h->loop_end, h->total, length, b.first, b.second, samples.differing, samples.largest, mixed.differing, mixed.largest,
            model.differing, model.largest);
}

/* ---- the movies: sfd_demux.c reads the disc through these */

static int film_file;
static long long film_place, film_size, film_at;

int vfs_open(const char *path, int writable) { (void)path; (void)writable; film_at = 0; return 1; }
int vfs_close(int fd) { (void)fd; return 0; }
long long vfs_seek(int fd, long long offset, int whence)
{
    (void)fd;
    return film_at = offset + (whence == 1 ? film_at : whence == 2 ? film_size : 0);
}
int vfs_read(int fd, void *to, int n)
{
    (void)fd;
    n = n < film_size - film_at ? n : (int)(film_size - film_at);
    n = (int)pread(film_file, to, (size_t)n, film_place + film_at);
    film_at += n > 0 ? n : 0;
    return n;
}
int vfs_read_extent(int fd, int n, FILE **fp, long long *offset, long long *at) { (void)fd; (void)n; (void)fp; (void)offset; (void)at; return -1; }
void vfs_read_delivered(int fd, const void *to, int n, long long at, uint64_t start) { (void)fd; (void)to; (void)n; (void)at; (void)start; }
int p4_io_available(FILE *fp) { (void)fp; return 0; }
void *p4_io_submit(FILE *fp, long long offset, size_t n) { (void)fp; (void)offset; (void)n; return NULL; }
int p4_io_finish(void *job, void *to) { (void)job; (void)to; return -1; }
void p4_io_free(void *job) { (void)job; }

static void check_movie(Ee *ee, const char *name, FILE *out)
{
    SfdDemux *film = sfd_demux_open(name);
    P4Adx *adx = p4adx_open();
    uint8_t *data = ee->ram + FILE_AT;
    int32_t size = 0;
    int64_t first_sound = -1, first_picture = -1;
    int others = 0, refused = 0;
    SfdPacket packet;
    char faults[256] = "";

    while (sfd_demux_next(film, &packet)) {
        if (packet.stream_id == 0xC0) {
            if (size + packet.size > (int32_t)(LEFT_AT - FILE_AT)) {
                fprintf(out, "%s\tkind\ttoo long\n", name);
                return;
            }
            memcpy(data + size, packet.data, (size_t)packet.size);
            size += packet.size;
            refused |= p4adx_feed(adx, packet.data, packet.size) != 0;
            first_sound = first_sound < 0 && packet.has_pts ? packet.pts : first_sound;
        } else if (packet.stream_id == SFD_STREAM_VIDEO0) {
            first_picture = packet.has_pts && (first_picture < 0 || packet.pts < first_picture) ? packet.pts : first_picture;
        } else if (packet.stream_id >= 0xC0) {
            others++;
        }
    }
    if (!sfd_demux_failed(film) && others == 0 && size == 0) {
        fprintf(out, "%s\tsilent\n", name);
        return;
    }
    if (sfd_demux_failed(film) || others != 0 || size < 16) {
        fprintf(out, "%s\tkind\tfailed=%d other streams=%d sound=%d\n", name, sfd_demux_failed(film), others, size);
        return;
    }
    const Header h = retail_header(ee, size);
    Decoder d = {0};
    Difference samples = {0};

    if (h.results[0] != 0 || h.code != 3 || h.block != 18 || h.bits != 4 || h.channels < 1 || h.channels > 2 || h.revision != 0) {
        fprintf(out, "%s\tkind\tcode=%d block=%d bits=%d channels=%d revision=%d\n", name, h.code, h.block, h.bits, h.channels, h.revision);
        return;
    }
    RETAIL(ADX_COEFFICIENTS, h.cutoff, h.rate, STATE + 10, STATE + 12);
    d.first = MEM(int16_t, STATE + 10);
    d.second = MEM(int16_t, STATE + 12);
    const int channels = h.channels;
    const int32_t frames = (size - h.length) / 18 / channels * channels;
    const long length = (long)retail_decode(ee, &d, FILE_AT + (uint32_t)h.length, frames, channels, 0) / channels * 32;
    const int have = p4adx_available(adx);
    int16_t *ours = malloc(((size_t)have + 1) * (size_t)channels * 2), *side = malloc(((size_t)have + 1) * 2);

    if (refused || p4adx_channels(adx) != channels || p4adx_sample_rate(adx) != h.rate) strcat(faults, " header");
    if (have != length) {
        strcat(faults, " length");
    } else {
        p4adx_pull(adx, ours, have);
        for (int c = 0; c < channels; c++) {
            for (long i = 0; i < length; i++) {
                side[i] = ours[i * channels + c];
            }
            count_differences(&samples, side, (int16_t *)(ee->ram + (c == 0 ? LEFT_AT : RIGHT_AT)), length);
        }
    }
    if (length < h.total) strcat(faults, " short");
    if (samples.differing != 0) strcat(faults, " samples");
    fprintf(out, "%s\t%s\t%d\t%d\t%d\t%d\t%d\t%lld\t%lld\t%d\t%ld\t%d\t%d\t%ld\t%ld\n", name, *faults ? faults + 1 : "same", channels, h.rate, h.cutoff, h.version,
            h.loops, (long long)first_sound, (long long)first_picture, h.total, length, d.first, d.second, samples.differing, samples.largest);
    free(ours);
    free(side);
    p4adx_close(adx);
    sfd_demux_close(film);
}

static void work(const char *iso, Ee *ee, char *list, atomic_int *turn, FILE *out)
{
    const int file = open(iso, O_RDONLY);
    int line = 0, mine = atomic_fetch_add(turn, 1);

    p4pc_fpu_ee_mode();
    for (char *at = strtok(list, "\n"); at != NULL; at = strtok(NULL, "\n"), line++) {
        long long place;
        int size, name;

        if (line != mine) {
            continue;
        }
        mine = atomic_fetch_add(turn, 1);
        if (sscanf(at, "%lld %d %n", &place, &size, &name) == 2 && strstr(at + name, ".SFD") != NULL) {
            film_file = file;
            film_place = place;
            film_size = size;
            check_movie(ee, at + name, out);
            continue;
        }
        if (sscanf(at, "%lld %d %n", &place, &size, &name) != 2 || size < 16 || (uint32_t)size > LEFT_AT - FILE_AT - 64) {
            fprintf(out, "%s\tkind\tunreadable\n", at);
            continue;
        }
        uint8_t *data = ee->ram + FILE_AT;

        for (long got = 0, n; got < size; got += n) {
            n = pread(file, data + got, (size_t)(size - got), place + got);
            if (n <= 0) {
                perror(iso);
                exit(2);
            }
        }
        check(ee, data, size, at + name, out);
    }
    fflush(out);
}

int main(int count, char **args)
{
    Ee ee = {0};
    char *list = NULL;
    size_t room = 0;
    int status, failed = 0;

    if (count != 4) {
        fprintf(stderr, "adx-check ISO ELF PROCESSES < list\n");
        return 2;
    }
    const int turns = atoi(args[3]);
    FILE *parts[turns];
    atomic_int *turn = mmap(NULL, sizeof *turn, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);

    load_elf(&ee, args[2]);
    if (getdelim(&list, &room, '\0', stdin) < 0) {
        return 2;
    }
    for (int i = 0; i < turns; i++) {
        parts[i] = tmpfile();
        if (fork() == 0) {
            work(args[1], &ee, list, turn, parts[i]);
            _exit(0);
        }
    }
    while (wait(&status) > 0) {
        failed |= status != 0;
    }
    for (int i = 0, c; i < turns; i++) {
        rewind(parts[i]);
        while ((c = getc(parts[i])) != EOF) {
            putchar(c);
        }
    }
    return failed ? 2 : 0;
}
