/* SPDX-License-Identifier: LicenseRef-reconstructed */
/* Translated from the retail ELF disassembly.
 * Integer-only hand translation: original EE chunk sizes, addresses, bin links,
 * split/coalescing/reuse order and calloc/realloc/trim branches. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "p4pc/gmem.h"
#include "ee_heap.h"
#include "p4pc/profile_trace.h"

extern uint32_t QueryIntrContext(void);
extern int32_t func_0050d3a0(void);
extern int32_t func_0050d3f0(void);
#define D_SEXT32(x) ((uint64_t)(int64_t)(int32_t)(uint32_t)(x))
static uint32_t heap_load32(uint32_t p) { uint32_t v; memcpy(&v, P4_G2H(p), 4); return v; }
static uint64_t heap_load64(uint32_t p) { uint64_t v; memcpy(&v, P4_G2H(p), 8); return v; }
static void heap_store32(uint32_t p, uint32_t v) { memcpy(P4_G2H(p), &v, 4); }
static void heap_store64(uint32_t p, uint64_t v) { memcpy(P4_G2H(p), &v, 8); }
static uint32_t heap_frame_load32(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void heap_frame_store32(void *p, uint32_t v) { memcpy(p, &v, 4); }
/* Realloc's predecessor merges copy toward a lower, overlapping address.
 * EE memcpy 0043f810 copies forward; memmove preserves those bytes without
 * invoking the host memcpy overlap UB. Fresh-block copies are disjoint. */
static uint64_t heap_copy(uint32_t d, uint32_t s, uint32_t n) { memmove(P4_G2H(d), P4_G2H(s), n); return d; }
static uint64_t heap_set(uint32_t d, uint32_t c, uint32_t n) { memset(P4_G2H(d), (unsigned char)c, n); return d; }

static uint64_t heap_0043c738(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_0043e170(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_0043e450(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_0043ed28(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_0043ef80(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_0043fa88(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_0043fae0(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_00441580(uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t heap_00441ef0(uint64_t, uint64_t, uint64_t, uint64_t);

/* Retail 0043c738..0043c7f0; every instruction and delay slot retained. */
static uint64_t heap_0043c738(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t4 = 0, t5 = 0, t6 = 0, t7 = 0, s0 = 0, ra = 0;
    unsigned char frame[128];
L_0043c738:
    ; /* native frame replaces EE sp adjustment */
L_0043c73c:
    memcpy(frame + 0, &s0, 8);
L_0043c740:
    memcpy(frame + 8, &ra, 8);
L_0043c744:
    a1 = D_SEXT32((uint32_t)a1 * (uint32_t)a2);
    v0 = heap_0043ef80(a0, a1, a2, a3);
    goto L_0043c74c;
L_0043c748:
    a1 = D_SEXT32((uint32_t)a1 * (uint32_t)a2);
L_0043c74c:
    s0 = v0;
L_0043c750:
    { int taken = ((int64_t)s0 == 0); v0 = UINT64_C(0); if (taken) goto L_0043c7c8; }
    goto L_0043c758;
L_0043c754:
    v0 = UINT64_C(0);
L_0043c758:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)-4)));
L_0043c75c:
    t6 = (uint64_t)(int64_t)-4;
L_0043c760:
    t7 = (t7 & t6);
L_0043c764:
    t5 = D_SEXT32((uint32_t)t7 + (uint32_t)(-4));
L_0043c768:
    a2 = t5;
L_0043c76c:
    t7 = (uint64_t)t5 < (uint64_t)(37);
L_0043c770:
    { int taken = ((int64_t)t7 == 0); t4 = (uint64_t)t5 < (uint64_t)(20); if (taken) goto L_0043c7d8; }
    goto L_0043c778;
L_0043c774:
    t4 = (uint64_t)t5 < (uint64_t)(20);
L_0043c778:
    { int taken = ((int64_t)t4 != 0); t6 = s0; if (taken) goto L_0043c7b4; }
    goto L_0043c780;
L_0043c77c:
    t6 = s0;
L_0043c780:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)0), (uint32_t)UINT64_C(0));
L_0043c784:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(8));
L_0043c788:
    t7 = (uint64_t)t5 < (uint64_t)(28);
L_0043c78c:
    { int taken = ((int64_t)t7 != 0); heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)UINT64_C(0)); if (taken) goto L_0043c7b4; }
    goto L_0043c794;
L_0043c790:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)UINT64_C(0));
L_0043c794:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)8), (uint32_t)UINT64_C(0));
L_0043c798:
    t7 = (uint64_t)t5 < (uint64_t)(36);
L_0043c79c:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)12), (uint32_t)UINT64_C(0));
L_0043c7a0:
    { int taken = ((int64_t)t7 != 0); t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(16)); if (taken) goto L_0043c7b4; }
    goto L_0043c7a8;
L_0043c7a4:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(16));
L_0043c7a8:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)16), (uint32_t)UINT64_C(0));
L_0043c7ac:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(24));
L_0043c7b0:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)20), (uint32_t)UINT64_C(0));
L_0043c7b4:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)0), (uint32_t)UINT64_C(0));
L_0043c7b8:
    t6 = D_SEXT32((uint32_t)t6 + (uint32_t)(4));
L_0043c7bc:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)UINT64_C(0));
L_0043c7c0:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)0), (uint32_t)UINT64_C(0));
L_0043c7c4:
    v0 = s0;
L_0043c7c8:
    memcpy(&s0, frame + 0, 8);
L_0043c7cc:
    memcpy(&ra, frame + 8, 8);
L_0043c7d0:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_0043c7d4:
    ; /* native frame replaces EE sp adjustment */
L_0043c7d8:
    a0 = s0;
L_0043c7dc:
    a1 = UINT64_C(0);
    v0 = heap_set((uint32_t)a0, (uint32_t)a1, (uint32_t)a2);
    goto L_0043c7e4;
L_0043c7e0:
    a1 = UINT64_C(0);
L_0043c7e4:
    v0 = s0; goto L_0043c7c8;
L_0043c7e8:
    v0 = s0;
L_0043c7ec:
    ;
}

/* Retail 0043e170..0043e450; every instruction and delay slot retained. */
static uint64_t heap_0043e170(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t0 = 0, t1 = 0, t2 = 0, t3 = 0, t4 = 0, t5 = 0, t6 = 0, t7 = 0, s0 = 0, s1 = 0, ra = 0;
    unsigned char frame[128];
L_0043e170:
    ; /* native frame replaces EE sp adjustment */
L_0043e174:
    memcpy(frame + 0, &s0, 8);
L_0043e178:
    memcpy(frame + 8, &s1, 8);
L_0043e17c:
    memcpy(frame + 16, &ra, 8);
L_0043e180:
    s0 = a1;
L_0043e184:
    { int taken = ((int64_t)a1 == 0); s1 = a0; if (taken) goto L_0043e438; }
    goto L_0043e18c;
L_0043e188:
    s1 = a0;
L_0043e18c:
    ;
    v0 = heap_0043fa88(a0, a1, a2, a3);
    goto L_0043e194;
L_0043e190:
    ;
L_0043e194:
    a3 = D_SEXT32((uint32_t)s0 + (uint32_t)(-8));
L_0043e198:
    t6 = (uint64_t)(int64_t)-2;
L_0043e19c:
    t3 = D_SEXT32(heap_load32((uint32_t)(a3 + (uint64_t)(int64_t)4)));
L_0043e1a0:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e1a4:
    a2 = D_SEXT32((uint32_t)t7 + (uint32_t)(128));
L_0043e1a8:
    t1 = (t3 & t6);
L_0043e1ac:
    t5 = D_SEXT32(heap_load32((uint32_t)(a2 + (uint64_t)(int64_t)8)));
L_0043e1b0:
    t4 = D_SEXT32((uint32_t)a3 + (uint32_t)(t1));
L_0043e1b4:
    t7 = (uint64_t)(int64_t)-4;
L_0043e1b8:
    t6 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)4)));
L_0043e1bc:
    { int taken = (t4 != t5); t0 = (t6 & t7); if (taken) goto L_0043e238; }
    goto L_0043e1c4;
L_0043e1c0:
    t0 = (t6 & t7);
L_0043e1c4:
    t7 = (t3 & 1);
L_0043e1c8:
    { int taken = ((int64_t)t7 != 0); t1 = D_SEXT32((uint32_t)t1 + (uint32_t)(t0)); if (taken) goto L_0043e1ec; }
    goto L_0043e1d0;
L_0043e1cc:
    t1 = D_SEXT32((uint32_t)t1 + (uint32_t)(t0));
L_0043e1d0:
    a1 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)-8)));
L_0043e1d4:
    a3 = D_SEXT32((uint32_t)a3 - (uint32_t)(a1));
L_0043e1d8:
    t1 = D_SEXT32((uint32_t)t1 + (uint32_t)(a1));
L_0043e1dc:
    t2 = D_SEXT32(heap_load32((uint32_t)(a3 + (uint64_t)(int64_t)12)));
L_0043e1e0:
    t3 = D_SEXT32(heap_load32((uint32_t)(a3 + (uint64_t)(int64_t)8)));
L_0043e1e4:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)8), (uint32_t)t3);
L_0043e1e8:
    heap_store32((uint32_t)(t3 + (uint64_t)(int64_t)12), (uint32_t)t2);
L_0043e1ec:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e1f0:
    heap_store32((uint32_t)(a2 + (uint64_t)(int64_t)8), (uint32_t)a3);
L_0043e1f4:
    t6 = (uint64_t)t1 << 32;
L_0043e1f8:
    t4 = heap_load64((uint32_t)(t7 + (uint64_t)(int64_t)1160));
L_0043e1fc:
    t5 = (t1 | 1);
L_0043e200:
    t6 = (uint64_t)t6 >> 32;
L_0043e204:
    t6 = (uint64_t)t6 < (uint64_t)(t4);
L_0043e208:
    { int taken = ((int64_t)t6 != 0); heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)4), (uint32_t)t5); if (taken) goto L_0043e220; }
    goto L_0043e210;
L_0043e20c:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)4), (uint32_t)t5);
L_0043e210:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e214:
    a0 = s1;
L_0043e218:
    a1 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)1168)));
    v0 = heap_0043e450(a0, a1, a2, a3);
    goto L_0043e220;
L_0043e21c:
    a1 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)1168)));
L_0043e220:
    a0 = s1;
L_0043e224:
    memcpy(&s0, frame + 0, 8);
L_0043e228:
    memcpy(&s1, frame + 8, 8);
L_0043e22c:
    memcpy(&ra, frame + 16, 8);
L_0043e230:
    ; /* native frame replaces EE sp adjustment */
    return heap_0043fae0(a0, a1, a2, a3);
L_0043e234:
    ; /* native frame replaces EE sp adjustment */
L_0043e238:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)4), (uint32_t)t0);
L_0043e23c:
    t7 = (t3 & 1);
L_0043e240:
    { int taken = ((int64_t)t7 != 0); t5 = UINT64_C(0); if (taken) goto L_0043e264; }
    goto L_0043e248;
L_0043e244:
    t5 = UINT64_C(0);
L_0043e248:
    a1 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)-8)));
L_0043e24c:
    t7 = D_SEXT32((uint32_t)a2 + (uint32_t)(8));
L_0043e250:
    a3 = D_SEXT32((uint32_t)a3 - (uint32_t)(a1));
L_0043e254:
    t6 = D_SEXT32(heap_load32((uint32_t)(a3 + (uint64_t)(int64_t)8)));
L_0043e258:
    { int taken = (t6 != t7); t1 = D_SEXT32((uint32_t)t1 + (uint32_t)(a1)); if (taken) goto L_0043e428; }
    goto L_0043e260;
L_0043e25c:
    t1 = D_SEXT32((uint32_t)t1 + (uint32_t)(a1));
L_0043e260:
    t5 = (uint64_t)(int64_t)1;
L_0043e264:
    t6 = D_SEXT32((uint32_t)t4 + (uint32_t)(t0));
L_0043e268:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4)));
L_0043e26c:
    t7 = (t7 & 1);
L_0043e270:
    { int taken = ((int64_t)t7 != 0); t7 = (t1 | 1); if (taken) goto L_0043e2ac; }
    goto L_0043e278;
L_0043e274:
    t7 = (t1 | 1);
L_0043e278:
    { int taken = ((int64_t)t5 != 0); t1 = D_SEXT32((uint32_t)t1 + (uint32_t)(t0)); if (taken) goto L_0043e420; }
    goto L_0043e280;
L_0043e27c:
    t1 = D_SEXT32((uint32_t)t1 + (uint32_t)(t0));
L_0043e280:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e284:
    t6 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)8)));
L_0043e288:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(136));
L_0043e28c:
    if (t6 != t7) { t2 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)12))); goto L_0043e414; }
    goto L_0043e294;
L_0043e290:
    t2 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)12)));
L_0043e294:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043e298:
    t5 = (uint64_t)(int64_t)1;
L_0043e29c:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)8), (uint32_t)a3);
L_0043e2a0:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)12), (uint32_t)t6);
L_0043e2a4:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)t6);
L_0043e2a8:
    t7 = (t1 | 1);
L_0043e2ac:
    t6 = D_SEXT32((uint32_t)a3 + (uint32_t)(t1));
L_0043e2b0:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043e2b4:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)0), (uint32_t)t1); if (taken) goto L_0043e220; }
    goto L_0043e2bc;
L_0043e2b8:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)0), (uint32_t)t1);
L_0043e2bc:
    t7 = (uint64_t)t1 < (uint64_t)(512);
L_0043e2c0:
    { int taken = ((int64_t)t7 == 0); t4 = D_SEXT32((uint32_t)t1 >> 3); if (taken) goto L_0043e310; }
    goto L_0043e2c8;
L_0043e2c4:
    t4 = D_SEXT32((uint32_t)t1 >> 3);
L_0043e2c8:
    t5 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e2cc:
    t5 = D_SEXT32((uint32_t)t5 + (uint32_t)(128));
L_0043e2d0:
    t7 = D_SEXT32((uint32_t)t4 << 3);
L_0043e2d4:
    t2 = D_SEXT32((uint32_t)t7 + (uint32_t)(t5));
L_0043e2d8:
    t6 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)4)));
L_0043e2dc:
    t4 = D_SEXT32((uint32_t)t4 >> 2);
L_0043e2e0:
    t3 = D_SEXT32(heap_load32((uint32_t)(t2 + (uint64_t)(int64_t)8)));
L_0043e2e4:
    t7 = (uint64_t)(int64_t)1;
L_0043e2e8:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)12), (uint32_t)t2);
L_0043e2ec:
    t7 = (uint64_t)t7 << (t4 & 63);
L_0043e2f0:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)t3);
L_0043e2f4:
    t7 = (uint64_t)t7 << 32;
