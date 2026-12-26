/* See fade_free_test.py. The game's task lists, fades, clump lists and resources are real; the heap, the model and the resource list are here. */
#include "Kernel/Kwln/kwlnTask.h"
#include "Kosaka/Field/k_dungeon.h"
#include "Kosaka/k_clump.h"
#include "Scene/mt_scene.h"
#include "Scene/resrcManager.h"
#include "Graphics/Model/mdlManager.h"

int printf(const char *, ...);
void *calloc(unsigned, unsigned);
void exit(int);

/* the heap: a freed block is never given out again and keeps its filling, so a late write shows */
typedef struct Block { struct Block *next; unsigned size, freed, pad; } Block;
enum { FILL = 0xd5 };
static Block *sBlocks;
static int sFail, sLate, sTwice, sAlive;
static void *take(unsigned n) { Block *b = calloc(1, sizeof *b + n); b->size = n; b->next = sBlocks; sBlocks = b; ++sAlive; return b + 1; }
static void give(void *p)
{
    Block *b = (Block *)p - 1;
    unsigned i;
    if (p == NULL) return;
    if (b->freed) { ++sTwice; return; }
    b->freed = 1; --sAlive;
    for (i = 0; i < b->size; i++) ((unsigned char *)p)[i] = FILL;
}
static void look(void)
{
    Block *b;
    unsigned i;
    for (b = sBlocks; b != NULL; b = b->next)
        if (b->freed)
            for (i = 0; i < b->size; i++)
                if (((unsigned char *)(b + 1))[i] != FILL) { ++sLate; break; }
}
static void *rwCalloc(RwUInt32 count, RwUInt32 size, RwUInt32 hint) { (void)hint; return take(count * size); }
void *H_Malloc(u32 n) { return take(n); }
void H_Free(void *p) { give(p); }
void K_Assert(const char *f, s32 l) { printf("assert %s:%d\n", f, l); exit(3); }
void K_AbortStub(const char *f, s32 l) { K_Assert(f, l); }
int p4_dt_ticks = 1;
unsigned char gPads[4096], gWorkPads[4096];
u32 kwlnGetFlags(void) { return 0; }

RwGlobals rwGlobals;
static MtScene sScene;
extern MtScene *gMtScene;
static ResrcManager sManager;
static ResrcModelFld *sField;
Resrc *resrcMngGetRes(ResrcManager *m, u16 id) { (void)m; (void)id; return (Resrc *)sField; }
void resrcMngDestroyRes_(void) __asm__("resrcMngDestroyRes");
void resrcMngDestroyRes_(void) { give(sField); sField = NULL; }
RwRGBA *mdlGetColor(Model *m) { return (RwRGBA *)((char *)m + sizeof *m); }
void mdlSetColor(Model *m, const RwRGBA *c) { *mdlGetColor(m) = *c; }
/* the other kinds of resource, which this test has none of */
static void never(const char *what) { printf("FAIL: %s was called\n", what); exit(4); }
void mdlEffectDestroy_(void) __asm__("mdlEffectDestroy");
void mdlEffectDestroy_(void) { never("mdlEffectDestroy"); }
void RwMatrixDestroy_(void) __asm__("RwMatrixDestroy"), mdlGetClumpFrame_(void) __asm__("mdlGetClumpFrame"), func_004cb590_(void) __asm__("func_004cb590"), FldRc_Destroy_(void) __asm__("FldRc_Destroy");
void RwMatrixDestroy_(void) { never("RwMatrixDestroy"); }
void mdlGetClumpFrame_(void) { never("mdlGetClumpFrame"); }
void func_004cb590_(void) { never("func_004cb590"); }
void FldRc_Destroy_(void) { never("FldRc_Destroy"); }
void mdlDestroy(Model *m) { K_Clump_FreeState(m->clumpState); give(m); }

extern void *K_FldDungeon_UpdateAtomicFadeCtlTask(KwlnTask *), *K_FldDungeon_UpdateRmdFadeCtlTask(KwlnTask *);
extern void K_FldDungeon_DestroyAtomicFadeCtlTask(KwlnTask *), K_FldDungeon_DestroyRmdFadeCtlTask(KwlnTask *);
typedef struct { s32 state; ResrcModelFld *modelFld; s32 frames; f32 goal; u32 pad; } ModelWork;

