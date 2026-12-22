/* The port's material user data lookups (overrides/001a6350.c, 001a6400.c, 001a64f0.c, 001a7370.c, 001a7910.c) and its strcmp (src/platform/ee_bytes.c) against
 * retail's: random materials with up to six arrays, some without data (a removed array), of every format, with repeated, short and
 * unaligned names, must give the same values, colours and added arrays. The retail side is the decompilation's own C, copied below.
 *
 * Build and run (from the repository root):
 *   clang -m32 -std=gnu11 -O1 -Wall -Wextra -Werror -Iinclude tools/p3/tests/material_user_data_test.c -o material_user_data_test && ./material_user_data_test
 * -DGET_INT_FILE='"path"', -DHAS_DATA_FILE, -DFIND_FILE, -DCOLLECT_FILE, -DCOLOR_FILE or -DBYTES_FILE tests another version of a file: a broken one must fail.
 * Exit 0 = passes, 1 = a check failed. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#ifndef GET_INT_FILE
#define GET_INT_FILE "../../../overrides/001a6400.c"
#endif
#ifndef HAS_DATA_FILE
#define HAS_DATA_FILE "../../../overrides/001a64f0.c"
#endif
#ifndef FIND_FILE
#define FIND_FILE "../../../overrides/001a6350.c"
#endif
#ifndef COLLECT_FILE
#define COLLECT_FILE "../../../overrides/001a7370.c"
#endif
#ifndef COLOR_FILE
#define COLOR_FILE "../../../overrides/001a7910.c"
#endif
#ifndef BYTES_FILE
#define BYTES_FILE "../../../src/platform/ee_bytes.c"
#endif
#include BYTES_FILE

typedef uint8_t u8;
typedef int32_t s32;
typedef uint32_t u32;
typedef float f32;
typedef struct { u8 r, g, b, a; } RwRGBA;
typedef enum { rpNAUSERDATAFORMAT, rpINTUSERDATA, rpREALUSERDATA, rpSTRINGUSERDATA } RpUserDataFormat;
typedef struct { char *name; RpUserDataFormat format; s32 numElements; void *data; } RpUserDataArray;
enum { MAX_ARRAYS = 8, MAX_MATERIALS = 5, MATERIAL_ROUNDS = 400000, STRING_ROUNDS = 2000000 };
typedef struct {
    RwRGBA color;
    s32 numElements;
    RpUserDataArray arrays[MAX_ARRAYS];
    s32 values[MAX_ARRAYS];
} RpMaterial;
typedef struct { struct { RpMaterial **materials; u32 numMaterials; } matList; } RpGeometry;
typedef struct { RpGeometry *geometry; } RpAtomic;

static s32 RpMaterialGetUserDataArrayCount(const RpMaterial *material)
{
    s32 count = 0;
    for (s32 i = 0; i < material->numElements; i++) count += material->arrays[i].data != NULL;
    return count;
}
static RpUserDataArray *RpMaterialGetUserDataArray(const RpMaterial *material, s32 index)
{
    return index < material->numElements ? (RpUserDataArray *)&material->arrays[index] : NULL;
}
static s32 RpUserDataArrayGetInt(const RpUserDataArray *array, s32 index) { return ((const s32 *)array->data)[index]; }

static int retail_strcmp(const char *left, const char *right)
{
    const u8 *a = (const u8 *)left, *b = (const u8 *)right;
    while (*a != 0 && *a == *b) a++, b++;
    return (int)*a - (int)*b;
}
static s32 retail_get_int(const RpMaterial *material, const char *name)
{
    for (s32 i = 0; i < RpMaterialGetUserDataArrayCount(material); i++) {
        RpUserDataArray *array = RpMaterialGetUserDataArray(material, i);
        if (retail_strcmp(array->name, name) == 0 && array->format == rpINTUSERDATA) return RpUserDataArrayGetInt(array, 0);
    }
    return 0;
}
static u32 retail_has_data(const RpMaterial *material, const char *name)
{
    for (s32 i = 0; i < RpMaterialGetUserDataArrayCount(material); i++)
        if (retail_strcmp(RpMaterialGetUserDataArray(material, i)->name, name) == 0) return 1;
    return 0;
}

/* Without a match, the last array visited; retail leaves the result unset for a material without arrays. */
static RpUserDataArray *retail_find(const RpMaterial *material, const char *name)
{
    RpUserDataArray *array = NULL;
    for (s32 i = 0; i < RpMaterialGetUserDataArrayCount(material); i++) {
        array = RpMaterialGetUserDataArray(material, i);
        if (retail_strcmp(array->name, name) == 0) break;
    }
    return array;
}
static char color_name[] __attribute__((aligned(4))) = "per3modelMatColor";
static void K_Fldrc_EnsureMaterialColorBackup(RpMaterial *material)
{
    if (retail_has_data(material, color_name) == 0) {
        const s32 at = material->numElements++;
        material->values[at] = (s32)((u32)material->color.a << 24 | (u32)material->color.r << 16 | (u32)material->color.g << 8 | material->color.b);
        material->arrays[at] = (RpUserDataArray){color_name, rpINTUSERDATA, 1, &material->values[at]};
    }
}
static u32 scaled(u32 channel, f32 scale)
{
    const s32 value = (s32)((f32)(channel & 0xff) * scale);
    return (u32)value > 0xff ? 0xff : (u32)value;
}
static void retail_color_scale(RpAtomic *atomic, const f32 *tint)
{
    for (u32 i = 0; i < atomic->geometry->matList.numMaterials; i++) {
        RpMaterial *material = atomic->geometry->matList.materials[i];
        K_Fldrc_EnsureMaterialColorBackup(material);
        const u32 packed = (u32)retail_get_int(material, color_name);
        material->color = (RwRGBA){(u8)scaled(packed >> 16, tint[0]), (u8)scaled(packed >> 8, tint[1]), (u8)scaled(packed, tint[2]), (u8)scaled(packed >> 24, tint[3])};
    }
}