L_0043e2f8:
    heap_store32((uint32_t)(t3 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043e2fc:
    t7 = (int64_t)t7 >> 32;
L_0043e300:
    t6 = (t6 | t7);
L_0043e304:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_0043e308:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)8), (uint32_t)a3); goto L_0043e220;
L_0043e30c:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)8), (uint32_t)a3);
L_0043e310:
    t6 = D_SEXT32((uint32_t)t1 >> 9);
L_0043e314:
    { int taken = ((int64_t)t6 == 0); t7 = (uint64_t)t6 < (uint64_t)(5); if (taken) goto L_0043e328; }
    goto L_0043e31c;
L_0043e318:
    t7 = (uint64_t)t6 < (uint64_t)(5);
L_0043e31c:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t1 >> 6); if (taken) goto L_0043e3bc; }
    goto L_0043e324;
L_0043e320:
    t7 = D_SEXT32((uint32_t)t1 >> 6);
L_0043e324:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(56));
L_0043e328:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e32c:
    t6 = D_SEXT32((uint32_t)t4 << 3);
L_0043e330:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(128));
L_0043e334:
    t2 = D_SEXT32((uint32_t)t6 + (uint32_t)(t0));
L_0043e338:
    t3 = D_SEXT32(heap_load32((uint32_t)(t2 + (uint64_t)(int64_t)8)));
L_0043e33c:
    if (t3 != t2) { t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4))); goto L_0043e380; }
    goto L_0043e344;
L_0043e340:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_0043e344:
    t6 = D_SEXT32((uint32_t)t4 + (uint32_t)(3));
L_0043e348:
    t7 = (int64_t)t4 < (int64_t)(0);
L_0043e34c:
    if (t7 != 0) t4 = t6;
L_0043e350:
    t5 = D_SEXT32((int32_t)t4 >> 2);
L_0043e354:
    t6 = D_SEXT32(heap_load32((uint32_t)(t0 + (uint64_t)(int64_t)4)));
L_0043e358:
    t7 = (uint64_t)(int64_t)1;
L_0043e35c:
    t7 = (uint64_t)t7 << (t5 & 63);
L_0043e360:
    t7 = (uint64_t)t7 << 32;
L_0043e364:
    t7 = (int64_t)t7 >> 32;
L_0043e368:
    t6 = (t6 | t7);
L_0043e36c:
    heap_store32((uint32_t)(t0 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_0043e370:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)12), (uint32_t)t2);
L_0043e374:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)t3);
L_0043e378:
    heap_store32((uint32_t)(t3 + (uint64_t)(int64_t)12), (uint32_t)a3); goto L_0043e308;
L_0043e37c:
    heap_store32((uint32_t)(t3 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043e380:
    t6 = (uint64_t)(int64_t)-4;
L_0043e384:
    t7 = (t7 & t6);
L_0043e388:
    t7 = (uint64_t)t1 < (uint64_t)(t7);
L_0043e38c:
    if ((int64_t)t7 == 0) { t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12))); goto L_0043e370; }
    goto L_0043e394;
L_0043e390:
    t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12)));
L_0043e394:
    t3 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)8)));
L_0043e398:
    if (t3 == t2) { t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12))); goto L_0043e370; }
    goto L_0043e3a0;
L_0043e39c:
    t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12)));
L_0043e3a0:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_0043e3a4:
    t7 = (t7 & t6);
L_0043e3a8:
    t7 = (uint64_t)t1 < (uint64_t)(t7);
L_0043e3ac:
    if ((int64_t)t7 != 0) { t3 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)8))); goto L_0043e398; }
    goto L_0043e3b4;
L_0043e3b0:
    t3 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)8)));
L_0043e3b4:
    t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12))); goto L_0043e370;
L_0043e3b8:
    t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12)));
L_0043e3bc:
    t7 = (uint64_t)t6 < (uint64_t)(21);
L_0043e3c0:
    { int taken = ((int64_t)t7 != 0); t4 = D_SEXT32((uint32_t)t6 + (uint32_t)(91)); if (taken) goto L_0043e328; }
    goto L_0043e3c8;
L_0043e3c4:
    t4 = D_SEXT32((uint32_t)t6 + (uint32_t)(91));
L_0043e3c8:
    t7 = (uint64_t)t6 < (uint64_t)(85);
L_0043e3cc:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t1 >> 12); if (taken) goto L_0043e3dc; }
    goto L_0043e3d4;
L_0043e3d0:
    t7 = D_SEXT32((uint32_t)t1 >> 12);
L_0043e3d4:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(110)); goto L_0043e328;
L_0043e3d8:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(110));
L_0043e3dc:
    t7 = (uint64_t)t6 < (uint64_t)(341);
L_0043e3e0:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t1 >> 15); if (taken) goto L_0043e3f0; }
    goto L_0043e3e8;
L_0043e3e4:
    t7 = D_SEXT32((uint32_t)t1 >> 15);
L_0043e3e8:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(119)); goto L_0043e328;
L_0043e3ec:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(119));
L_0043e3f0:
    t7 = (uint64_t)t6 < (uint64_t)(1365);
L_0043e3f4:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t1 >> 18); if (taken) goto L_0043e404; }
    goto L_0043e3fc;
L_0043e3f8:
    t7 = D_SEXT32((uint32_t)t1 >> 18);
L_0043e3fc:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(124)); goto L_0043e328;
L_0043e400:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(124));
L_0043e404:
    t4 = (uint64_t)(int64_t)126; goto L_0043e328;
L_0043e408:
    t4 = (uint64_t)(int64_t)126;
L_0043e40c:
    ;
L_0043e410:
    t2 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)12)));
L_0043e414:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)8), (uint32_t)t6);
L_0043e418:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)12), (uint32_t)t2); goto L_0043e2a8;
L_0043e41c:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)12), (uint32_t)t2);
L_0043e420:
    t6 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)8))); goto L_0043e410;
L_0043e424:
    t6 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)8)));
L_0043e428:
    t2 = D_SEXT32(heap_load32((uint32_t)(a3 + (uint64_t)(int64_t)12)));
L_0043e42c:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)8), (uint32_t)t6);
L_0043e430:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)12), (uint32_t)t2); goto L_0043e264;
L_0043e434:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)12), (uint32_t)t2);
L_0043e438:
    memcpy(&s0, frame + 0, 8);
L_0043e43c:
    memcpy(&s1, frame + 8, 8);
L_0043e440:
    memcpy(&ra, frame + 16, 8);
L_0043e444:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_0043e448:
    ; /* native frame replaces EE sp adjustment */
L_0043e44c:
    ;
}

/* Retail 0043e450..0043e5b0; every instruction and delay slot retained. */
static uint64_t heap_0043e450(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t4 = 0, t5 = 0, t6 = 0, t7 = 0, s0 = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0, ra = 0;
    unsigned char frame[128];
L_0043e450:
    ; /* native frame replaces EE sp adjustment */
L_0043e454:
    memcpy(frame + 0, &s0, 8);
L_0043e458:
    memcpy(frame + 16, &s2, 8);
L_0043e45c:
    memcpy(frame + 8, &s1, 8);
L_0043e460:
    s0 = a1;
L_0043e464:
    memcpy(frame + 24, &s3, 8);
L_0043e468:
    s2 = a0;
L_0043e46c:
    memcpy(frame + 32, &s4, 8);
L_0043e470:
    s0 = (uint64_t)s0 << 32;
L_0043e474:
    memcpy(frame + 40, &ra, 8);
L_0043e478:
    s0 = (uint64_t)s0 >> 32;
    v0 = heap_0043fa88(a0, a1, a2, a3);
    goto L_0043e480;
L_0043e47c:
    s0 = (uint64_t)s0 >> 32;
L_0043e480:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e484:
    t6 = (uint64_t)(int64_t)-4;
L_0043e488:
    s3 = D_SEXT32((uint32_t)t7 + (uint32_t)(128));
L_0043e48c:
    a0 = s2;
L_0043e490:
    t5 = D_SEXT32(heap_load32((uint32_t)(s3 + (uint64_t)(int64_t)8)));
L_0043e494:
    t7 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)4)));
L_0043e498:
    t7 = (t7 & t6);
L_0043e49c:
    s1 = (uint64_t)t7 << 32;
L_0043e4a0:
    s1 = (uint64_t)s1 >> 32;
L_0043e4a4:
    s0 = s1 - (uint64_t)(s0);
L_0043e4a8:
    s0 = s0 + (uint64_t)(4079);
L_0043e4ac:
    s0 = (uint64_t)s0 >> 12;
L_0043e4b0:
    s0 = s0 + (uint64_t)(-1);
L_0043e4b4:
    s0 = (uint64_t)s0 << 12;
L_0043e4b8:
    t7 = (int64_t)s0 < (int64_t)(4096);
L_0043e4bc:
    { int taken = ((int64_t)t7 != 0); a1 = UINT64_C(0); if (taken) goto L_0043e55c; }
    goto L_0043e4c4;
L_0043e4c0:
    a1 = UINT64_C(0);
L_0043e4c4:
    ;
    v0 = heap_00441ef0(a0, a1, a2, a3);
    goto L_0043e4cc;
L_0043e4c8:
    ;
L_0043e4cc:
    t7 = D_SEXT32(heap_load32((uint32_t)(s3 + (uint64_t)(int64_t)8)));
L_0043e4d0:
    t6 = (uint64_t)s1 << 32;
L_0043e4d4:
    t6 = (int64_t)t6 >> 32;
L_0043e4d8:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(t6));
L_0043e4dc:
    { int taken = (v0 != t7); a0 = s2; if (taken) goto L_0043e55c; }
    goto L_0043e4e4;
L_0043e4e0:
    a0 = s2;
L_0043e4e4:
    s4 = (uint64_t)s0 << 32;
L_0043e4e8:
    a0 = s2;
L_0043e4ec:
    s4 = (int64_t)s4 >> 32;
L_0043e4f0:
    a1 = D_SEXT32(UINT32_C(0) - (uint32_t)s4);
    v0 = heap_00441ef0(a0, a1, a2, a3);
    goto L_0043e4f8;
L_0043e4f4:
    a1 = D_SEXT32(UINT32_C(0) - (uint32_t)s4);
L_0043e4f8:
    t7 = s1 - (uint64_t)(s0);
L_0043e4fc:
    t5 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e500:
    t7 = (t7 | 1);
L_0043e504:
    a0 = s2;
L_0043e508:
    t7 = (uint64_t)t7 << 32;
L_0043e50c:
    a1 = UINT64_C(0);
L_0043e510:
    t6 = (uint64_t)(int64_t)-1;
L_0043e514:
    { int taken = (v0 != t6); t7 = (int64_t)t7 >> 32; if (taken) goto L_0043e588; }
    goto L_0043e51c;
L_0043e518:
    t7 = (int64_t)t7 >> 32;
L_0043e51c:
    ;
    v0 = heap_00441ef0(a0, a1, a2, a3);
    goto L_0043e524;
L_0043e520:
    ;
L_0043e524:
    t5 = D_SEXT32(heap_load32((uint32_t)(s3 + (uint64_t)(int64_t)8)));
L_0043e528:
    a0 = s2;
L_0043e52c:
    s1 = D_SEXT32((uint32_t)v0 - (uint32_t)(t5));
L_0043e530:
    t7 = (s1 | 1);
L_0043e534:
    t6 = (int64_t)s1 < (int64_t)(16);
L_0043e538:
    t4 = (uint64_t)t7 << 32;
L_0043e53c:
    { int taken = ((int64_t)t6 != 0); t4 = (int64_t)t4 >> 32; if (taken) goto L_0043e55c; }
    goto L_0043e544;
L_0043e540:
    t4 = (int64_t)t4 >> 32;
L_0043e544:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e548:
    t6 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)1176)));
L_0043e54c:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043e550:
    t6 = D_SEXT32((uint32_t)v0 - (uint32_t)(t6));
L_0043e554:
    heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)1200), (uint32_t)t6);
L_0043e558:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t4);
L_0043e55c:
    ;
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_0043e564;
L_0043e560:
    ;
L_0043e564:
    v0 = UINT64_C(0);
L_0043e568:
    memcpy(&s0, frame + 0, 8);
L_0043e56c:
    memcpy(&s1, frame + 8, 8);
L_0043e570:
    memcpy(&s2, frame + 16, 8);
L_0043e574:
    memcpy(&s3, frame + 24, 8);
L_0043e578:
    memcpy(&s4, frame + 32, 8);
L_0043e57c:
    memcpy(&ra, frame + 40, 8);
L_0043e580:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_0043e584:
    ; /* native frame replaces EE sp adjustment */
L_0043e588:
    t6 = D_SEXT32(heap_load32((uint32_t)(s3 + (uint64_t)(int64_t)8)));
L_0043e58c:
    a0 = s2;
L_0043e590:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043e594:
    t7 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)1200)));
L_0043e598:
    t7 = D_SEXT32((uint32_t)t7 - (uint32_t)(s4));
L_0043e59c:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)1200), (uint32_t)t7);
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_0043e5a4;
L_0043e5a0:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)1200), (uint32_t)t7);
L_0043e5a4:
    v0 = (uint64_t)(int64_t)1; goto L_0043e568;
L_0043e5a8:
    v0 = (uint64_t)(int64_t)1;
L_0043e5ac:
    ;
}

/* Retail 0043ed28..0043ef80; every instruction and delay slot retained. */
static uint64_t heap_0043ed28(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t1 = 0, t2 = 0, t3 = 0, t4 = 0, t5 = 0, t6 = 0, t7 = 0, s0 = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0, s7 = 0, ra = 0;
    unsigned char frame[128];
L_0043ed28:
    ; /* native frame replaces EE sp adjustment */
L_0043ed2c:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ed30:
    memcpy(frame + 48, &s6, 8);
L_0043ed34:
    a1 = (uint64_t)a1 << 32;
L_0043ed38:
    memcpy(frame + 24, &s3, 8);
L_0043ed3c:
    a1 = (uint64_t)a1 >> 32;
L_0043ed40:
    memcpy(frame + 8, &s1, 8);
L_0043ed44:
    s6 = D_SEXT32((uint32_t)t7 + (uint32_t)(128));
L_0043ed48:
    memcpy(frame + 16, &s2, 8);
L_0043ed4c:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ed50:
    memcpy(frame + 32, &s4, 8);
L_0043ed54:
    memcpy(frame + 40, &s5, 8);
L_0043ed58:
    memcpy(frame + 56, &s7, 8);
L_0043ed5c:
    s4 = (uint64_t)(int64_t)-1;
L_0043ed60:
    memcpy(frame + 0, &s0, 8);
L_0043ed64:
    memcpy(frame + 64, &ra, 8);
L_0043ed68:
    s7 = a0;
L_0043ed6c:
    s3 = D_SEXT32(heap_load32((uint32_t)(s6 + (uint64_t)(int64_t)8)));
L_0043ed70:
    t6 = heap_load64((uint32_t)(t7 + (uint64_t)(int64_t)1168));
L_0043ed74:
    t5 = D_SEXT32(heap_load32((uint32_t)(s3 + (uint64_t)(int64_t)4)));
L_0043ed78:
    t7 = (uint64_t)(int64_t)-4;
L_0043ed7c:
    a1 = a1 + (uint64_t)(t6);
L_0043ed80:
    s5 = (t5 & t7);
L_0043ed84:
    a1 = a1 + (uint64_t)(16);
L_0043ed88:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ed8c:
    s2 = (uint64_t)a1 << 32;
L_0043ed90:
    t6 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)1176)));
