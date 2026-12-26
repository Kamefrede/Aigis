/* See frame_order_test.py: this text stands behind each of the three game units in turn (ORDER_UNIT 1 afterimages, 2 the status circle, 3 the town's icon), so
 * their own types and functions are the real ones. The heap, the frame and the atomic of RenderWare are here, with the library's own rule: destroying an atomic
 * takes it off the list of the frame it still names. */
int printf(const char *, ...);
void *calloc(unsigned, unsigned);
void exit(int);

/* the heap: a freed block is never given out again and keeps its filling, so a late write shows */
typedef struct Block { struct Block *next; unsigned size, freed, pad; } Block;
enum { FILL = 0xd5, FRAME_BYTES = 0xb0, FRAME_LIST = 0x90, ATOMIC_BYTES = 0x80 };
static Block *sBlocks;
static int sLate, sTwice, sAlive;
static void *take(unsigned n) { Block *b = calloc(1, sizeof *b + n); b->size = n; b->next = sBlocks; sBlocks = b; ++sAlive; return b + 1; }
static void give(void *p)
{
    Block *b = (Block *)p - 1;
    unsigned i;
    if (p == 0) return;
    if (b->freed) { ++sTwice; return; }
    b->freed = 1; --sAlive;
    for (i = 0; i < b->size; i++) ((unsigned char *)p)[i] = FILL;
}
static void look(void)
{
    Block *b;
    unsigned i;
    for (b = sBlocks; b != 0; b = b->next)
        if (b->freed)
            for (i = 0; i < b->size; i++)
                if (((unsigned char *)(b + 1))[i] != FILL) { ++sLate; break; }
}
RwGlobals rwGlobals;
void t_assert(const char *f, int l) __asm__("K_Assert");
void t_assert(const char *f, int l) { printf("assert %s:%d\n", f, l); exit(3); }

/* a link of a RenderWare list, an object that hangs on a frame (type and parent in 8 bytes, then its link), a frame (its list of objects at 0x90) */
typedef struct Link { struct Link *next, *prev; } Link;
typedef struct Hung { unsigned type; char *parent; Link link; } Hung;
static int sFrames, sAtomics, sMaterials;
static void *hung(void)
{
    char *frame = take(FRAME_BYTES);
    Hung *a = take(ATOMIC_BYTES);
    Link *list = (Link *)(frame + FRAME_LIST);
    a->parent = frame;
    list->next = list->prev = &a->link;
    a->link.next = a->link.prev = list;
    return a;
}
int t_frame(char *f) __asm__("FUN_004caf80");
int t_frame(char *f) { ++sFrames; give(f); return 1; }
int t_atomic(Hung *a) __asm__("func_00491a80");
int t_atomic(Hung *a)
{
    ++sAtomics;
    if (a->parent != 0) {   /* _rwObjectHasFrameReleaseFrame; a link out of a freed atomic would be the filling */
        a->link.prev->next = a->link.next;
        a->link.next->prev = a->link.prev;
        a->parent = 0;
    }
    give(a);
    return 1;
}
int t_thunk(Hung *a) __asm__("func_00474630");
int t_thunk(Hung *a) { return t_atomic(a); }
int t_material(void *m) __asm__("func_00494cc0");
int t_material(void *m) { ++sMaterials; give(m); return 1; }

static int check(const char *what, int frames, int materials, int alive)
{
    look();
    if (sLate == 0 && sTwice == 0 && sFrames == frames && sAtomics == frames && sMaterials == materials && sAlive == alive) return 0;
    printf("FAIL %s: a freed block was written %d times, freed twice %d, frames %d of %d, atomics %d, materials %d of %d, blocks left %d of %d\n", what, sLate, sTwice,
           sFrames, frames, sAtomics, sMaterials, materials, sAlive, alive);
    return 1;
}