static void *wallRun(KwlnTask *t) { (void)t; return (void *)KWLNTASK_CONTINUE; }
static KClumpFreeState *clump(DungeonNode *node[27])
{
    KClumpFreeState *s = take(sizeof *s);
    int i;
    for (i = 26; i >= 0; i--) {
        node[i] = take(sizeof *node[i]);
        node[i]->alpha = 1.0f;
        node[i]->next = (DungeonNode *)s->lists[i / 3];
        s->lists[i / 3] = (KClumpMaterialNode *)node[i];
        s->nodeCount++;
    }
    return s;
}
static KwlnTask *fadeNode(KwlnTask *wall, DungeonNode *n, int frames)
{
    DungeonNodeFadeWork *w = take(sizeof *w);
    KwlnTask *t = kwlnTaskCreateWithAutoPriority(wall, KWLN_PRIO_GAME_ROOT_BASE, "atomic fade CTL", K_FldDungeon_UpdateAtomicFadeCtlTask, K_FldDungeon_DestroyAtomicFadeCtlTask, w);
    w->node = n; w->frames = frames; w->goal = 0.0f;
    return n->fadeTask = t;
}
static KwlnTask *fadeModel(KwlnTask *wall, ResrcModelFld *f, int frames)
{
    ModelWork *w = take(sizeof *w);
    KwlnTask *t = kwlnTaskCreateWithAutoPriority(wall, KWLN_PRIO_GAME_ROOT_BASE, "RMD fade CTL", K_FldDungeon_UpdateRmdFadeCtlTask, K_FldDungeon_DestroyRmdFadeCtlTask, w);
    w->modelFld = f; w->frames = frames; w->goal = 0.0f;
    return f->fadeTask = t;
}
static void ticks(int n) { while (n-- > 0) kwlnTaskMain(); }

/* `order`: 0 the wall's task ends first and the floor is freed in the same frame (BATTLE_TEARDOWN), 1 the floor first, 2 only the floor goes */
static void part(int model, int which, int age, int order)
{
    DungeonNode *node[27], *other[27];
    KClumpFreeState *here = clump(node), *there = clump(other);
    KwlnTask *wall = kwlnTaskInit("trans wall CTL", 100, wallRun, NULL, NULL), *stays;
    const int late = sLate, twice = sTwice;
    int alive;
    f32 was;

    if (model) {
        sField = take(sizeof *sField);
        sField->base.resTypeId = RESRC_MAKE_TYPEID(1, RESRC_TYPE_MODELFLD);
        sField->mdl = take(sizeof *sField->mdl + sizeof(RwRGBA));
        sField->mdl->clumpState = here;
        mdlGetColor(sField->mdl)->a = 255;
    }
    ticks(2);
    if (model) fadeModel(wall, sField, 2); else fadeNode(wall, node[which], 2);
    stays = fadeNode(NULL, other[which], 9);   /* a wall of something that stays */
    ticks(age);
    was = other[which]->alpha;
    if (order == 0) kwlnTaskDestroyWithHierarchy(wall);
    if (model) { MT_Scene_DestroyRes(sField->base.resTypeId); } else K_Clump_FreeState(here);
    if (order == 1) kwlnTaskDestroyWithHierarchy(wall);
    ticks(3);
    look();
    if (sLate != late || sTwice != twice) {
        if (!sFail++) printf("FAIL: %s, node %d, %d frames after its start, order %d: %s\n", model ? "model fade" : "node fade", which, age, order, sLate != late ? "a freed block was written" : "a block was freed twice");
        exit(1);   /* one is enough: the heap keeps the mark */
    }
    if (!(other[which]->alpha < was) || other[which]->fadeTask != stays) { printf("FAIL: the other wall's fade stopped\n"); exit(1); }
    ticks(12);
    if (other[which]->alpha != 0.0f || other[which]->fadeTask != NULL) { printf("FAIL: the other wall's fade did not end by itself\n"); exit(1); }
    if (order == 2) kwlnTaskDestroyWithHierarchy(wall);
    ticks(4);
    K_Clump_FreeState(there);
    ticks(2);
    look();
    alive = sAlive;
    if (alive || sLate != late) { printf("FAIL: %d blocks kept, %d late writes\n", alive, sLate - late); exit(1); }
}

int main(void)
{
    int which, age, order, n = 0;
    rwGlobals.memFuncs.RwFree = give;
    rwGlobals.memFuncs.RwCalloc = rwCalloc;
    gMtScene = &sScene;
    sScene.resManager = &sManager;
    for (order = 0; order < 3; order++)
        for (age = 0; age < 7; age++) {
            for (which = 0; which < 27; which++, n++) part(0, which, age, order);
            part(1, 4, age, order); ++n;
        }
    printf("a floor goes while its walls fade: %d cases, no late write, nothing kept\n", n);
    return 0;
}