L_0043ed94:
    s2 = (int64_t)s2 >> 32;
L_0043ed98:
    { int taken = (t6 == s4); s1 = D_SEXT32((uint32_t)s3 + (uint32_t)(s5)); if (taken) goto L_0043edbc; }
    goto L_0043eda0;
L_0043ed9c:
    s1 = D_SEXT32((uint32_t)s3 + (uint32_t)(s5));
L_0043eda0:
    t7 = (uint64_t)s2 << 32;
L_0043eda4:
    t6 = (uint64_t)(int64_t)-4096;
L_0043eda8:
    t7 = (uint64_t)t7 >> 32;
L_0043edac:
    t7 = t7 + (uint64_t)(4095);
L_0043edb0:
    t7 = (t7 & t6);
L_0043edb4:
    s2 = (uint64_t)t7 << 32;
L_0043edb8:
    s2 = (int64_t)s2 >> 32;
L_0043edbc:
    a1 = s2;
    v0 = heap_00441ef0(a0, a1, a2, a3);
    goto L_0043edc4;
L_0043edc0:
    a1 = s2;
L_0043edc4:
    { int taken = (v0 == s4); s0 = v0; if (taken) goto L_0043ee40; }
    goto L_0043edcc;
L_0043edc8:
    s0 = v0;
L_0043edcc:
    t7 = (uint64_t)v0 < (uint64_t)(s1);
L_0043edd0:
    { int taken = ((int64_t)t7 == 0); t6 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043ede4; }
    goto L_0043edd8;
L_0043edd4:
    t6 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043edd8:
    if (s3 != s6) { memcpy(&s0, frame + 0, 8); goto L_0043ee44; }
    goto L_0043ede0;
L_0043eddc:
    memcpy(&s0, frame + 0, 8);
L_0043ede0:
    t6 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ede4:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)1200)));
L_0043ede8:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(s2));
L_0043edec:
    { int taken = (s0 != s1); heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)1200), (uint32_t)t7); if (taken) goto L_0043ee6c; }
    goto L_0043edf4;
L_0043edf0:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)1200), (uint32_t)t7);
L_0043edf4:
    t7 = (s0 & 4095);
L_0043edf8:
    { int taken = ((int64_t)t7 != 0); t5 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043ee70; }
    goto L_0043ee00;
L_0043edfc:
    t5 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ee00:
    v0 = D_SEXT32((uint32_t)s2 + (uint32_t)(s5));
L_0043ee04:
    t6 = D_SEXT32(heap_load32((uint32_t)(s6 + (uint64_t)(int64_t)8)));
L_0043ee08:
    t7 = (v0 | 1);
L_0043ee0c:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043ee10:
    t2 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ee14:
    t1 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ee18:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ee1c:
    t4 = heap_load64((uint32_t)(t2 + (uint64_t)(int64_t)1184));
L_0043ee20:
    t6 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)1200)));
L_0043ee24:
    t5 = heap_load64((uint32_t)(t1 + (uint64_t)(int64_t)1192));
L_0043ee28:
    t7 = (uint64_t)t4 < (uint64_t)(t6);
L_0043ee2c:
    t3 = (uint64_t)t5 < (uint64_t)(t6);
L_0043ee30:
    if (t7 != 0) t4 = t6;
L_0043ee34:
    if (t3 != 0) t5 = t6;
L_0043ee38:
    heap_store64((uint32_t)(t2 + (uint64_t)(int64_t)1184), (uint64_t)t4);
L_0043ee3c:
    heap_store64((uint32_t)(t1 + (uint64_t)(int64_t)1192), (uint64_t)t5);
L_0043ee40:
    memcpy(&s0, frame + 0, 8);
L_0043ee44:
    memcpy(&s1, frame + 8, 8);
L_0043ee48:
    memcpy(&s2, frame + 16, 8);
L_0043ee4c:
    memcpy(&s3, frame + 24, 8);
L_0043ee50:
    memcpy(&s4, frame + 32, 8);
L_0043ee54:
    memcpy(&s5, frame + 40, 8);
L_0043ee58:
    memcpy(&s6, frame + 48, 8);
L_0043ee5c:
    memcpy(&s7, frame + 56, 8);
L_0043ee60:
    memcpy(&ra, frame + 64, 8);
L_0043ee64:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_0043ee68:
    ; /* native frame replaces EE sp adjustment */
L_0043ee6c:
    t5 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ee70:
    t7 = (uint64_t)(int64_t)-1;
L_0043ee74:
    t6 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)1176)));
L_0043ee78:
    if (t6 != t7) { t5 = D_SEXT32(UINT32_C(0x00782EC0)); goto L_0043ef68; }
    goto L_0043ee80;
L_0043ee7c:
    t5 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ee80:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)1176), (uint32_t)s0);
L_0043ee84:
    t7 = D_SEXT32((uint32_t)s0 + (uint32_t)(8));
L_0043ee88:
    a1 = (t7 & 15);
L_0043ee8c:
    { int taken = ((int64_t)a1 == 0); t7 = (uint64_t)(int64_t)16; if (taken) goto L_0043ef60; }
    goto L_0043ee94;
L_0043ee90:
    t7 = (uint64_t)(int64_t)16;
L_0043ee94:
    s1 = D_SEXT32((uint32_t)t7 - (uint32_t)(a1));
L_0043ee98:
    s0 = D_SEXT32((uint32_t)s0 + (uint32_t)(s1));
L_0043ee9c:
    t7 = D_SEXT32((uint32_t)s0 + (uint32_t)(s2));
L_0043eea0:
    t6 = (uint64_t)(int64_t)4096;
L_0043eea4:
    t7 = (t7 & 4095);
L_0043eea8:
    a0 = s7;
L_0043eeac:
    t6 = t6 - (uint64_t)(t7);
L_0043eeb0:
    t6 = (uint64_t)t6 << 32;
L_0043eeb4:
    t6 = (int64_t)t6 >> 32;
L_0043eeb8:
    s1 = D_SEXT32((uint32_t)s1 + (uint32_t)(t6));
L_0043eebc:
    a1 = s1;
    v0 = heap_00441ef0(a0, a1, a2, a3);
    goto L_0043eec4;
L_0043eec0:
    a1 = s1;
L_0043eec4:
    t7 = (uint64_t)(int64_t)-1;
L_0043eec8:
    { int taken = (v0 != t7); t5 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043eed8; }
    goto L_0043eed0;
L_0043eecc:
    t5 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043eed0:
    s1 = UINT64_C(0);
L_0043eed4:
    v0 = s0;
L_0043eed8:
    t7 = D_SEXT32((uint32_t)v0 - (uint32_t)(s0));
L_0043eedc:
    t6 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)1200)));
L_0043eee0:
    v0 = D_SEXT32((uint32_t)t7 + (uint32_t)(s1));
L_0043eee4:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043eee8:
    t4 = (v0 | 1);
L_0043eeec:
    t6 = D_SEXT32((uint32_t)t6 + (uint32_t)(s1));
L_0043eef0:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(128));
L_0043eef4:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)1200), (uint32_t)t6);
L_0043eef8:
    heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)8), (uint32_t)s0);
L_0043eefc:
    { int taken = (s3 == t7); heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t4); if (taken) goto L_0043ee10; }
    goto L_0043ef04;
L_0043ef00:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t4);
L_0043ef04:
    t7 = (uint64_t)s5 < (uint64_t)(16);
L_0043ef08:
    { int taken = ((int64_t)t7 == 0); t7 = (uint64_t)(int64_t)1; if (taken) goto L_0043ef18; }
    goto L_0043ef10;
L_0043ef0c:
    t7 = (uint64_t)(int64_t)1;
L_0043ef10:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t7); goto L_0043ee40;
L_0043ef14:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043ef18:
    t6 = D_SEXT32(heap_load32((uint32_t)(s3 + (uint64_t)(int64_t)4)));
L_0043ef1c:
    t5 = D_SEXT32((uint32_t)s5 + (uint32_t)(-12));
L_0043ef20:
    t7 = (uint64_t)(int64_t)-16;
L_0043ef24:
    t4 = (uint64_t)(int64_t)5;
L_0043ef28:
    s5 = (t5 & t7);
L_0043ef2c:
    t6 = (t6 & 1);
L_0043ef30:
    t6 = (t6 | s5);
L_0043ef34:
    t7 = D_SEXT32((uint32_t)s3 + (uint32_t)(s5));
L_0043ef38:
    heap_store32((uint32_t)(s3 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_0043ef3c:
    t5 = (uint64_t)s5 < (uint64_t)(16);
L_0043ef40:
    heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)8), (uint32_t)t4);
L_0043ef44:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)4), (uint32_t)t4); if (taken) goto L_0043ee10; }
    goto L_0043ef4c;
L_0043ef48:
    heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)4), (uint32_t)t4);
L_0043ef4c:
    a1 = D_SEXT32((uint32_t)s3 + (uint32_t)(8));
L_0043ef50:
    a0 = s7;
    v0 = heap_0043e170(a0, a1, a2, a3);
    goto L_0043ef58;
L_0043ef54:
    a0 = s7;
L_0043ef58:
    t2 = D_SEXT32(UINT32_C(0x00782EC0)); goto L_0043ee14;
L_0043ef5c:
    t2 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043ef60:
    s1 = UINT64_C(0); goto L_0043ee9c;
L_0043ef64:
    s1 = UINT64_C(0);
L_0043ef68:
    t6 = D_SEXT32((uint32_t)s0 - (uint32_t)(s1));
L_0043ef6c:
    t7 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)1200)));
L_0043ef70:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(t6));
L_0043ef74:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)1200), (uint32_t)t7); goto L_0043ee84;
L_0043ef78:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)1200), (uint32_t)t7);
L_0043ef7c:
    ;
}

/* Retail 0043ef80..0043f668; every instruction and delay slot retained. */
static uint64_t heap_0043ef80(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, v1 = 0, t0 = 0, t1 = 0, t2 = 0, t3 = 0, t4 = 0, t5 = 0, t6 = 0, t7 = 0, s0 = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0, ra = 0;
    unsigned char frame[128];
L_0043ef80:
    ; /* native frame replaces EE sp adjustment */
L_0043ef84:
    a1 = D_SEXT32((uint32_t)a1 + (uint32_t)(19));
L_0043ef88:
    memcpy(frame + 16, &s2, 8);
L_0043ef8c:
    t7 = (uint64_t)a1 < (uint64_t)(31);
L_0043ef90:
    memcpy(frame + 0, &s0, 8);
L_0043ef94:
    memcpy(frame + 8, &s1, 8);
L_0043ef98:
    memcpy(frame + 24, &s3, 8);
L_0043ef9c:
    memcpy(frame + 32, &s4, 8);
L_0043efa0:
    memcpy(frame + 40, &ra, 8);
L_0043efa4:
    { int taken = ((int64_t)t7 != 0); s2 = a0; if (taken) goto L_0043f660; }
    goto L_0043efac;
L_0043efa8:
    s2 = a0;
L_0043efac:
    t7 = (uint64_t)(int64_t)-16;
L_0043efb0:
    s1 = (a1 & t7);
L_0043efb4:
    a0 = s2;
    v0 = heap_0043fa88(a0, a1, a2, a3);
    goto L_0043efbc;
L_0043efb8:
    a0 = s2;
L_0043efbc:
    t7 = (uint64_t)s1 < (uint64_t)(504);
L_0043efc0:
    { int taken = ((int64_t)t7 == 0); s4 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043f560; }
    goto L_0043efc8;
L_0043efc4:
    s4 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043efc8:
    t7 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043efcc:
    t4 = D_SEXT32((uint32_t)s1 + (uint32_t)(t7));
L_0043efd0:
    s0 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)12)));
L_0043efd4:
    { int taken = (s0 == t4); t0 = D_SEXT32((uint32_t)s1 >> 3); if (taken) goto L_0043f038; }
    goto L_0043efdc;
L_0043efd8:
    t0 = D_SEXT32((uint32_t)s1 >> 3);
L_0043efdc:
    t6 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_0043efe0:
    t7 = (uint64_t)(int64_t)-4;
L_0043efe4:
    a3 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)12)));
L_0043efe8:
    a0 = s2;
L_0043efec:
    t2 = (t6 & t7);
L_0043eff0:
    t1 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)8)));
L_0043eff4:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(t2));
L_0043eff8:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4)));
L_0043effc:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)t1);
L_0043f000:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043f004:
    t7 = (t7 | 1);
L_0043f008:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043f00c:
    ;
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_0043f014;
L_0043f010:
    ;
L_0043f014:
    v0 = D_SEXT32((uint32_t)s0 + (uint32_t)(8));
L_0043f018:
    memcpy(&s0, frame + 0, 8);
L_0043f01c:
    memcpy(&s1, frame + 8, 8);
L_0043f020:
    memcpy(&s2, frame + 16, 8);
L_0043f024:
    memcpy(&s3, frame + 24, 8);
L_0043f028:
    memcpy(&s4, frame + 32, 8);
L_0043f02c:
    memcpy(&ra, frame + 40, 8);
L_0043f030:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_0043f034:
    ; /* native frame replaces EE sp adjustment */
L_0043f038:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(2));
L_0043f03c:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043f040:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(136));
L_0043f044:
    s0 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)8)));
L_0043f048:
    { int taken = (s0 == t7); t6 = (uint64_t)(int64_t)-4; if (taken) goto L_0043f134; }
    goto L_0043f050;
L_0043f04c:
    t6 = (uint64_t)(int64_t)-4;
L_0043f050:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_0043f054:
    t2 = (t7 & t6);
L_0043f058:
    t5 = (uint64_t)t2 < (uint64_t)(s1);
L_0043f05c:
    { int taken = ((int64_t)t5 == 0); t7 = D_SEXT32((uint32_t)s1 - (uint32_t)(t2)); if (taken) goto L_0043f550; }
    goto L_0043f064;