#if ORDER_UNIT == 1
RuntimeListNode *gAfPackNodeHead, *gAfPackNodeTail;
static int sTrails, sBusy;
void t_trail(void *e) __asm__("effAfterDestroyTrail");
void t_trail(void *e) { (void)e; ++sTrails; }
int t_pending(const RuntimeResetEntry *e) __asm__("AfPackSectionHasPendingCommands");
int t_pending(const RuntimeResetEntry *e) { return *(const int *)e == sBusy; }   /* the pack whose number this is still runs */
void t_update(void *n) __asm__("AfPackUpdate");
void t_update(void *n) { (void)n; }
void t_draw(void *n) __asm__("AfPackDraw");
void t_draw(void *n) { (void)n; }
void *t_camera(void) __asm__("kwlnGetMainCamera");
void *t_camera(void) { return 0; }
void t_begin(void *c) __asm__("RwCameraBeginUpdate");
void t_begin(void *c) { (void)c; }
void t_end(void *c) __asm__("RwCameraEndUpdate");
void t_end(void *c) { (void)c; }
static void pack(int number, int sections)
{
    RuntimeListNode *n = take(sizeof *n + sections * (sizeof(RuntimeInterpolation) + sizeof(RuntimeRenderObjectSlot) + sizeof(RuntimeResetEntry)));
    int i;
    n->input = take(sizeof(AfPack));
    n->input->sectionCount = sections;
    n->input->owner = (void *)number;
    n->entries = (RuntimeInterpolation *)(n + 1);
    n->renderObjects = (RuntimeRenderObjectSlot *)(n->entries + sections);
    n->resets = (RuntimeResetEntry *)(n->renderObjects + sections);
    for (i = 0; i < sections; i++) {
        n->renderObjects[i].atomic = hung();
        n->renderObjects[i].material = take(0x20);
        *(int *)&n->resets[i] = number;
    }
    n->previous = gAfPackNodeTail;
    if (gAfPackNodeTail != 0) gAfPackNodeTail->next = n; else gAfPackNodeHead = n;
    gAfPackNodeTail = n;
}
/* three packs of 1, 2 and 3 pieces; the model of the middle one goes, then the first has run out, then the last: 3 blocks a piece, 2 a pack */
static int run(void)
{
    int bad = 0;
    pack(1, 1); pack(2, 2); pack(3, 3);
    AfPackReleaseByOwner((void *)9);
    bad |= check("nobody's model", 0, 0, 24);
    AfPackReleaseByOwner((void *)2);
    bad |= check("the model goes", 2, 2, 16);
    sBusy = 3;
    AfPackUpdateAfterEffectRenderTask(0);
    bad |= check("the first has run out", 3, 3, 11);
    if (gAfPackNodeHead == 0 || gAfPackNodeHead != gAfPackNodeTail || gAfPackNodeHead->input->sectionCount != 3) { printf("FAIL: the third pack is not the only one left\n"); bad = 1; }
    sBusy = 0;
    AfPackUpdateAfterEffectRenderTask(0);
    bad |= check("the last has run out", 6, 6, 0);
    if (gAfPackNodeHead != 0 || gAfPackNodeTail != 0 || sTrails != 6) { printf("FAIL: a pack or a trail is left (%d trails)\n", sTrails); bad = 1; }
    return bad;
}
#elif ORDER_UNIT == 2
static int run(void)
{
    static KwlnTask task;
    KDrawArcTaskWork *work = take(sizeof *work);
    work->render = take(sizeof *work->render);
    work->render->manager = hung();
    work->render->colorData = take(0x20);
    task.workData = work;
    K_Draw_DestroyCircleTask(&task);
    return check("the circle", 1, 1, 0);
}
#else
static int run(void)
{
    static BpeIconWork icon;
    int bad;
    sflEffIconDestroy(&icon);
    bad = check("no icon", 0, 0, 0);
    icon.object = hung();
    icon.flags = 1;
    sflEffIconDestroy(&icon);
    return bad | check("the icon", 1, 0, 0);
}
#endif

int main(void)
{
    int bad;
    rwGlobals.memFuncs.RwFree = give;
    bad = run();
    if (!bad) printf("frame_order_test unit %d: ok\n", ORDER_UNIT);
    return bad;
}