/* the decomp's table and, as retail reads one word past it for a kind it does not hold, the word after */
static const u32 sClumpKindRank[11] = {0, 1, 7, 8, 5, 6, 9, 2, 4, 3, 0x1234};
static void retail_collect(const RpMaterial *material, u32 *state)
{
    s32 kind = retail_get_int(material, "per3MatAlpha"), best = 0, rank = 0;
    if (retail_has_data(material, "per3TrnsWall")) {
        if (kind < 2) kind = 2;
        state[2] = 1;
    }
    while (best < 10 && state[0] != sClumpKindRank[best]) best++;
    while (rank < 10 && (u32)kind != sClumpKindRank[rank]) rank++;
    if (best < rank) state[0] = sClumpKindRank[rank];
    if (retail_has_data(material, "per3FogDisable") == 1) state[1] = 1;
}

#define strcmp func_00524128
#include GET_INT_FILE
#include HAS_DATA_FILE
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#include COLLECT_FILE
#pragma clang diagnostic pop
#include COLOR_FILE
#include FIND_FILE
#undef strcmp

static u32 seed = 1;
static u32 rnd(u32 n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

static void fail(const char *what, u32 round)
{
    fprintf(stderr, "material_user_data_test: FAIL %s (round %u, seed %08x)\n", what, (unsigned)round, (unsigned)seed);
    exit(1);
}

static const char *const texts[] = {"per3modelMatColor", "per3modelMatColo", "per3modelMatColor2", "per3MatAlpha", "per3TrnsWall", "per3FogDisable", "per3MatAlph", "per3TrnsWal", "per3FogDisabled", "per3", "per", ""};
enum { TEXTS = sizeof texts / sizeof texts[0] };
static char names[TEXTS][4][32] __attribute__((aligned(8))); /* bytes other than zero after each terminator */

static void random_material(RpMaterial *material)
{
    memset(material, 0, sizeof *material);
    const u32 color = rnd(1u << 24) | rnd(256) << 24;
    memcpy(&material->color, &color, 4);
    material->numElements = (s32)rnd(7);
    for (s32 i = 0; i < material->numElements; i++) {
        const u32 shift = rnd(4) == 0 ? rnd(4) : 0;
        material->values[i] = rnd(2) ? (s32)rnd(12) - 1 : (s32)(rnd(1u << 24) | rnd(256) << 24);
        material->arrays[i] = (RpUserDataArray){names[rnd(TEXTS)][shift] + shift, rnd(3) ? rpINTUSERDATA : (RpUserDataFormat)rnd(4), 1, rnd(8) ? &material->values[i] : NULL};
    }
}
/* Retail reads address 0 for the value of an integer array without data: not a state to compare. */
static int reads_null(const RpMaterial *material, const char *name)
{
    for (s32 i = 0; i < material->numElements; i++) {
        const RpUserDataArray *array = &material->arrays[i];
        if (array->data == NULL && array->format == rpINTUSERDATA && retail_strcmp(array->name, name) == 0) return 1;
    }
    return 0;
}
static void copy_material(RpMaterial *to, const RpMaterial *from)
{
    *to = *from;
    for (s32 i = 0; i < to->numElements; i++) if (to->arrays[i].data) to->arrays[i].data = &to->values[i];
}
static int same_material(const RpMaterial *a, const RpMaterial *b)
{
    if (memcmp(&a->color, &b->color, 4) || a->numElements != b->numElements || memcmp(a->values, b->values, sizeof a->values)) return 0;
    for (s32 i = 0; i < a->numElements; i++)
        if (a->arrays[i].name != b->arrays[i].name || a->arrays[i].format != b->arrays[i].format) return 0;
    return 1;
}

static void test_materials(void)
{
    static RpMaterial retail[MAX_MATERIALS], port[MAX_MATERIALS];
    RpMaterial *retail_list[MAX_MATERIALS], *port_list[MAX_MATERIALS];
    u32 found = 0;

    for (u32 round = 0; round < MATERIAL_ROUNDS; round++) {
        const u32 count = rnd(MAX_MATERIALS + 1);
        int skip = 0;
        u32 retail_state[3] = {rnd(11), 0, 0}, port_state[3];
        memcpy(port_state, retail_state, sizeof port_state);
        for (u32 m = 0; m < count; m++) {
            random_material(&retail[m]);
            copy_material(&port[m], &retail[m]);
            retail_list[m] = &retail[m];
            port_list[m] = &port[m];
            char name[32] __attribute__((aligned(4))); /* its own bytes after the terminator */
            for (u32 i = 0; i < sizeof name; i++) name[i] = (char)(1 + rnd(255));
            strcpy(name, texts[rnd(TEXTS)]);
            const u32 has = retail_has_data(&retail[m], name);
            found += has;
            const RpUserDataArray *match = retail_find(&retail[m], name);
            if (K_Misc_FindMaterialUserDataByName(&port[m], name) != (match ? &port[m].arrays[match - retail[m].arrays] : NULL)) fail("FindByName", round);
            if (K_Clump_MatUsrDataHasData(&port[m], name) != has) fail("HasData", round);
            if (!reads_null(&retail[m], name) && K_Clump_MatUsrDataGetInt(&port[m], name) != retail_get_int(&retail[m], name)) fail("GetInt", round);
            if (!reads_null(&retail[m], "per3MatAlpha")) {
                retail_collect(&retail[m], retail_state);
                if (K_Clump_CollectMaterialFlags(&port[m], port_state) != &port[m] || memcmp(retail_state, port_state, sizeof port_state)) fail("CollectMaterialFlags", round);
            }
            skip |= reads_null(&retail[m], color_name);
        }
        if (skip) continue;
        RpGeometry retail_geometry = {{retail_list, count}}, port_geometry = {{port_list, count}};
        RpAtomic retail_atomic = {&retail_geometry}, port_atomic = {&port_geometry};
        for (int pass = 0; pass < 2; pass++) {
            f32 tint[4];
            for (int c = 0; c < 4; c++) tint[c] = (f32)rnd(300) / 200.0f;
            retail_color_scale(&retail_atomic, tint);
            K_Clump_ApplyMaterialColorScale(&port_atomic, tint);
            for (u32 m = 0; m < count; m++) if (!same_material(&retail[m], &port[m])) fail("ColorScale", round);
        }
    }
    if (found == 0) fail("no lookup found anything", 0);
}

/* Strings that end at the last byte before an unreadable page: a read past the terminator's word faults. */
static void test_strings(void)
{
    enum { PAGE = 4096, SPAN = 40 };
    char *memory = mmap(NULL, PAGE * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED || mprotect(memory + PAGE, PAGE, PROT_NONE) || mprotect(memory + PAGE * 3, PAGE, PROT_NONE)) fail("mmap", 0);
    for (u32 round = 0; round < STRING_ROUNDS; round++) {
        const u32 length_a = rnd(SPAN), length_b = rnd(3) ? length_a : rnd(SPAN);
        char *a = memory + PAGE - 1 - length_a - (rnd(2) ? rnd(8) : 0);
        char *b = memory + PAGE * 3 - 1 - length_b - (rnd(2) ? rnd(8) : 0);
        for (u32 i = 0; i < length_a; i++) a[i] = (char)(1 + rnd(255));
        for (u32 i = 0; i < length_b; i++) b[i] = i < length_a ? a[i] : (char)(1 + rnd(255));
        a[length_a] = b[length_b] = 0;
        if (rnd(2) && length_b) b[rnd(length_b)] = (char)rnd(256);
        if (func_00524128(a, b) != retail_strcmp(a, b)) fail("strcmp", round);
    }
}

int main(void)
{
    for (u32 t = 0; t < TEXTS; t++) for (u32 shift = 0; shift < 4; shift++) {
        for (u32 i = 0; i < sizeof names[t][shift]; i++) names[t][shift][i] = (char)(1 + rnd(255));
        strcpy(names[t][shift] + shift, texts[t]);
    }
    test_strings();
    test_materials();
    puts("material_user_data_test: all checks passed");
    return 0;
}