L_0043f060:
    t7 = D_SEXT32((uint32_t)s1 - (uint32_t)(t2));
L_0043f064:
    t7 = (uint64_t)t7 << 32;
L_0043f068:
    t7 = (uint64_t)t7 >> 32;
L_0043f06c:
    t3 = UINT64_C(0) - t7;
L_0043f070:
    t7 = (int64_t)t3 < (int64_t)(16);
L_0043f074:
    { int taken = ((int64_t)t7 != 0); t7 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043f0c8; }
    goto L_0043f07c;
L_0043f078:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043f07c:
    t7 = (s1 | 1);
L_0043f080:
    t6 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043f084:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043f088:
    a1 = D_SEXT32((uint32_t)s0 + (uint32_t)(s1));
L_0043f08c:
    t6 = D_SEXT32((uint32_t)t6 + (uint32_t)(136));
L_0043f090:
    t4 = (uint64_t)t3 << 32;
L_0043f094:
    t7 = (t3 | 1);
L_0043f098:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)8), (uint32_t)a1);
L_0043f09c:
    t4 = (int64_t)t4 >> 32;
L_0043f0a0:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)12), (uint32_t)a1);
L_0043f0a4:
    t7 = (uint64_t)t7 << 32;
L_0043f0a8:
    heap_store32((uint32_t)(a1 + (uint64_t)(int64_t)8), (uint32_t)t6);
L_0043f0ac:
    t7 = (int64_t)t7 >> 32;
L_0043f0b0:
    t5 = D_SEXT32((uint32_t)a1 + (uint32_t)(t4));
L_0043f0b4:
    heap_store32((uint32_t)(a1 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043f0b8:
    a0 = s2;
L_0043f0bc:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)0), (uint32_t)t4);
L_0043f0c0:
    heap_store32((uint32_t)(a1 + (uint64_t)(int64_t)12), (uint32_t)t6); goto L_0043f00c;
L_0043f0c4:
    heap_store32((uint32_t)(a1 + (uint64_t)(int64_t)12), (uint32_t)t6);
L_0043f0c8:
    t5 = D_SEXT32((uint32_t)t7 + (uint32_t)(136));
L_0043f0cc:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)12), (uint32_t)t5);
L_0043f0d0:
    { int taken = ((int64_t)t3 < 0); heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)8), (uint32_t)t5); if (taken) goto L_0043f0e8; }
    goto L_0043f0d8;
L_0043f0d4:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)8), (uint32_t)t5);
L_0043f0d8:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(t2));
L_0043f0dc:
    a0 = s2;
L_0043f0e0:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4))); goto L_0043f004;
L_0043f0e4:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4)));
L_0043f0e8:
    t7 = (uint64_t)t2 < (uint64_t)(512);
L_0043f0ec:
    { int taken = ((int64_t)t7 == 0); t4 = D_SEXT32((uint32_t)t2 >> 3); if (taken) goto L_0043f458; }
    goto L_0043f0f4;
L_0043f0f0:
    t4 = D_SEXT32((uint32_t)t2 >> 3);
L_0043f0f4:
    t5 = D_SEXT32((uint32_t)t5 + (uint32_t)(-8));
L_0043f0f8:
    t7 = D_SEXT32((uint32_t)t4 << 3);
L_0043f0fc:
    t6 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)4)));
L_0043f100:
    a3 = D_SEXT32((uint32_t)t7 + (uint32_t)(t5));
L_0043f104:
    t4 = D_SEXT32((uint32_t)t4 >> 2);
L_0043f108:
    t7 = (uint64_t)(int64_t)1;
L_0043f10c:
    t1 = D_SEXT32(heap_load32((uint32_t)(a3 + (uint64_t)(int64_t)8)));
L_0043f110:
    t7 = (uint64_t)t7 << (t4 & 63);
L_0043f114:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043f118:
    t7 = (uint64_t)t7 << 32;
L_0043f11c:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)8), (uint32_t)t1);
L_0043f120:
    t7 = (int64_t)t7 >> 32;
L_0043f124:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)12), (uint32_t)s0);
L_0043f128:
    t6 = (t6 | t7);
L_0043f12c:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_0043f130:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)s0);
L_0043f134:
    t7 = (int64_t)t0 < (int64_t)(0);
L_0043f138:
    t5 = D_SEXT32((uint32_t)t0 + (uint32_t)(3));
L_0043f13c:
    if (t7 == 0) t5 = t0;
L_0043f140:
    t6 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f144:
    t5 = D_SEXT32((int32_t)t5 >> 2);
L_0043f148:
    t4 = heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4));
L_0043f14c:
    t7 = (uint64_t)(int64_t)1;
L_0043f150:
    t1 = (uint64_t)t7 << (t5 & 63);
L_0043f154:
    t6 = (uint64_t)t4 < (uint64_t)(t1);
L_0043f158:
    { int taken = ((int64_t)t6 != 0); t7 = D_SEXT32((uint32_t)s4 + (uint32_t)(128)); if (taken) goto L_0043f2c4; }
    goto L_0043f160;
L_0043f15c:
    t7 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f160:
    t7 = (t1 & t4);
L_0043f164:
    { int taken = ((int64_t)t7 != 0); t7 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043f1a8; }
    goto L_0043f16c;
L_0043f168:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043f16c:
    t7 = (uint64_t)(int64_t)-4;
L_0043f170:
    t1 = (uint64_t)t1 << 1;
L_0043f174:
    t7 = (t0 & t7);
L_0043f178:
    t6 = (t1 & t4);
L_0043f17c:
    { int taken = ((int64_t)t6 != 0); t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(4)); if (taken) goto L_0043f1a4; }
    goto L_0043f184;
L_0043f180:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(4));
L_0043f184:
    t6 = t4;
L_0043f188:
    t1 = (uint64_t)t1 << 1;
L_0043f18c:
    t7 = (t1 & t6);
L_0043f190:
    ;
L_0043f194:
    ;
L_0043f198:
    ;
L_0043f19c:
    { int taken = ((int64_t)t7 == 0); t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(4)); if (taken) goto L_0043f188; }
    goto L_0043f1a4;
L_0043f1a0:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(4));
L_0043f1a4:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043f1a8:
    a1 = D_SEXT32((uint32_t)t7 + (uint32_t)(128));
L_0043f1ac:
    v1 = t7;
L_0043f1b0:
    a0 = a1;
L_0043f1b4:
    v0 = a1;
L_0043f1b8:
    t7 = D_SEXT32((uint32_t)t0 << 3);
L_0043f1bc:
    a2 = t0;
L_0043f1c0:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(a1));
L_0043f1c4:
    t5 = t4;
L_0043f1c8:
    s0 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)12)));
L_0043f1cc:
    { int taken = (s0 == t5); t7 = (int64_t)t0 < (int64_t)(63); if (taken) goto L_0043f228; }
    goto L_0043f1d4;
L_0043f1d0:
    t7 = (int64_t)t0 < (int64_t)(63);
L_0043f1d4:
    a3 = (uint64_t)(int64_t)-4;
L_0043f1d8:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_0043f1dc:
    t2 = (t7 & a3);
L_0043f1e0:
    t7 = D_SEXT32((uint32_t)t2 - (uint32_t)(s1));
L_0043f1e4:
    t6 = D_SEXT32((uint32_t)s1 - (uint32_t)(t2));
L_0043f1e8:
    t3 = (uint64_t)t7 << 32;
L_0043f1ec:
    t6 = (uint64_t)t6 << 32;
L_0043f1f0:
    t6 = (uint64_t)t6 >> 32;
L_0043f1f4:
    t7 = (uint64_t)t2 < (uint64_t)(s1);
L_0043f1f8:
    { int taken = ((int64_t)t7 == 0); t3 = (uint64_t)t3 >> 32; if (taken) goto L_0043f204; }
    goto L_0043f200;
L_0043f1fc:
    t3 = (uint64_t)t3 >> 32;
L_0043f200:
    t3 = UINT64_C(0) - t6;
L_0043f204:
    t7 = (int64_t)t3 < (int64_t)(16);
L_0043f208:
    if ((int64_t)t7 == 0) { t1 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)8))); goto L_0043f404; }
    goto L_0043f210;
L_0043f20c:
    t1 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)8)));
L_0043f210:
    { int taken = ((int64_t)t3 >= 0); t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(t2)); if (taken) goto L_0043f3e0; }
    goto L_0043f218;
L_0043f214:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(t2));
L_0043f218:
    s0 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)12)));
L_0043f21c:
    if (s0 != t5) { t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4))); goto L_0043f1dc; }
    goto L_0043f224;
L_0043f220:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_0043f224:
    t7 = (int64_t)t0 < (int64_t)(63);
L_0043f228:
    { int taken = ((int64_t)t7 == 0); t5 = D_SEXT32((uint32_t)t5 + (uint32_t)(8)); if (taken) goto L_0043f238; }
    goto L_0043f230;
L_0043f22c:
    t5 = D_SEXT32((uint32_t)t5 + (uint32_t)(8));
L_0043f230:
    t5 = D_SEXT32((uint32_t)t5 + (uint32_t)(8));
L_0043f234:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(1));
L_0043f238:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(1));
L_0043f23c:
    t7 = (t0 & 3);
L_0043f240:
    if ((int64_t)t7 != 0) { s0 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)12))); goto L_0043f1cc; }
    goto L_0043f248;
L_0043f244:
    s0 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)12)));
L_0043f248:
    t7 = (uint64_t)t1 << 32;
L_0043f24c:
    t5 = D_SEXT32((uint32_t)v1 + (uint32_t)(128));
L_0043f250:
    t7 = (int64_t)t7 >> 32;
L_0043f254:
    t6 = ~(UINT64_C(0) | t7);
L_0043f258:
    t7 = (a2 & 3);
L_0043f25c:
    { int taken = ((int64_t)t7 != 0); a2 = D_SEXT32((uint32_t)a2 + (uint32_t)(-1)); if (taken) goto L_0043f3c8; }
    goto L_0043f264;
L_0043f260:
    a2 = D_SEXT32((uint32_t)a2 + (uint32_t)(-1));
L_0043f264:
    t7 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)4)));
L_0043f268:
    t7 = (t7 & t6);
L_0043f26c:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043f270:
    t6 = heap_load32((uint32_t)(a0 + (uint64_t)(int64_t)4));
L_0043f274:
    t1 = (uint64_t)t1 << 1;
L_0043f278:
    t7 = (uint64_t)t6 < (uint64_t)(t1);
L_0043f27c:
    { int taken = ((int64_t)t7 != 0); t7 = D_SEXT32((uint32_t)s4 + (uint32_t)(128)); if (taken) goto L_0043f2c4; }
    goto L_0043f284;
L_0043f280:
    t7 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f284:
    { int taken = ((int64_t)t1 == 0); t7 = (t1 & t6); if (taken) goto L_0043f2c0; }
    goto L_0043f28c;
L_0043f288:
    t7 = (t1 & t6);
L_0043f28c:
    { int taken = ((int64_t)t7 != 0); t7 = D_SEXT32((uint32_t)t0 << 3); if (taken) goto L_0043f1bc; }
    goto L_0043f294;
L_0043f290:
    t7 = D_SEXT32((uint32_t)t0 << 3);
L_0043f294:
    t6 = heap_load32((uint32_t)(v0 + (uint64_t)(int64_t)4));
L_0043f298:
    t1 = (uint64_t)t1 << 1;
L_0043f29c:
    t7 = (t1 & t6);
L_0043f2a0:
    ;
L_0043f2a4:
    ;
L_0043f2a8:
    ;
L_0043f2ac:
    { int taken = ((int64_t)t7 == 0); t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(4)); if (taken) goto L_0043f298; }
    goto L_0043f2b4;
L_0043f2b0:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(4));
L_0043f2b4:
    t7 = D_SEXT32((uint32_t)t0 << 3); goto L_0043f1bc;
L_0043f2b8:
    t7 = D_SEXT32((uint32_t)t0 << 3);
L_0043f2bc:
    ;
L_0043f2c0:
    t7 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f2c4:
    t6 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)8)));
L_0043f2c8:
    t5 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4)));
L_0043f2cc:
    t7 = (uint64_t)(int64_t)-4;
L_0043f2d0:
    t5 = (t5 & t7);
L_0043f2d4:
    t6 = (uint64_t)t5 < (uint64_t)(s1);
L_0043f2d8:
    { int taken = ((int64_t)t6 == 0); t7 = D_SEXT32((uint32_t)s1 - (uint32_t)(t5)); if (taken) goto L_0043f3b8; }
    goto L_0043f2e0;
L_0043f2dc:
    t7 = D_SEXT32((uint32_t)s1 - (uint32_t)(t5));
L_0043f2e0:
    t7 = (uint64_t)t7 << 32;
L_0043f2e4:
    t7 = (uint64_t)t7 >> 32;
L_0043f2e8:
    t3 = UINT64_C(0) - t7;
L_0043f2ec:
    s0 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f2f0:
    s3 = (uint64_t)(int64_t)-4;
L_0043f2f4:
    t6 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)8)));
L_0043f2f8:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4)));
L_0043f2fc:
    t7 = (t7 & s3);
L_0043f300:
    t7 = (uint64_t)t7 < (uint64_t)(s1);
L_0043f304:
    { int taken = ((int64_t)t7 != 0); a0 = s2; if (taken) goto L_0043f318; }
    goto L_0043f30c;
L_0043f308:
    a0 = s2;
L_0043f30c:
    t7 = (int64_t)t3 < (int64_t)(16);
L_0043f310:
    { int taken = ((int64_t)t7 == 0); t4 = D_SEXT32((uint32_t)s4 + (uint32_t)(128)); if (taken) goto L_0043f37c; }
    goto L_0043f318;
L_0043f314:
    t4 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f318:
    a1 = s1;
    v0 = heap_0043ed28(a0, a1, a2, a3);
    goto L_0043f320;
L_0043f31c:
    a1 = s1;
L_0043f320:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)8)));
L_0043f324:
    t6 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)4)));
L_0043f328:
    t6 = (t6 & s3);
L_0043f32c:
    t7 = (uint64_t)t6 < (uint64_t)(s1);
L_0043f330:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)s1 - (uint32_t)(t6)); if (taken) goto L_0043f3a8; }
    goto L_0043f338;
L_0043f334:
    t7 = D_SEXT32((uint32_t)s1 - (uint32_t)(t6));
L_0043f338:
    t7 = (uint64_t)t7 << 32;
L_0043f33c:
    t7 = (uint64_t)t7 >> 32;
L_0043f340:
    t3 = UINT64_C(0) - t7;
L_0043f344:
    t6 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f348:
    t5 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)8)));
L_0043f34c:
    t7 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)4)));
