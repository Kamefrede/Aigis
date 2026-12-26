/* A light added to a clump comes back from the walk over the clump's lights, is taken out and destroyed, and nothing outside the light is written.
 * clump.inc holds the functions of the RenderWare library with one side of the row of config/p4rw_fixes.txt: clump_light_test.py writes it and runs this. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int32_t RwInt32;
typedef uint32_t RwUInt32;
typedef uint8_t RwUInt8;
typedef struct RwLLLink RwLLLink;
struct RwLLLink { RwLLLink *next, *prev; };
typedef struct { RwLLLink link; } RwLinkList;
typedef struct { RwLinkList lightList; } RpClump;
typedef struct RpLight RpLight;
typedef RpLight *(*RpLightCallBack)(RpLight *light, void *data);

#define TRUE 1
#define __RWUNUSED__ __attribute__((unused))
#define RWAPIFUNCTION(x)
#define RWFUNCTION(x)
#define RWASSERT(x)
#define RWASSERTISTYPE(x, type)
#define RWRETURN(x) return (x)
#define rwLLLinkGetNext(l) ((l)->next)
#define rwLLLinkInitialize(l) ((l)->next = NULL, (l)->prev = NULL)
#define rwLinkListInitialize(l) ((l)->link.next = (l)->link.prev = &(l)->link)
#define rwLinkListEmpty(l) ((l)->link.next == &(l)->link)
#define rwLinkListAddLLLink(l, x) ((x)->next = (l)->link.next, (x)->prev = &(l)->link, (l)->link.next->prev = (x), (l)->link.next = (x))
#define rwLinkListRemoveLLLink(x) ((x)->prev->next = (x)->next, (x)->next->prev = (x)->prev)
#define rwLinkListGetFirstLLLink(l) ((l)->link.next)
#define rwLinkListGetTerminator(l) (&(l)->link)

/* The two words of the game, and the name that the library's symbol file gives the camera's. */
enum { LIGHT_EXT = 0x40, LIGHT_SIZE = 0x4c, CAMERA_EXT = 0x80, SLOT = 0x100, LIGHTS = 3 };
RwInt32 _rpClumpCameraExtOffset = CAMERA_EXT;
RwInt32 iGpffffb6b4 = LIGHT_EXT;
extern RwInt32 _rpClumpLightExtOffset __attribute__((alias("_rpClumpCameraExtOffset")));

static _Alignas(16) RwUInt8 slots[LIGHTS][SLOT];
static int destroyed[LIGHTS], strangers;

static void RpLightDestroy(RpLight *light)
{
    for (int i = 0; i < LIGHTS; i++) {
        if ((RwUInt8 *)light == slots[i]) {
            destroyed[i]++;
            return;
        }
    }
    strangers++;
}

RpClump *RpClumpRemoveLight(RpClump *clump, RpLight *light);
#include "clump.inc"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "clump_light_test: FAIL %s (line %d)\n", #c, __LINE__); fails = 1; } } while (0)

static RpLight *expect_light(RpLight *light, void *data)
{
    int *count = data;
    int known = 0;
    for (int i = 0; i < LIGHTS; i++) known |= (RwUInt8 *)light == slots[i];
    CHECK(known);
    (*count)++;
    return light;
}

int main(void)
{
    RpClump clump;
    int count = 0;

    memset(slots, 0xa5, sizeof slots);
    rwLinkListInitialize(&clump.lightList);
    for (int i = 0; i < LIGHTS; i++) {
        ClumpInitLightExt(slots[i], LIGHT_EXT, LIGHT_SIZE - LIGHT_EXT);
        RpClumpAddLight(&clump, (RpLight *)slots[i]);
        CHECK(RpLightGetClump((RpLight *)slots[i]) == &clump);
    }
    for (int i = 0; i < LIGHTS; i++) {
        for (int at = LIGHT_SIZE; at < SLOT; at++) {
            if (slots[i][at] != 0xa5) {
                CHECK(!"a write outside the light");
                break;
            }
        }
    }
    RpClumpForAllLights(&clump, expect_light, &count);
    CHECK(count == LIGHTS);
    if (fails) return 1; /* the walk gives no lights: to destroy them would write anywhere */

    RpClumpForAllLights(&clump, DestroyClumpLight, NULL);
    CHECK(rwLinkListEmpty(&clump.lightList));
    CHECK(strangers == 0);
    for (int i = 0; i < LIGHTS; i++) CHECK(destroyed[i] == 1);
    if (fails) return 1;
    printf("clump_light_test: ok\n");
    return 0;
}
