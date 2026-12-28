#!/usr/bin/env python3
"""Host test of tools/port64/gptr_rewrite.py: a pointer that an initializer puts into guest storage is translated, as an assigned one is.

clang's JSON keeps the children of a partly filled array initializer apart from every other node's. The rewriter did not see them, so
`DatPersonaWork *sorted[4] = {first, second, third};` held host pointers that each read translated once more: no triangle fusion had a result.

The unit below is rewritten, compiled as tools/port64/unit64.py compiles the mirror and run in a translated address space, as a 64-bit program
and as the i386 one with a fixed guest base (where a pointer and a guest word have the same size, as on the Vita). It then checks that the
build's own flags refuse a host pointer in a guest word.

Run: python3 tools/p3/tests/gptr_initializer_test.py
"""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent.parent
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "port64"))
import gptr_rewrite  # noqa: E402
import unit64  # noqa: E402

UNIT = """
typedef unsigned int u32;
typedef struct Node { int id; struct Node *next; } Node;
typedef struct Pair { Node *left; Node *right; int n; } Pair;
typedef struct Nest { Pair pair; Node *list[3]; int n; } Nest;
typedef Node *Row[3];
extern Node gNodes[4];
Node gNodes[4];

static int idOf(Node *n) { return n ? n->id : 0; }
static int listIds(Node **list, int count) { int i, sum = 0; for (i = 0; i < count; i++) sum = sum * 10 + idOf(list[i]); return sum; }
static int pairIds(Pair *p) { return idOf(p->left) * 100 + idOf(p->right) * 10 + p->n; }

int localFull(Node *a, Node *b) { Node *l[2] = {a, b}; return listIds(l, 2); }
int localPartial(Node *a, Node *b, Node *c) { Node *l[4] = {a, b, c}; l[3] = l[0]; l[0] = l[2]; return listIds(l, 4); }
int localEmpty(void) { Node *l[3] = {0}; return listIds(l, 3); }
int designated(Node *a, Node *b) { Node *l[5] = {[1] = a, [3] = b}; return listIds(l, 5); }
int designatedUnsized(Node *a) { Node *l[] = {[2] = a}; return listIds(l, 3) * 10 + sizeof l / sizeof l[0]; }
int structFull(Node *a, Node *b) { Pair p = {a, b, 7}; return pairIds(&p); }
int structPartial(Node *a) { Pair p = {a}; return pairIds(&p); }
int structDesignated(Node *a) { Pair p = {.right = a}; return pairIds(&p); }
int nested(Node *a, Node *b) { Nest n = {{a, b, 1}, {b}, 2}; return pairIds(&n.pair) * 1000 + listIds(n.list, 3); }
int arrayOfStructs(Node *a, Node *b) { Pair p[3] = {{a, b, 1}, {b}}; return pairIds(&p[0]) * 1000 + pairIds(&p[1]) + pairIds(&p[2]); }
int twoDimensions(Node *a, Node *b) { Node *l[2][3] = {{a, b}}; return listIds(l[0], 3) * 1000 + listIds(l[1], 3); }
int readsInside(Node *a) { int v[4] = {a->next->id, idOf(a->next->next)}; return v[0] * 1000 + v[1] * 100 + v[2] * 10 + v[3]; }
int wordInside(Node *a) { u32 v[3] = {(u32)a, (u32)a->next}; return ((Node *)v[0])->id * 10 + ((Node *)v[1])->id; }
int literalArray(Node *a, Node *b) { return listIds((Node *[3]){a, b}, 3); }
int literalUnsized(Node *a, Node *b) { return listIds((Node *[]){a, b}, 2); }
int literalStruct(Node *a, Node *b) { return pairIds(&(Pair){a, b, 3}); }
int literalPartial(Node *a) { Pair p = (Pair){a}; return pairIds(&p); }
int staticPartial(void) { static Node *l[4] = {&gNodes[1], &gNodes[2]}; return listIds(l, 4); }
int staticStruct(void) { static Nest n = {{&gNodes[1]}, {&gNodes[2]}, 5}; return pairIds(&n.pair) * 1000 + listIds(n.list, 3); }
int typedefRow(Node *a, Node *b) { Row row = {a, b}; Row rows[2] = {{b}}; return listIds(row, 3) * 1000 + listIds(rows[0], 3) + sizeof(rows); }
Node *gPartial[4] = {&gNodes[3], &gNodes[1]};
static const Row gRows[2] = {{&gNodes[2], &gNodes[3], &gNodes[1]}};
int globalPartial(void) { return listIds(gPartial, 4); }
int globalRow(int i) { return idOf(gRows[0][i]) * 100 + sizeof gRows; }
extern Node *throughCast(Node *a);
int castResult(Node *a) { int word = ((int (*)())(void *)throughCast)(a); return ((Node *)word)->id; }
"""