L_0043f350:
    t6 = (uint64_t)(int64_t)-4;
L_0043f354:
    t7 = (t7 & t6);
L_0043f358:
    t7 = (uint64_t)t7 < (uint64_t)(s1);
L_0043f35c:
    { int taken = ((int64_t)t7 != 0); t7 = (int64_t)t3 < (int64_t)(16); if (taken) goto L_0043f36c; }
    goto L_0043f364;
L_0043f360:
    t7 = (int64_t)t3 < (int64_t)(16);
L_0043f364:
    { int taken = ((int64_t)t7 == 0); t4 = D_SEXT32((uint32_t)s4 + (uint32_t)(128)); if (taken) goto L_0043f37c; }
    goto L_0043f36c;
L_0043f368:
    t4 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f36c:
    a0 = s2;
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_0043f374;
L_0043f370:
    a0 = s2;
L_0043f374:
    v0 = UINT64_C(0); goto L_0043f018;
L_0043f378:
    v0 = UINT64_C(0);
L_0043f37c:
    t5 = (s1 | 1);
L_0043f380:
    s0 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)8)));
L_0043f384:
    t6 = (t3 | 1);
L_0043f388:
    t6 = (uint64_t)t6 << 32;
L_0043f38c:
    a0 = s2;
L_0043f390:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t5);
L_0043f394:
    t7 = D_SEXT32((uint32_t)s0 + (uint32_t)(s1));
L_0043f398:
    t6 = (int64_t)t6 >> 32;
L_0043f39c:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)8), (uint32_t)t7);
L_0043f3a0:
    heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)4), (uint32_t)t6); goto L_0043f00c;
L_0043f3a4:
    heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_0043f3a8:
    t7 = D_SEXT32((uint32_t)t6 - (uint32_t)(s1));
L_0043f3ac:
    t3 = (uint64_t)t7 << 32;
L_0043f3b0:
    t3 = (uint64_t)t3 >> 32; goto L_0043f344;
L_0043f3b4:
    t3 = (uint64_t)t3 >> 32;
L_0043f3b8:
    t7 = D_SEXT32((uint32_t)t5 - (uint32_t)(s1));
L_0043f3bc:
    t3 = (uint64_t)t7 << 32;
L_0043f3c0:
    t3 = (uint64_t)t3 >> 32; goto L_0043f2ec;
L_0043f3c4:
    t3 = (uint64_t)t3 >> 32;
L_0043f3c8:
    t4 = D_SEXT32((uint32_t)t4 + (uint32_t)(-8));
L_0043f3cc:
    t7 = D_SEXT32(heap_load32((uint32_t)(t4 + (uint64_t)(int64_t)8)));
L_0043f3d0:
    { int taken = (t7 == t4); t7 = (a2 & 3); if (taken) goto L_0043f25c; }
    goto L_0043f3d8;
L_0043f3d4:
    t7 = (a2 & 3);
L_0043f3d8:
    t6 = heap_load32((uint32_t)(a0 + (uint64_t)(int64_t)4)); goto L_0043f274;
L_0043f3dc:
    t6 = heap_load32((uint32_t)(a0 + (uint64_t)(int64_t)4));
L_0043f3e0:
    a3 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)12)));
L_0043f3e4:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4)));
L_0043f3e8:
    a0 = s2;
L_0043f3ec:
    t1 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)8)));
L_0043f3f0:
    t7 = (t7 | 1);
L_0043f3f4:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043f3f8:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)t1);
L_0043f3fc:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)12), (uint32_t)a3); goto L_0043f00c;
L_0043f400:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043f404:
    t5 = (s1 | 1);
L_0043f408:
    a3 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)12)));
L_0043f40c:
    t6 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043f410:
    a1 = D_SEXT32((uint32_t)s0 + (uint32_t)(s1));
L_0043f414:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t5);
L_0043f418:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)t1);
L_0043f41c:
    t6 = D_SEXT32((uint32_t)t6 + (uint32_t)(136));
L_0043f420:
    t4 = (uint64_t)t3 << 32;
L_0043f424:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043f428:
    t7 = (t3 | 1);
L_0043f42c:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)8), (uint32_t)a1);
L_0043f430:
    t4 = (int64_t)t4 >> 32;
L_0043f434:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)12), (uint32_t)a1);
L_0043f438:
    t7 = (uint64_t)t7 << 32;
L_0043f43c:
    heap_store32((uint32_t)(a1 + (uint64_t)(int64_t)8), (uint32_t)t6);
L_0043f440:
    t7 = (int64_t)t7 >> 32;
L_0043f444:
    t5 = D_SEXT32((uint32_t)a1 + (uint32_t)(t4));
L_0043f448:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)0), (uint32_t)t4);
L_0043f44c:
    a0 = s2;
L_0043f450:
    heap_store32((uint32_t)(a1 + (uint64_t)(int64_t)4), (uint32_t)t7); goto L_0043f0c0;
L_0043f454:
    heap_store32((uint32_t)(a1 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043f458:
    t6 = D_SEXT32((uint32_t)t2 >> 9);
L_0043f45c:
    { int taken = ((int64_t)t6 == 0); t7 = (uint64_t)t6 < (uint64_t)(5); if (taken) goto L_0043f470; }
    goto L_0043f464;
L_0043f460:
    t7 = (uint64_t)t6 < (uint64_t)(5);
L_0043f464:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t2 >> 6); if (taken) goto L_0043f500; }
    goto L_0043f46c;
L_0043f468:
    t7 = D_SEXT32((uint32_t)t2 >> 6);
L_0043f46c:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(56));
L_0043f470:
    t7 = D_SEXT32((uint32_t)t4 << 3);
L_0043f474:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f478:
    a3 = D_SEXT32((uint32_t)t7 + (uint32_t)(t3));
L_0043f47c:
    t1 = D_SEXT32(heap_load32((uint32_t)(a3 + (uint64_t)(int64_t)8)));
L_0043f480:
    if (t1 != a3) { t7 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)4))); goto L_0043f4c4; }
    goto L_0043f488;
L_0043f484:
    t7 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)4)));
L_0043f488:
    t6 = D_SEXT32((uint32_t)t4 + (uint32_t)(3));
L_0043f48c:
    t7 = (int64_t)t4 < (int64_t)(0);
L_0043f490:
    if (t7 != 0) t4 = t6;
L_0043f494:
    t5 = D_SEXT32((int32_t)t4 >> 2);
L_0043f498:
    t6 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_0043f49c:
    t7 = (uint64_t)(int64_t)1;
L_0043f4a0:
    t7 = (uint64_t)t7 << (t5 & 63);
L_0043f4a4:
    t7 = (uint64_t)t7 << 32;
L_0043f4a8:
    t7 = (int64_t)t7 >> 32;
L_0043f4ac:
    t6 = (t6 | t7);
L_0043f4b0:
    heap_store32((uint32_t)(t3 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_0043f4b4:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)12), (uint32_t)a3);
L_0043f4b8:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)8), (uint32_t)t1);
L_0043f4bc:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)12), (uint32_t)s0); goto L_0043f130;
L_0043f4c0:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)12), (uint32_t)s0);
L_0043f4c4:
    t6 = (uint64_t)(int64_t)-4;
L_0043f4c8:
    t7 = (t7 & t6);
L_0043f4cc:
    t7 = (uint64_t)t2 < (uint64_t)(t7);
L_0043f4d0:
    if ((int64_t)t7 == 0) { a3 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)12))); goto L_0043f4b4; }
    goto L_0043f4d8;
L_0043f4d4:
    a3 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)12)));
L_0043f4d8:
    t1 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)8)));
L_0043f4dc:
    if (t1 == a3) { a3 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)12))); goto L_0043f4b4; }
    goto L_0043f4e4;
L_0043f4e0:
    a3 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)12)));
L_0043f4e4:
    t7 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)4)));
L_0043f4e8:
    t7 = (t7 & t6);
L_0043f4ec:
    t7 = (uint64_t)t2 < (uint64_t)(t7);
L_0043f4f0:
    if ((int64_t)t7 != 0) { t1 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)8))); goto L_0043f4dc; }
    goto L_0043f4f8;
L_0043f4f4:
    t1 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)8)));
L_0043f4f8:
    a3 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)12))); goto L_0043f4b4;
L_0043f4fc:
    a3 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)12)));
L_0043f500:
    t7 = (uint64_t)t6 < (uint64_t)(21);
L_0043f504:
    { int taken = ((int64_t)t7 != 0); t4 = D_SEXT32((uint32_t)t6 + (uint32_t)(91)); if (taken) goto L_0043f470; }
    goto L_0043f50c;
L_0043f508:
    t4 = D_SEXT32((uint32_t)t6 + (uint32_t)(91));
L_0043f50c:
    t7 = (uint64_t)t6 < (uint64_t)(85);
L_0043f510:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t2 >> 12); if (taken) goto L_0043f520; }
    goto L_0043f518;
L_0043f514:
    t7 = D_SEXT32((uint32_t)t2 >> 12);
L_0043f518:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(110)); goto L_0043f470;
L_0043f51c:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(110));
L_0043f520:
    t7 = (uint64_t)t6 < (uint64_t)(341);
L_0043f524:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t2 >> 15); if (taken) goto L_0043f534; }
    goto L_0043f52c;
L_0043f528:
    t7 = D_SEXT32((uint32_t)t2 >> 15);
L_0043f52c:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(119)); goto L_0043f470;
L_0043f530:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(119));
L_0043f534:
    t7 = (uint64_t)t6 < (uint64_t)(1365);
L_0043f538:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)t2 >> 18); if (taken) goto L_0043f548; }
    goto L_0043f540;
L_0043f53c:
    t7 = D_SEXT32((uint32_t)t2 >> 18);
L_0043f540:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(124)); goto L_0043f470;
L_0043f544:
    t4 = D_SEXT32((uint32_t)t7 + (uint32_t)(124));
L_0043f548:
    t4 = (uint64_t)(int64_t)126; goto L_0043f470;
L_0043f54c:
    t4 = (uint64_t)(int64_t)126;
L_0043f550:
    t7 = D_SEXT32((uint32_t)t2 - (uint32_t)(s1));
L_0043f554:
    t3 = (uint64_t)t7 << 32;
L_0043f558:
    t3 = (uint64_t)t3 >> 32; goto L_0043f070;
L_0043f55c:
    t3 = (uint64_t)t3 >> 32;
L_0043f560:
    t6 = D_SEXT32((uint32_t)s1 >> 9);
L_0043f564:
    { int taken = ((int64_t)t6 == 0); t0 = D_SEXT32((uint32_t)s1 >> 3); if (taken) goto L_0043f57c; }
    goto L_0043f56c;
L_0043f568:
    t0 = D_SEXT32((uint32_t)s1 >> 3);
L_0043f56c:
    t7 = (uint64_t)t6 < (uint64_t)(5);
L_0043f570:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)s1 >> 6); if (taken) goto L_0043f610; }
    goto L_0043f578;
L_0043f574:
    t7 = D_SEXT32((uint32_t)s1 >> 6);
L_0043f578:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(56));
L_0043f57c:
    s4 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043f580:
    t6 = D_SEXT32((uint32_t)t0 << 3);
L_0043f584:
    t7 = D_SEXT32((uint32_t)s4 + (uint32_t)(128));
L_0043f588:
    t5 = D_SEXT32((uint32_t)t6 + (uint32_t)(t7));
L_0043f58c:
    s0 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)12)));
L_0043f590:
    if (s0 == t5) { t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(1)); goto L_0043f03c; }
    goto L_0043f598;
L_0043f594:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(1));
L_0043f598:
    t4 = (uint64_t)(int64_t)-4;
L_0043f59c:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_0043f5a0:
    t2 = (t7 & t4);
L_0043f5a4:
    t7 = D_SEXT32((uint32_t)t2 - (uint32_t)(s1));
L_0043f5a8:
    t6 = D_SEXT32((uint32_t)s1 - (uint32_t)(t2));
L_0043f5ac:
    t3 = (uint64_t)t7 << 32;
L_0043f5b0:
    t6 = (uint64_t)t6 << 32;
L_0043f5b4:
    t6 = (uint64_t)t6 >> 32;
L_0043f5b8:
    t7 = (uint64_t)t2 < (uint64_t)(s1);
L_0043f5bc:
    { int taken = ((int64_t)t7 == 0); t3 = (uint64_t)t3 >> 32; if (taken) goto L_0043f5c8; }
    goto L_0043f5c4;
L_0043f5c0:
    t3 = (uint64_t)t3 >> 32;
L_0043f5c4:
    t3 = UINT64_C(0) - t6;
L_0043f5c8:
    t7 = (int64_t)t3 < (int64_t)(16);
L_0043f5cc:
    if ((int64_t)t7 == 0) { t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(-1)); goto L_0043f5e8; }
    goto L_0043f5d4;
L_0043f5d0:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(-1));
L_0043f5d4:
    { int taken = ((int64_t)t3 >= 0); t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(t2)); if (taken) goto L_0043f5f0; }
    goto L_0043f5dc;
L_0043f5d8:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(t2));
L_0043f5dc:
    s0 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)12)));
L_0043f5e0:
    if (s0 != t5) { t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4))); goto L_0043f5a0; }
    goto L_0043f5e8;
L_0043f5e4:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_0043f5e8:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(1)); goto L_0043f03c;
L_0043f5ec:
    t0 = D_SEXT32((uint32_t)t0 + (uint32_t)(1));
L_0043f5f0:
    a3 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)12)));
L_0043f5f4:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)4)));
L_0043f5f8:
    a0 = s2;
L_0043f5fc:
    t1 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)8)));
L_0043f600:
    t7 = (t7 | 1);
L_0043f604:
    heap_store32((uint32_t)(a3 + (uint64_t)(int64_t)8), (uint32_t)t1);
L_0043f608:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t7); goto L_0043f3fc;
L_0043f60c:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_0043f610:
    t7 = (uint64_t)t6 < (uint64_t)(21);
L_0043f614:
    { int taken = ((int64_t)t7 != 0); t0 = D_SEXT32((uint32_t)t6 + (uint32_t)(91)); if (taken) goto L_0043f57c; }
    goto L_0043f61c;
L_0043f618:
    t0 = D_SEXT32((uint32_t)t6 + (uint32_t)(91));
L_0043f61c:
    t7 = (uint64_t)t6 < (uint64_t)(85);
L_0043f620:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)s1 >> 12); if (taken) goto L_0043f630; }
    goto L_0043f628;
L_0043f624:
    t7 = D_SEXT32((uint32_t)s1 >> 12);
L_0043f628:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(110)); goto L_0043f57c;
L_0043f62c:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(110));
L_0043f630:
    t7 = (uint64_t)t6 < (uint64_t)(341);
L_0043f634:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)s1 >> 15); if (taken) goto L_0043f644; }
    goto L_0043f63c;
L_0043f638:
    t7 = D_SEXT32((uint32_t)s1 >> 15);
L_0043f63c:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(119)); goto L_0043f57c;
L_0043f640:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(119));
L_0043f644:
    t7 = (uint64_t)t6 < (uint64_t)(1365);
L_0043f648:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32((uint32_t)s1 >> 18); if (taken) goto L_0043f658; }
    goto L_0043f650;
L_0043f64c:
    t7 = D_SEXT32((uint32_t)s1 >> 18);
L_0043f650:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(124)); goto L_0043f57c;
L_0043f654:
    t0 = D_SEXT32((uint32_t)t7 + (uint32_t)(124));
L_0043f658:
    t0 = (uint64_t)(int64_t)126; goto L_0043f57c;
L_0043f65c:
    t0 = (uint64_t)(int64_t)126;
L_0043f660:
    s1 = (uint64_t)(int64_t)16; goto L_0043efb4;
L_0043f664:
    s1 = (uint64_t)(int64_t)16;
}

/* Retail 0043fa88..0043fae0; every instruction and delay slot retained. */
static uint64_t heap_0043fa88(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t7 = 0, s0 = 0, ra = 0;
    unsigned char frame[128];
L_0043fa88:
    ; /* native frame replaces EE sp adjustment */
L_0043fa8c:
    memcpy(frame + 0, &s0, 8);
L_0043fa90:
    memcpy(frame + 8, &ra, 8);
L_0043fa94:
    ;
    v0 = QueryIntrContext();
    goto L_0043fa9c;
L_0043fa98:
    ;
L_0043fa9c:
    t7 = (uint64_t)(int64_t)1;
L_0043faa0:
    { int taken = (v0 == t7); s0 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043fad0; }
    goto L_0043faa8;
L_0043faa4:
    s0 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043faa8:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)1240)));
L_0043faac:
    { int taken = ((int64_t)t7 != 0); t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(1)); if (taken) goto L_0043facc; }
    goto L_0043fab4;
L_0043fab0:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(1));
L_0043fab4:
    ;
    v0 = D_SEXT32(func_0050d3a0());
    goto L_0043fabc;
L_0043fab8:
    ;
L_0043fabc:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043fac0:
    heap_store32((uint32_t)(t7 + (uint64_t)(int64_t)1244), (uint32_t)v0);
L_0043fac4:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)1240)));
L_0043fac8:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(1));
L_0043facc:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)1240), (uint32_t)t7);
L_0043fad0:
    memcpy(&s0, frame + 0, 8);
L_0043fad4:
    memcpy(&ra, frame + 8, 8);
L_0043fad8:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_0043fadc:
    ; /* native frame replaces EE sp adjustment */
}

/* Retail 0043fae0..0043fb38; every instruction and delay slot retained. */
static uint64_t heap_0043fae0(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t6 = 0, t7 = 0, ra = 0;
    unsigned char frame[128];
L_0043fae0:
    ; /* native frame replaces EE sp adjustment */
L_0043fae4:
    memcpy(frame + 0, &ra, 8);
L_0043fae8:
    ;
    v0 = QueryIntrContext();
    goto L_0043faf0;
L_0043faec:
    ;
L_0043faf0:
    t7 = (uint64_t)(int64_t)1;
L_0043faf4:
    { int taken = (v0 == t7); t6 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_0043fb28; }
    goto L_0043fafc;
L_0043faf8:
    t6 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043fafc:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)1240)));
L_0043fb00:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(-1));
L_0043fb04:
    { int taken = ((int64_t)t7 != 0); heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)1240), (uint32_t)t7); if (taken) goto L_0043fb28; }
    goto L_0043fb0c;
L_0043fb08:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)1240), (uint32_t)t7);
L_0043fb0c:
    t6 = D_SEXT32(UINT32_C(0x00782EC0));
L_0043fb10:
    t7 = D_SEXT32(heap_load32((uint32_t)(t6 + (uint64_t)(int64_t)1244)));
L_0043fb14:
    { int taken = ((int64_t)t7 == 0); memcpy(&ra, frame + 0, 8); if (taken) goto L_0043fb2c; }
    goto L_0043fb1c;
L_0043fb18:
    memcpy(&ra, frame + 0, 8);
L_0043fb1c:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)1244), (uint32_t)UINT64_C(0));
L_0043fb20:
    ; /* native frame replaces EE sp adjustment */
    return D_SEXT32(func_0050d3f0());
L_0043fb24:
    ; /* native frame replaces EE sp adjustment */
L_0043fb28:
    memcpy(&ra, frame + 0, 8);
L_0043fb2c:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_0043fb30:
    ; /* native frame replaces EE sp adjustment */
L_0043fb34:
    ;
}

/* Retail 00441580..00441b10; every instruction and delay slot retained. */
static uint64_t heap_00441580(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t1 = 0, t2 = 0, t3 = 0, t4 = 0, t5 = 0, t6 = 0, t7 = 0, s0 = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0, s7 = 0, s8 = 0, ra = 0;
    unsigned char frame[128];
L_00441580:
    ; /* native frame replaces EE sp adjustment */
L_00441584:
    memcpy(frame + 48, &s4, 8);
L_00441588:
    memcpy(frame + 56, &s5, 8);
L_0044158c:
    memcpy(frame + 80, &s8, 8);
L_00441590:
    s4 = a1;
L_00441594:
    memcpy(frame + 16, &s0, 8);
L_00441598:
    s5 = a2;
L_0044159c:
    memcpy(frame + 24, &s1, 8);
L_004415a0:
    memcpy(frame + 32, &s2, 8);
L_004415a4:
    memcpy(frame + 40, &s3, 8);
L_004415a8:
    memcpy(frame + 64, &s6, 8);
L_004415ac:
    memcpy(frame + 72, &s7, 8);
L_004415b0:
    memcpy(frame + 88, &ra, 8);
L_004415b4:
    { int taken = ((int64_t)a1 != 0); s8 = a0; if (taken) goto L_004415f0; }
    goto L_004415bc;
L_004415b8:
    s8 = a0;
L_004415bc:
    memcpy(&s0, frame + 16, 8);
L_004415c0:
    a1 = a2;
L_004415c4:
    memcpy(&s1, frame + 24, 8);
L_004415c8:
    memcpy(&s2, frame + 32, 8);
L_004415cc:
    memcpy(&s3, frame + 40, 8);
L_004415d0:
    memcpy(&s4, frame + 48, 8);
L_004415d4:
    memcpy(&s5, frame + 56, 8);
L_004415d8:
    memcpy(&s6, frame + 64, 8);
L_004415dc:
    memcpy(&s7, frame + 72, 8);
L_004415e0:
    memcpy(&s8, frame + 80, 8);
L_004415e4:
    memcpy(&ra, frame + 88, 8);
L_004415e8:
    ; /* native frame replaces EE sp adjustment */
    return heap_0043ef80(a0, a1, a2, a3);
L_004415ec:
    ; /* native frame replaces EE sp adjustment */
L_004415f0:
    s0 = D_SEXT32((uint32_t)s4 + (uint32_t)(-8));
    v0 = heap_0043fa88(a0, a1, a2, a3);
    goto L_004415f8;
L_004415f4:
    s0 = D_SEXT32((uint32_t)s4 + (uint32_t)(-8));
L_004415f8:
    t5 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_004415fc:
    t7 = (uint64_t)(int64_t)-4;
L_00441600:
    t4 = D_SEXT32((uint32_t)s5 + (uint32_t)(19));
L_00441604:
    s2 = s0;
L_00441608:
    s3 = (t5 & t7);
L_0044160c:
    t6 = (uint64_t)t4 < (uint64_t)(31);
L_00441610:
    { int taken = ((int64_t)t6 != 0); s1 = s3; if (taken) goto L_00441b08; }
    goto L_00441618;
L_00441614:
    s1 = s3;
L_00441618:
    t7 = (uint64_t)(int64_t)-16;
L_0044161c:
    s6 = (t4 & t7);
L_00441620:
    t7 = (uint64_t)s1 < (uint64_t)(s6);
L_00441624:
    { int taken = ((int64_t)t7 == 0); t7 = D_SEXT32(UINT32_C(0x00782EC0)); if (taken) goto L_004419cc; }
    goto L_0044162c;
L_00441628:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_0044162c:
    t3 = D_SEXT32((uint32_t)s2 + (uint32_t)(s1));
L_00441630:
    t1 = D_SEXT32((uint32_t)t7 + (uint32_t)(128));
L_00441634:
    t2 = D_SEXT32(heap_load32((uint32_t)(t1 + (uint64_t)(int64_t)8)));
L_00441638:
    { int taken = (t3 == t2); t7 = (uint64_t)(int64_t)-2; if (taken) goto L_00441b00; }
    goto L_00441640;
L_0044163c:
    t7 = (uint64_t)(int64_t)-2;
L_00441640:
    t4 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_00441644:
    t7 = (t4 & t7);
L_00441648:
    t7 = D_SEXT32((uint32_t)t3 + (uint32_t)(t7));
L_0044164c:
    t6 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)4)));
L_00441650:
    t6 = (t6 & 1);
L_00441654:
    if ((int64_t)t6 != 0) { t3 = UINT64_C(0); goto L_00441af8; }
    goto L_0044165c;
L_00441658:
    t3 = UINT64_C(0);
L_0044165c:
    t7 = (uint64_t)(int64_t)-4;
L_00441660:
    { int taken = (t3 != t2); t4 = (t4 & t7); if (taken) goto L_00441acc; }
    goto L_00441668;
L_00441664:
    t4 = (t4 & t7);
L_00441668:
    t6 = D_SEXT32((uint32_t)t4 + (uint32_t)(s1));
L_0044166c:
    t7 = D_SEXT32((uint32_t)s6 + (uint32_t)(16));
L_00441670:
    t7 = (uint64_t)t6 < (uint64_t)(t7);
L_00441674:
    if ((int64_t)t7 != 0) { t7 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)4))); goto L_004416e0; }
    goto L_0044167c;
L_00441678:
    t7 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)4)));
L_0044167c:
    t7 = D_SEXT32((uint32_t)t6 - (uint32_t)(s6));
L_00441680:
    a0 = s8;
L_00441684:
    t6 = D_SEXT32((uint32_t)s2 + (uint32_t)(s6));
L_00441688:
    t7 = (t7 | 1);
L_0044168c:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_00441690:
    heap_store32((uint32_t)(t1 + (uint64_t)(int64_t)8), (uint32_t)t6);
L_00441694:
    t7 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)4)));
L_00441698:
    t7 = (t7 & 1);
L_0044169c:
    t7 = (t7 | s6);
L_004416a0:
    heap_store32((uint32_t)(s2 + (uint64_t)(int64_t)4), (uint32_t)t7);
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_004416a8;
L_004416a4:
    heap_store32((uint32_t)(s2 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_004416a8:
    v0 = D_SEXT32((uint32_t)s2 + (uint32_t)(8));
L_004416ac:
    memcpy(&s0, frame + 16, 8);
L_004416b0:
    memcpy(&s1, frame + 24, 8);
L_004416b4:
    memcpy(&s2, frame + 32, 8);
L_004416b8:
    memcpy(&s3, frame + 40, 8);
L_004416bc:
    memcpy(&s4, frame + 48, 8);
L_004416c0:
    memcpy(&s5, frame + 56, 8);
L_004416c4:
    memcpy(&s6, frame + 64, 8);
L_004416c8:
    memcpy(&s7, frame + 72, 8);
L_004416cc:
    memcpy(&s8, frame + 80, 8);
L_004416d0:
    memcpy(&ra, frame + 88, 8);
L_004416d4:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_004416d8:
    ; /* native frame replaces EE sp adjustment */
L_004416dc:
    t7 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)4)));
L_004416e0:
    t7 = (t7 & 1);
L_004416e4:
    { int taken = ((int64_t)t7 != 0); a1 = s5; if (taken) goto L_0044197c; }
    goto L_004416ec;
L_004416e8:
    a1 = s5;
L_004416ec:
    t7 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)0)));
L_004416f0:
    s7 = D_SEXT32((uint32_t)s2 - (uint32_t)(t7));
L_004416f4:
    t6 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)4)));
L_004416f8:
    t7 = (uint64_t)(int64_t)-4;
L_004416fc:
    { int taken = ((int64_t)t3 == 0); t5 = (t6 & t7); if (taken) goto L_00441830; }
    goto L_00441704;
L_00441700:
    t5 = (t6 & t7);
L_00441704:
    t7 = D_SEXT32(UINT32_C(0x00782EC0));
L_00441708:
    t6 = D_SEXT32(heap_load32((uint32_t)(t7 + (uint64_t)(int64_t)136)));
L_0044170c:
    { int taken = (t3 != t6); t7 = D_SEXT32((uint32_t)t4 + (uint32_t)(t5)); if (taken) goto L_00441a8c; }
    goto L_00441714;
L_00441710:
    t7 = D_SEXT32((uint32_t)t4 + (uint32_t)(t5));
L_00441714:
    t6 = D_SEXT32((uint32_t)t4 + (uint32_t)(t5));
L_00441718:
    t7 = D_SEXT32((uint32_t)s6 + (uint32_t)(16));
L_0044171c:
    t6 = D_SEXT32((uint32_t)t6 + (uint32_t)(s1));
L_00441720:
    t7 = (uint64_t)t6 < (uint64_t)(t7);
L_00441724:
    { int taken = ((int64_t)t7 != 0); heap_frame_store32(frame + 0, (uint32_t)t6); if (taken) goto L_00441830; }
    goto L_0044172c;
L_00441728:
    heap_frame_store32(frame + 0, (uint32_t)t6);
L_0044172c:
    t4 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)12)));
L_00441730:
    a2 = D_SEXT32((uint32_t)s1 + (uint32_t)(-4));
L_00441734:
    t2 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)8)));
L_00441738:
    s3 = D_SEXT32((uint32_t)s7 + (uint32_t)(8));
L_0044173c:
    t7 = (uint64_t)a2 < (uint64_t)(37);
L_00441740:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)8), (uint32_t)t2);
L_00441744:
    { int taken = ((int64_t)t7 == 0); heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)12), (uint32_t)t4); if (taken) goto L_00441818; }
    goto L_0044174c;
L_00441748:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)12), (uint32_t)t4);
L_0044174c:
    t3 = s4;
L_00441750:
    t7 = (uint64_t)a2 < (uint64_t)(20);
L_00441754:
    { int taken = ((int64_t)t7 != 0); t4 = s3; if (taken) goto L_004417b4; }
    goto L_0044175c;
L_00441758:
    t4 = s3;