DRIVER = """
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
typedef struct { int id; uint32_t next; } Node;
#ifndef P4_GUEST_FIXED_BASE
uint8_t *p4_guest_base;
#endif
static int fails;
/* The block is one mapping; what is outside (this program's own globals) gets a window, as src/platform/guest.c gives the image. */
#define WINDOW 0x20000000u
static uintptr_t windowBase;
void *p4_g2h_slow(uint32_t a) { return a == 0 ? 0 : a >= WINDOW ? (void *)(windowBase + (a - WINDOW)) : (void *)(uintptr_t)a; }
uint32_t p4_h2g_slow(const void *p) { return p == 0 ? 0 : (uint32_t)((uintptr_t)p - windowBase) + WINDOW; }
static void (*inits[16])(void);
static int initCount;
void p4_guest_on_init(void (*fn)(void)) { inits[initCount++] = fn; }
extern Node gNodes[4];
static void check(const char *what, int got, int want) { if (got != want) { printf("FAIL: %s is %d, not %d\\n", what, got, want); fails++; } }
int localFull(void *, void *), localPartial(void *, void *, void *), localEmpty(void), designated(void *, void *), designatedUnsized(void *);
int structFull(void *, void *), structPartial(void *), structDesignated(void *), nested(void *, void *), arrayOfStructs(void *, void *), twoDimensions(void *, void *);
int readsInside(void *), wordInside(void *), literalArray(void *, void *), literalUnsized(void *, void *), literalStruct(void *, void *), literalPartial(void *);
int staticPartial(void), staticStruct(void), typedefRow(void *, void *), globalPartial(void), globalRow(int), castResult(void *);
void *throughCast(void *node) { return p4_g2h(((Node *)node)->next); }
int main(void)
{
    void *hint = 0;
    int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
#ifdef P4_GUEST_FIXED_BASE
    hint = (void *)(uintptr_t)P4_GUEST_FIXED_BASE;
    flags |= MAP_FIXED_NOREPLACE;
#endif
    uint8_t *block = mmap(hint, 0x100000, PROT_READ | PROT_WRITE, flags, -1, 0);
    if (block == MAP_FAILED) { perror("mmap"); return 1; }
#ifndef P4_GUEST_FIXED_BASE
    p4_guest_base = block;
#endif
    windowBase = (uintptr_t)gNodes & ~(uintptr_t)0xFFFFF;
    Node *n = (Node *)(block + 0x1000);
    int i;
    for (i = 1; i < 4; i++) {
        n[i].id = gNodes[i].id = i;
        n[i].next = i < 3 ? (uint32_t)(0x1000 + (i + 1) * sizeof(Node)) : 0;
    }
    for (i = 0; i < initCount; i++) inits[i]();
    void *a = &n[1], *b = &n[2], *c = &n[3];
    check("localFull", localFull(a, b), 12);
    check("localPartial", localPartial(a, b, c), 3231);
    check("localEmpty", localEmpty(), 0);
    check("designated", designated(a, b), 1020);
    check("designatedUnsized", designatedUnsized(a), 13);
    check("structFull", structFull(a, b), 127);
    check("structPartial", structPartial(a), 100);
    check("structDesignated", structDesignated(a), 10);
    check("nested", nested(a, b), 121200);
    check("arrayOfStructs", arrayOfStructs(a, b), 121200);
    check("twoDimensions", twoDimensions(a, b), 120000);
    check("readsInside", readsInside(a), 2300);
    check("wordInside", wordInside(a), 12);
    check("literalArray", literalArray(a, b), 120);
    check("literalUnsized", literalUnsized(a, b), 12);
    check("literalStruct", literalStruct(a, b), 123);
    check("literalPartial", literalPartial(a), 100);
    check("staticPartial", staticPartial(), 1200);
    check("staticStruct", staticStruct(), 100200);
    check("typedefRow", typedefRow(a, b), 120224);
    check("globalPartial", globalPartial(), 3100);
    check("globalRow", globalRow(1), 324);
    check("castResult", castResult(a), 2);
    return fails != 0;
}
"""