L_0044175c:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)0)));
L_00441760:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(8));
L_00441764:
    t4 = D_SEXT32((uint32_t)s7 + (uint32_t)(16));
L_00441768:
    t5 = (uint64_t)a2 < (uint64_t)(28);
L_0044176c:
    heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)8), (uint32_t)t7);
L_00441770:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)4)));
L_00441774:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)12), (uint32_t)t6); if (taken) goto L_004417b4; }
    goto L_0044177c;
L_00441778:
    heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)12), (uint32_t)t6);
L_0044177c:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)8)));
L_00441780:
    t5 = (uint64_t)a2 < (uint64_t)(36);
L_00441784:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(16));
L_00441788:
    t4 = D_SEXT32((uint32_t)s7 + (uint32_t)(24));
L_0044178c:
    heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)16), (uint32_t)t7);
L_00441790:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)12)));
L_00441794:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)20), (uint32_t)t6); if (taken) goto L_004417b4; }
    goto L_0044179c;
L_00441798:
    heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)20), (uint32_t)t6);
L_0044179c:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)16)));
L_004417a0:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(24));
L_004417a4:
    t4 = D_SEXT32((uint32_t)s7 + (uint32_t)(32));
L_004417a8:
    heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)24), (uint32_t)t6);
L_004417ac:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)20)));
L_004417b0:
    heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)28), (uint32_t)t7);
L_004417b4:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)0)));
L_004417b8:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)0), (uint32_t)t7);
L_004417bc:
    t3 = D_SEXT32((uint32_t)t3 + (uint32_t)(4));
L_004417c0:
    t6 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)0)));
L_004417c4:
    t4 = D_SEXT32((uint32_t)t4 + (uint32_t)(4));
L_004417c8:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)0), (uint32_t)t6);
L_004417cc:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_004417d0:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_004417d4:
    t6 = D_SEXT32(heap_frame_load32(frame + 0));
L_004417d8:
    t5 = D_SEXT32((uint32_t)s7 + (uint32_t)(s6));
L_004417dc:
    a0 = s8;
L_004417e0:
    t7 = D_SEXT32((uint32_t)t6 - (uint32_t)(s6));
L_004417e4:
    t7 = (t7 | 1);
L_004417e8:
    t6 = D_SEXT32(UINT32_C(0x00782EC0));
L_004417ec:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_004417f0:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)136), (uint32_t)t5);
L_004417f4:
    t7 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)4)));
L_004417f8:
    t7 = (t7 & 1);
L_004417fc:
    t7 = (t7 | s6);
L_00441800:
    heap_store32((uint32_t)(s7 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_00441804:
    ;
L_00441808:
    ;
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_00441810;
L_0044180c:
    ;
L_00441810:
    v0 = s3; goto L_004416ac;
L_00441814:
    v0 = s3;
L_00441818:
    a1 = s4;
L_0044181c:
    a0 = s3;
    v0 = heap_copy((uint32_t)a0, (uint32_t)a1, (uint32_t)a2);
    goto L_00441824;
L_00441820:
    a0 = s3;
L_00441824:
    t6 = D_SEXT32(heap_frame_load32(frame + 0)); goto L_004417d8;
L_00441828:
    t6 = D_SEXT32(heap_frame_load32(frame + 0));
L_0044182c:
    ;
L_00441830:
    { int taken = ((int64_t)s7 == 0); t6 = D_SEXT32((uint32_t)t5 + (uint32_t)(s1)); if (taken) goto L_00441978; }
    goto L_00441838;
L_00441834:
    t6 = D_SEXT32((uint32_t)t5 + (uint32_t)(s1));
L_00441838:
    t7 = (uint64_t)t6 < (uint64_t)(s6);
L_0044183c:
    { int taken = ((int64_t)t7 != 0); a1 = s5; if (taken) goto L_0044197c; }
    goto L_00441844;
L_00441840:
    a1 = s5;
L_00441844:
    t4 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)12)));
L_00441848:
    a2 = D_SEXT32((uint32_t)s1 + (uint32_t)(-4));
L_0044184c:
    t2 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)8)));
L_00441850:
    s0 = s7;
L_00441854:
    s3 = t6;
L_00441858:
    s1 = D_SEXT32((uint32_t)s7 + (uint32_t)(8));
L_0044185c:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)8), (uint32_t)t2);
L_00441860:
    t7 = (uint64_t)a2 < (uint64_t)(37);
L_00441864:
    { int taken = ((int64_t)t7 == 0); heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)12), (uint32_t)t4); if (taken) goto L_00441964; }
    goto L_0044186c;
L_00441868:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)12), (uint32_t)t4);
L_0044186c:
    t3 = s4;
L_00441870:
    t7 = (uint64_t)a2 < (uint64_t)(20);
L_00441874:
    { int taken = ((int64_t)t7 != 0); t4 = s1; if (taken) goto L_004418d4; }
    goto L_0044187c;
L_00441878:
    t4 = s1;
L_0044187c:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)0)));
L_00441880:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(8));
L_00441884:
    t4 = D_SEXT32((uint32_t)s0 + (uint32_t)(16));
L_00441888:
    t5 = (uint64_t)a2 < (uint64_t)(28);
L_0044188c:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)8), (uint32_t)t7);
L_00441890:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)4)));
L_00441894:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)12), (uint32_t)t6); if (taken) goto L_004418d4; }
    goto L_0044189c;
L_00441898:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)12), (uint32_t)t6);
L_0044189c:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)8)));
L_004418a0:
    t5 = (uint64_t)a2 < (uint64_t)(36);
L_004418a4:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(16));
L_004418a8:
    t4 = D_SEXT32((uint32_t)s0 + (uint32_t)(24));
L_004418ac:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)16), (uint32_t)t7);
L_004418b0:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)12)));
L_004418b4:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)20), (uint32_t)t6); if (taken) goto L_004418d4; }
    goto L_004418bc;
L_004418b8:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)20), (uint32_t)t6);
L_004418bc:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)16)));
L_004418c0:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(24));
L_004418c4:
    t4 = D_SEXT32((uint32_t)s0 + (uint32_t)(32));
L_004418c8:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)24), (uint32_t)t6);
L_004418cc:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)20)));
L_004418d0:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)28), (uint32_t)t7);
L_004418d4:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)0)));
L_004418d8:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)0), (uint32_t)t7);
L_004418dc:
    t3 = D_SEXT32((uint32_t)t3 + (uint32_t)(4));
L_004418e0:
    t6 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)0)));
L_004418e4:
    t4 = D_SEXT32((uint32_t)t4 + (uint32_t)(4));
L_004418e8:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)0), (uint32_t)t6);
L_004418ec:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_004418f0:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_004418f4:
    t5 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)4)));
L_004418f8:
    t3 = D_SEXT32((uint32_t)s3 - (uint32_t)(s6));
L_004418fc:
    t7 = (uint64_t)t3 < (uint64_t)(16);
L_00441900:
    { int taken = ((int64_t)t7 != 0); t7 = (t5 & 1); if (taken) goto L_00441948; }
    goto L_00441908;
L_00441904:
    t7 = (t5 & 1);
L_00441908:
    t6 = D_SEXT32((uint32_t)s0 + (uint32_t)(s6));
L_0044190c:
    t7 = (t7 | s6);
L_00441910:
    t4 = (t3 | 1);
L_00441914:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_00441918:
    t5 = D_SEXT32((uint32_t)t6 + (uint32_t)(t3));
L_0044191c:
    a1 = D_SEXT32((uint32_t)t6 + (uint32_t)(8));
L_00441920:
    a0 = s8;
L_00441924:
    heap_store32((uint32_t)(t6 + (uint64_t)(int64_t)4), (uint32_t)t4);
L_00441928:
    t7 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)4)));
L_0044192c:
    t7 = (t7 | 1);
L_00441930:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t7);
    v0 = heap_0043e170(a0, a1, a2, a3);
    goto L_00441938;
L_00441934:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_00441938:
    a0 = s8;
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_00441940;
L_0044193c:
    a0 = s8;
L_00441940:
    v0 = s1; goto L_004416ac;
L_00441944:
    v0 = s1;
L_00441948:
    t7 = (t7 | s3);
L_0044194c:
    t5 = D_SEXT32((uint32_t)s0 + (uint32_t)(s3));
L_00441950:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_00441954:
    t6 = D_SEXT32(heap_load32((uint32_t)(t5 + (uint64_t)(int64_t)4)));
L_00441958:
    t6 = (t6 | 1);
L_0044195c:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t6); goto L_00441938;
L_00441960:
    heap_store32((uint32_t)(t5 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_00441964:
    a1 = s4;
L_00441968:
    a0 = s1;
    v0 = heap_copy((uint32_t)a0, (uint32_t)a1, (uint32_t)a2);
    goto L_00441970;
L_0044196c:
    a0 = s1;
L_00441970:
    t5 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4))); goto L_004418f8;
L_00441974:
    t5 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_00441978:
    a1 = s5;
L_0044197c:
    a0 = s8;
    v0 = heap_0043ef80(a0, a1, a2, a3);
    goto L_00441984;
L_00441980:
    a0 = s8;
L_00441984:
    { int taken = ((int64_t)v0 != 0); s3 = v0; if (taken) goto L_0044199c; }
    goto L_0044198c;
L_00441988:
    s3 = v0;
L_0044198c:
    a0 = s8;
    v0 = heap_0043fae0(a0, a1, a2, a3);
    goto L_00441994;
L_00441990:
    a0 = s8;
L_00441994:
    v0 = UINT64_C(0); goto L_004416ac;
L_00441998:
    v0 = UINT64_C(0);
L_0044199c:
    t5 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)4)));
L_004419a0:
    t7 = (uint64_t)(int64_t)-2;
L_004419a4:
    s0 = D_SEXT32((uint32_t)v0 + (uint32_t)(-8));
L_004419a8:
    t7 = (t5 & t7);
L_004419ac:
    t7 = D_SEXT32((uint32_t)s2 + (uint32_t)(t7));
L_004419b0:
    { int taken = (s0 != t7); a2 = D_SEXT32((uint32_t)s1 + (uint32_t)(-4)); if (taken) goto L_004419d4; }
    goto L_004419b8;
L_004419b4:
    a2 = D_SEXT32((uint32_t)s1 + (uint32_t)(-4));
L_004419b8:
    t6 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)4)));
L_004419bc:
    t7 = (uint64_t)(int64_t)-4;
L_004419c0:
    t6 = (t6 & t7);
L_004419c4:
    s0 = s2;
L_004419c8:
    s3 = D_SEXT32((uint32_t)s1 + (uint32_t)(t6));
L_004419cc:
    s1 = D_SEXT32((uint32_t)s2 + (uint32_t)(8)); goto L_004418f8;
L_004419d0:
    s1 = D_SEXT32((uint32_t)s2 + (uint32_t)(8));
L_004419d4:
    t7 = (uint64_t)a2 < (uint64_t)(37);
L_004419d8:
    { int taken = ((int64_t)t7 == 0); t3 = s4; if (taken) goto L_00441a78; }
    goto L_004419e0;
L_004419dc:
    t3 = s4;
L_004419e0:
    t7 = (uint64_t)a2 < (uint64_t)(20);
L_004419e4:
    { int taken = ((int64_t)t7 != 0); t4 = v0; if (taken) goto L_00441a44; }
    goto L_004419ec;
L_004419e8:
    t4 = v0;
L_004419ec:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)0)));
L_004419f0:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(8));
L_004419f4:
    t4 = D_SEXT32((uint32_t)v0 + (uint32_t)(8));
L_004419f8:
    t5 = (uint64_t)a2 < (uint64_t)(28);
L_004419fc:
    heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)0), (uint32_t)t7);
L_00441a00:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)4)));
L_00441a04:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)4), (uint32_t)t6); if (taken) goto L_00441a44; }
    goto L_00441a0c;
L_00441a08:
    heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)4), (uint32_t)t6);
L_00441a0c:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)8)));
L_00441a10:
    t5 = (uint64_t)a2 < (uint64_t)(36);
L_00441a14:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(16));
L_00441a18:
    t4 = D_SEXT32((uint32_t)v0 + (uint32_t)(16));
L_00441a1c:
    heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)8), (uint32_t)t7);
L_00441a20:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)12)));
L_00441a24:
    { int taken = ((int64_t)t5 != 0); heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)12), (uint32_t)t6); if (taken) goto L_00441a44; }
    goto L_00441a2c;
L_00441a28:
    heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)12), (uint32_t)t6);
L_00441a2c:
    t6 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)16)));
L_00441a30:
    t3 = D_SEXT32((uint32_t)s4 + (uint32_t)(24));
L_00441a34:
    t4 = D_SEXT32((uint32_t)v0 + (uint32_t)(24));
L_00441a38:
    heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)16), (uint32_t)t6);
L_00441a3c:
    t7 = D_SEXT32(heap_load32((uint32_t)(s4 + (uint64_t)(int64_t)20)));
L_00441a40:
    heap_store32((uint32_t)(v0 + (uint64_t)(int64_t)20), (uint32_t)t7);
L_00441a44:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)0)));
L_00441a48:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)0), (uint32_t)t7);
L_00441a4c:
    t3 = D_SEXT32((uint32_t)t3 + (uint32_t)(4));
L_00441a50:
    t6 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)0)));
L_00441a54:
    t4 = D_SEXT32((uint32_t)t4 + (uint32_t)(4));
L_00441a58:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)0), (uint32_t)t6);
L_00441a5c:
    t7 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_00441a60:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)4), (uint32_t)t7);
L_00441a64:
    a0 = s8;
L_00441a68:
    a1 = s4;
    v0 = heap_0043e170(a0, a1, a2, a3);
    goto L_00441a70;
L_00441a6c:
    a1 = s4;
L_00441a70:
    a0 = s8; goto L_00441808;
L_00441a74:
    a0 = s8;
L_00441a78:
    a0 = v0;
L_00441a7c:
    a1 = s4;
    v0 = heap_copy((uint32_t)a0, (uint32_t)a1, (uint32_t)a2);
    goto L_00441a84;
L_00441a80:
    a1 = s4;
L_00441a84:
    a0 = s8; goto L_00441a68;
L_00441a88:
    a0 = s8;
L_00441a8c:
    t7 = D_SEXT32((uint32_t)t7 + (uint32_t)(s1));
L_00441a90:
    t6 = (uint64_t)t7 < (uint64_t)(s6);
L_00441a94:
    { int taken = ((int64_t)t6 != 0); a2 = D_SEXT32((uint32_t)s1 + (uint32_t)(-4)); if (taken) goto L_00441830; }
    goto L_00441a9c;
L_00441a98:
    a2 = D_SEXT32((uint32_t)s1 + (uint32_t)(-4));
L_00441a9c:
    t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)8)));
L_00441aa0:
    t4 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12)));
L_00441aa4:
    s3 = t7;
L_00441aa8:
    s0 = s7;
L_00441aac:
    s1 = D_SEXT32((uint32_t)s7 + (uint32_t)(8));
L_00441ab0:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)8), (uint32_t)t2);
L_00441ab4:
    t7 = (uint64_t)a2 < (uint64_t)(37);
L_00441ab8:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)12), (uint32_t)t4);
L_00441abc:
    t2 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)8)));
L_00441ac0:
    t4 = D_SEXT32(heap_load32((uint32_t)(s7 + (uint64_t)(int64_t)12)));
L_00441ac4:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)8), (uint32_t)t2); goto L_00441864;
L_00441ac8:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)8), (uint32_t)t2);
L_00441acc:
    t6 = D_SEXT32((uint32_t)t4 + (uint32_t)(s1));
L_00441ad0:
    t7 = (uint64_t)t6 < (uint64_t)(s6);
L_00441ad4:
    if ((int64_t)t7 != 0) { t7 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)4))); goto L_004416e0; }
    goto L_00441adc;
L_00441ad8:
    t7 = D_SEXT32(heap_load32((uint32_t)(s2 + (uint64_t)(int64_t)4)));
L_00441adc:
    t2 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)8)));
L_00441ae0:
    s3 = t6;
L_00441ae4:
    t4 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)12)));
L_00441ae8:
    s1 = D_SEXT32((uint32_t)s2 + (uint32_t)(8));
L_00441aec:
    heap_store32((uint32_t)(t4 + (uint64_t)(int64_t)8), (uint32_t)t2);
L_00441af0:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)12), (uint32_t)t4); goto L_004418f8;
L_00441af4:
    heap_store32((uint32_t)(t2 + (uint64_t)(int64_t)12), (uint32_t)t4);
L_00441af8:
    t4 = UINT64_C(0); goto L_004416dc;
L_00441afc:
    t4 = UINT64_C(0);
L_00441b00:
    t4 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4))); goto L_0044165c;
L_00441b04:
    t4 = D_SEXT32(heap_load32((uint32_t)(t3 + (uint64_t)(int64_t)4)));
L_00441b08:
    s6 = (uint64_t)(int64_t)16; goto L_00441620;
L_00441b0c:
    s6 = (uint64_t)(int64_t)16;
}

/* Retail 00441ef0..00441f40; every instruction and delay slot retained. */
static uint64_t heap_00441ef0(uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3)
{
    uint64_t v0 = 0, t7 = 0, s0 = 0, s1 = 0, ra = 0;
    unsigned char frame[128];
L_00441ef0:
    ; /* native frame replaces EE sp adjustment */
L_00441ef4:
    memcpy(frame + 0, &s0, 8);
L_00441ef8:
    memcpy(frame + 8, &s1, 8);
L_00441efc:
    s0 = D_SEXT32(UINT32_C(0x009B4240));
L_00441f00:
    memcpy(frame + 16, &ra, 8);
L_00441f04:
    s1 = a0;
L_00441f08:
    heap_store32((uint32_t)(s0 + (uint64_t)(int64_t)-30240), (uint32_t)UINT64_C(0));
L_00441f0c:
    a0 = a1;
    v0 = p4pc_ee_heap_sbrk((int32_t)a0);
    goto L_00441f14;
L_00441f10:
    a0 = a1;
L_00441f14:
    t7 = (uint64_t)(int64_t)-1;
L_00441f18:
    if (v0 != t7) { memcpy(&s0, frame + 0, 8); goto L_00441f30; }
    goto L_00441f20;
L_00441f1c:
    memcpy(&s0, frame + 0, 8);
L_00441f20:
    t7 = D_SEXT32(heap_load32((uint32_t)(s0 + (uint64_t)(int64_t)-30240)));
L_00441f24:
    if ((int64_t)t7 != 0) { heap_store32((uint32_t)(s1 + (uint64_t)(int64_t)0), (uint32_t)t7); goto L_00441f2c; }
    goto L_00441f2c;
L_00441f28:
    heap_store32((uint32_t)(s1 + (uint64_t)(int64_t)0), (uint32_t)t7);
L_00441f2c:
    memcpy(&s0, frame + 0, 8);
L_00441f30:
    memcpy(&s1, frame + 8, 8);
L_00441f34:
    memcpy(&ra, frame + 16, 8);
L_00441f38:
    ; /* native frame replaces EE sp adjustment */
    return v0;
L_00441f3c:
    ; /* native frame replaces EE sp adjustment */
}

/* Deterministic memory (docs/p3/bug-classes.md class 22a / 25 / 26; ON by default since 2026-12-07, decision of the lead): every block the game's malloc / realloc hands out is
 * zero-filled over its whole usable size, so a read of heap the game never wrote (the thunder bolts' colour word, the Shuffle Time particles, an effect's particle array) sees
 * zero on every target instead of whatever the block held before. Retail's stale bytes are unreachable anyway (our heap history differs from retail's from the first block), and
 * with zeros the story routes are identical on Linux, win32 and win64 and a correct fix no longer changes a fight by moving the heap's history.
 * P4PC_HEAP_ZERO=0 turns it off (the old behaviour: blocks hold what their last user left; a dev switch for A/B runs). Unset, empty or anything else = on. */
int p4pc_heap_zero_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("P4PC_HEAP_ZERO"); on = !(e != NULL && e[0] == '0'); }
    return on;
}
static uint32_t heap_usable(uint32_t p) { return (heap_load32(p - 4u) & ~3u) - 4u; }
static void heap_zero_from(uint32_t p, uint32_t from) {
    uint32_t usable;
    if (p == 0) return;
    usable = heap_usable(p);
    if (usable > from) memset(P4_G2H(p + from), 0, usable - from);
}

/* heap_0043ef80 (_malloc_r) for a small block, with the same writes, as long as the heap need not grow: a chunk of exactly that size from its bin, the last
 * chunk a split left over, the front of a chunk from a larger bin, or the front of the top chunk. 0 when the heap must grow or the block is large. What it
 * wrote by then is what heap_0043ef80 writes first, so that one goes on from there to the same heap. `usable` is heap_usable of the block. Battle flip 1193
 * allocates 2,409 blocks. With only the first two ways 1,763 small ones went to heap_0043ef80, most of them for the top chunk. */
enum { HEAP_ARENA = 0x00782EC0, HEAP_BINS = HEAP_ARENA + 128, HEAP_LAST_REMAINDER = HEAP_ARENA + 136, HEAP_LOCK_COUNT = HEAP_ARENA + 1240, HEAP_LOCK_STATE = HEAP_ARENA + 1244 };
enum { HEAP_BIN_BLOCKS = HEAP_BINS + 4, HEAP_TOP = HEAP_BINS + 8, BINS_PER_BLOCK = 4, BIN_BYTES = 8, LAST_SMALL_BIN = 63 };
enum { CHUNK_SIZE = 4, CHUNK_FORWARD = 8, CHUNK_BACK = 12, CHUNK_USER = 8, CHUNK_MINIMUM = 16, CHUNK_IN_USE = 1, SMALL_CHUNKS_END = 504 };

static uint32_t heap_chunk_bytes(uint32_t chunk) { return heap_load32(chunk + CHUNK_SIZE) & ~3u; }

static void heap_unlink(uint32_t chunk)
{
    const uint32_t back = heap_load32(chunk + CHUNK_BACK), forward = heap_load32(chunk + CHUNK_FORWARD);
    heap_store32(back + CHUNK_FORWARD, forward);
    heap_store32(forward + CHUNK_BACK, back);
}

static void heap_mark_in_use(uint32_t chunk, uint32_t bytes)
{
    const uint32_t next = chunk + bytes;
    heap_store32(next + CHUNK_SIZE, heap_load32(next + CHUNK_SIZE) | CHUNK_IN_USE);
}

static void heap_split_to_remainder(uint32_t chunk, uint32_t bytes, uint32_t wanted)
{
    const uint32_t rest = chunk + wanted, left = bytes - wanted;
    heap_store32(chunk + CHUNK_SIZE, wanted | CHUNK_IN_USE);
    heap_store32(HEAP_LAST_REMAINDER + CHUNK_FORWARD, rest);
    heap_store32(HEAP_LAST_REMAINDER + CHUNK_BACK, rest);
    heap_store32(rest + CHUNK_FORWARD, HEAP_LAST_REMAINDER);
    heap_store32(rest + CHUNK_BACK, HEAP_LAST_REMAINDER);
    heap_store32(rest + CHUNK_SIZE, left | CHUNK_IN_USE);
    heap_store32(rest + left, left);
}

static void heap_put_in_small_bin(uint32_t chunk, uint32_t bytes)
{
    const uint32_t bin = HEAP_BINS + bytes, first = heap_load32(bin + CHUNK_FORWARD);
    heap_store32(HEAP_BIN_BLOCKS, heap_load32(HEAP_BIN_BLOCKS) | 1u << (bytes / BIN_BYTES / BINS_PER_BLOCK));
    heap_store32(chunk + CHUNK_BACK, bin);
    heap_store32(chunk + CHUNK_FORWARD, first);
    heap_store32(first + CHUNK_BACK, chunk);
    heap_store32(bin + CHUNK_FORWARD, chunk);
}

/* The last chunk of the first bin that is not empty from `index` on, or 0. A block without one loses its bit, as in retail: the only bin of it that is not
 * looked at is the one of the wanted size, which is empty. */
static uint32_t heap_larger_bin_chunk(uint32_t index)
{
    uint32_t blocks = heap_load32(HEAP_BIN_BLOCKS);

    for (uint32_t block = 1u << index / BINS_PER_BLOCK; block != 0 && block <= blocks; block <<= 1) {
        const uint32_t next_index = (index | (BINS_PER_BLOCK - 1)) + 1;
        if (blocks & block) {
            const uint32_t step = index < LAST_SMALL_BIN ? 2 : 1; /* small chunks are multiples of 16 bytes */
            for (; index < next_index; index += step) {
                const uint32_t bin = HEAP_BINS + index * BIN_BYTES, chunk = heap_load32(bin + CHUNK_BACK);
                if (chunk != bin) return chunk;
            }
            blocks &= ~block;
            heap_store32(HEAP_BIN_BLOCKS, blocks);
        }
        index = next_index;
    }
    return 0;
}

static uint32_t heap_malloc_small(uint32_t size, uint32_t *usable)
{
    const uint32_t padded = size + 19u;
    const uint32_t wanted = padded < 31u ? CHUNK_MINIMUM : padded & ~15u;
    if (wanted >= SMALL_CHUNKS_END) return 0;

    const uint32_t bin = HEAP_BINS + wanted;
    uint32_t chunk = heap_load32(bin + CHUNK_BACK);
    if (chunk != bin) {
        heap_unlink(chunk);
        heap_mark_in_use(chunk, wanted);
        goto taken;
    }
    chunk = heap_load32(HEAP_LAST_REMAINDER + CHUNK_FORWARD);
    if (chunk != HEAP_LAST_REMAINDER) {
        const uint32_t bytes = heap_chunk_bytes(chunk);
        if ((int32_t)(bytes - wanted) >= CHUNK_MINIMUM) {
            heap_split_to_remainder(chunk, bytes, wanted);
            goto taken;
        }
        heap_store32(HEAP_LAST_REMAINDER + CHUNK_FORWARD, HEAP_LAST_REMAINDER);
        heap_store32(HEAP_LAST_REMAINDER + CHUNK_BACK, HEAP_LAST_REMAINDER);
        if (bytes == wanted) {
            heap_mark_in_use(chunk, bytes);
            goto taken;
        }
        heap_put_in_small_bin(chunk, bytes);
    }
    /* what a bin from here on holds is at least 16 bytes longer than wanted, so it is always split */
    chunk = heap_larger_bin_chunk(wanted / BIN_BYTES + 2);
    if (chunk != 0) {
        heap_unlink(chunk);
        heap_split_to_remainder(chunk, heap_chunk_bytes(chunk), wanted);
        goto taken;
    }
    chunk = heap_load32(HEAP_TOP);
    const int32_t left = (int32_t)(heap_chunk_bytes(chunk) - wanted);
    if (left < CHUNK_MINIMUM) return 0;
    heap_store32(chunk + CHUNK_SIZE, wanted | CHUNK_IN_USE);
    heap_store32(HEAP_TOP, chunk + wanted);
    heap_store32(chunk + wanted + CHUNK_SIZE, (uint32_t)left | CHUNK_IN_USE);
taken:
    /* what taking and releasing the allocator's lock (heap_0043fa88, heap_0043fae0) leaves behind; the interrupt state ends as it was */
    if (QueryIntrContext() != 1 && heap_load32(HEAP_LOCK_COUNT) == 0) heap_store32(HEAP_LOCK_STATE, 0);
    *usable = wanted - 4u;
    return chunk + CHUNK_USER;
}

uint32_t p4pc_ee_heap_malloc(uint32_t reent, uint32_t size)
{
    uint64_t start = p4pc_prof_span_begin();
    uint32_t usable;
    uint32_t result = heap_malloc_small(size, &usable);
    if (result != 0) {
        if (p4pc_heap_zero_on()) memset(P4_G2H(result), 0, usable);
    } else {
        result = (uint32_t)heap_0043ef80(reent, size, 0, 0);
        if (p4pc_heap_zero_on()) heap_zero_from(result, 0);
    }
    p4pc_prof_span_end(start, "heap.malloc", size, result, reent, NULL);
    return result;
}
void p4pc_ee_heap_free(uint32_t reent, uint32_t pointer)
{
    uint64_t start = p4pc_prof_span_begin();
    (void)heap_0043e170(reent, pointer, 0, 0);
    p4pc_prof_span_end(start, "heap.free", 0, 0, pointer, NULL);
}
uint32_t p4pc_ee_heap_calloc(uint32_t reent, uint32_t count, uint32_t size)
{
    uint64_t start = p4pc_prof_span_begin();
    uint32_t result = (uint32_t)heap_0043c738(reent, count, size, 0);
    p4pc_prof_span_end(start, "heap.calloc", count, result, size, NULL);
    return result;
}
uint32_t p4pc_ee_heap_realloc(uint32_t reent, uint32_t pointer, uint32_t size)
{
    uint64_t start = p4pc_prof_span_begin();
    uint32_t oldUsable = (p4pc_heap_zero_on() && pointer != 0) ? heap_usable(pointer) : 0;
    uint32_t result = (uint32_t)heap_00441580(reent, pointer, size, 0);
    if (p4pc_heap_zero_on()) heap_zero_from(result, oldUsable);
    p4pc_prof_span_end(start, "heap.realloc", size, result, pointer, NULL);
    return result;
}