FIXED = "-DP4_GUEST_FIXED_BASE=0x98000000"
GUEST = ["-include", str(ROOT / "include" / "p4pc" / "guest.h")]
TARGETS = {"64-bit": ["--target=x86_64-linux-gnu"] + GUEST, "i386, fixed base": ["--target=i386-linux-gnu", "-m32", FIXED] + GUEST}
WARN = ["-Wno-everything"] + unit64.PTRINT_ERRORS


def run(command):
    return subprocess.run(command, capture_output=True, text=True)


def main():
    fails = 0
    with tempfile.TemporaryDirectory(prefix="gptr-init-") as work:
        work = Path(work)
        (work / "unit.c").write_text(UNIT)
        (work / "driver.c").write_text(DRIVER)
        for name, target in TARGETS.items():
            flags = target + ["-std=gnu99"]
            abi_unit = str(work / "unit.c")
            abi = {"throughCast": {"ret": "ptr", "rt": "void *", "va": None, "params": [{"cls": "ptr", "ct": "void *"}]}}
            _, _, text = gptr_rewrite.process(abi_unit, flags, str(work), str(work), clang="clang", abi=abi)
            rewritten = work / "unit.64.i"
            rewritten.write_text(text, encoding="latin-1")
            built = run(["clang", *gptr_rewrite.stage2_flags(flags), "-O1", "-fno-strict-aliasing", *WARN, "-x", "cpp-output", "-c", str(rewritten), "-o", str(work / "unit.o")])
            if not built.returncode:
                built = run(["clang", *flags, "-w", "-c", str(work / "driver.c"), "-o", str(work / "driver.o")])
            if not built.returncode:
                built = run(["clang", *target[:-2], str(work / "unit.o"), str(work / "driver.o"), "-o", str(work / "test")])
            if built.returncode:
                print(f"FAIL: {name}: the rewritten unit does not build\n{built.stderr[:3000]}")
                fails += 1
                continue
            ran = run([str(work / "test")])
            if ran.returncode:
                print(f"FAIL: {name} (exit {ran.returncode})\n{ran.stdout}{ran.stderr}")
                fails += 1
        # The compile step refuses what the rewriter leaves, on a target whose pointers have 32 bits too.
        (work / "left.c").write_text("typedef struct N N; unsigned first(N *a) { unsigned list[2] = {a}; return list[0]; }\n")
        for script in ("port64/unit64.py", "p3/p4rw_unit64.py"):
            source = (ROOT / "tools" / script).read_text()
            tail = source[source.index('"-Wno-everything"'):]
            if "PTRINT_ERRORS" not in tail.split("\n")[0]:
                print(f"FAIL: tools/{script}: the pointer/integer errors do not follow -Wno-everything, which takes them back")
                fails += 1
        if run(["clang", *TARGETS["i386, fixed base"], *WARN, "-fsyntax-only", str(work / "left.c")]).returncode == 0:
            print("FAIL: a host pointer in a guest word compiles without an error")
            fails += 1
    print("gptr_initializer_test: " + (f"FAILED ({fails})" if fails else "ok"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
