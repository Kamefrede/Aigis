/* The guest heap uses the retail EE newlib allocator in ee_heap.c. Chunk
 * headers, bins, alignment, splitting, coalescing and reuse use guest words,
 * never host pointer-sized dlmalloc metadata. RW retains its matched chkmem
 * wrapper and original checked-header/backpointer layout above that heap.
 *
 * overrides/00100230.c supplies the mapped EE arena. Only the sbrk syscall
 * boundary is modeled here; all allocator decisions are the original code. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/os.h"
#include "p4pc/gmem.h"
#include "p4pc/platform.h"
#include "p4pc/ps2_libc.h"
#include "ee_heap.h"

static uint32_t heap_base, heap_end;
static P4HeapObserver heap_observers[2];
static int dbg_on(void);
static void pa_reserve(size_t capacity);
int p4pc_heap_observer_add(P4HeapObserver observer)
{
    for (int i=0;i<2;++i) if (heap_observers[i]==observer) return 0;
    for (int i=0;i<2;++i) if (!heap_observers[i]) { heap_observers[i]=observer; return 0; }
    return -1;
}
int p4pc_heap_observer_remove(P4HeapObserver observer)
{
    for (int i=0;i<2;++i) if (heap_observers[i]==observer) { heap_observers[i]=NULL; return 0; }
    return -1;
}
static void heap_observe(const void *p, size_t size)
{
    for (int i=0;i<2;++i) if (heap_observers[i]) heap_observers[i](p,size);
}

int32_t p4pc_heap_init(void *base, size_t capacity) {
    if (heap_end != 0) return -1;
    heap_base = P4_H2G(base);
    heap_end = heap_base + (uint32_t)capacity;
    pa_reserve(capacity);
    P4_G32(0x0077f494u) = heap_base;
    /* Original av_[0..257] initializer: 128 self-linked bins and top. */
    P4_G32(0x00782f40u) = P4_G32(0x00782f44u) = 0;
    for (uint32_t i = 0; i < 128; ++i) {
        uint32_t bin = 0x00782f40u + 8u * i;
        P4_G32(bin + 8u) = P4_G32(bin + 12u) = bin;
    }
    memset(P4_G2H(0x00783348u), 0, 0x58);
    P4_G32(0x00783348u) = 0x20000u; /* trim threshold */
    P4_G32(0x00783358u) = UINT32_MAX; /* no sbrk region yet */
    return 0;
}

int p4pc_heap_guest_span(uint32_t *begin, uint32_t *end) {
    if (begin == NULL || end == NULL || heap_base == 0 || heap_end <= heap_base)
        return -1;
    *begin = heap_base;
    *end = heap_end;
    return 0;
}

static uint32_t heap_reent(void) {
    if (heap_end == 0) {
        fprintf(stderr, "p4pc: heap used before p4pc_heap_init\n");
        abort();
    }
    return P4_G32(0x00782F30u);
}

/* Retail 00421ee0: old break is returned, addition is EE-width, only the
 * syscall-reported upper heap boundary is compared, and ENOMEM is guest errno. */
uint64_t p4pc_ee_heap_sbrk(int32_t increment) {
    static int trace = -1;
    uint32_t old = P4_G32(0x0077f494u);
    uint32_t next = old + (uint32_t)increment;
    if (trace < 0) trace = getenv("P4PC_HEAP_TRACE") != NULL;
    if (trace) fprintf(stderr, "p4pc heap: sbrk(%d) at %08x (limit %08x)%s\n", (int)increment, (unsigned)old, (unsigned)heap_end, next > heap_end ? " FAILS" : "");
    if (next > heap_end) {
        P4_G32(heap_reent()) = 12;
        return UINT64_MAX;
    }
    P4_G32(0x0077f494u) = next;
    return (uint64_t)(int64_t)(int32_t)old;
}

/* P4PC_HEAP_PAD=<bytes> (dev, the differential-build hunt of docs/p3/bug-classes.md class 22): one block of that size is taken from the EE heap before the first real allocation and never freed, so every
 * later block sits that many bytes higher: a game that behaves differently has a result that depends on where a block is (an address compared or hashed, an alignment, a neighbour that an overflow
 * or a write after free reaches). Off unless the variable is set. */
static void heap_pad_once(void) {
    static int done;
    if (!done) {
        const char *e = getenv("P4PC_HEAP_PAD");
        done = 1;
        if (e != NULL && *e != '\0') {
            size_t n = (size_t)strtoul(e, NULL, 0);
            if (n != 0) (void)p4pc_ee_heap_malloc(heap_reent(), (uint32_t)n);
        }
    }
}

static inline __attribute__((always_inline)) void *heap_raw_malloc(size_t size) {
    heap_pad_once();
    return P4_G2H(p4pc_ee_heap_malloc(heap_reent(), (uint32_t)size));
}

static void heap_raw_free(void *pointer) {
    p4pc_ee_heap_free(heap_reent(), P4_H2G(pointer));
}

/* The port arena (P4PC_PORT_ARENA=<MB>, dev switch; docs/p3/bug-classes.md class 25). The port's own allocations (p4pc_heap_*: the raster pixel buffers of p4gl_raster.c, the ADXF / ROFS
 * handles, the movie's frame, the strtod bignum) come from the retail newlib heap of ee_heap.c, so their count, sizes, order and the bytes they leave behind when freed are part of the
 * guest heap's history, and the game's own mallocs read that history back as "uninitialised" memory (class 22a: the Shuffle Time ground particles, an effect's particle array).
 * Those sizes and contents depend on the build (a struct with host pointers is 36 bytes on i386 and 40 on x86-64; the bytes a raster conversion leaves differ), so two builds that
 * play the same game part ways at the first game malloc that lands on such a block. With the switch the port's blocks live in a region carved off the top of the heap's capacity
 * (it is still PS2 RAM: DMA tags, `& 0x0fffffff` masks and the dumps see ordinary addresses) and a small first-fit allocator of its own manages it, so the guest heap sees the
 * game's allocations only: the same sequence, sizes and bytes on every target. A request the arena cannot take (too big, full) goes to the guest heap as before and is counted
 * (P4PC_PORT_ARENA_LOG=1 prints the peak and the fallbacks). Blocks are 64-byte aligned (16-byte header in front), zero-filled when handed out. Off (unset or 0): unchanged. */
#define PA_DEFAULT_MB 0u                     /* the arena's size when P4PC_PORT_ARENA is unset (0: off) */
typedef struct pa_hdr { uint32_t size, prev, used, magic; } pa_hdr;   /* size: this block in bytes (header included, a multiple of 64); prev: the block before it, 0 for the first */
enum { PA_ALIGN = 64, PA_HDR = 16, PA_MAGIC = 0xA11CA7EDu };
static uint32_t pa_base, pa_size, pa_first, pa_end, pa_live, pa_peak, pa_peak_logged, pa_fallbacks, pa_fallback_bytes;
static int pa_log;

static pa_hdr *pa_at(uint32_t guest) { return (pa_hdr *)P4_G2H(guest); }

static void pa_reserve(size_t capacity) {
    const char *e = getenv("P4PC_PORT_ARENA");
    unsigned long mb = (e != NULL && *e != '\0') ? strtoul(e, NULL, 0) : PA_DEFAULT_MB;
    uint32_t size, usable;

    pa_log = getenv("P4PC_PORT_ARENA_LOG") != NULL;
    if (mb == 0 || dbg_on()) return;
    size = (uint32_t)(mb << 20);
    if (size >= capacity / 2) {
        fprintf(stderr, "p4pc: P4PC_PORT_ARENA=%lu MB is more than half of the heap (%lu MB): ignored\n", mb, (unsigned long)(capacity >> 20));
        return;
    }
    heap_end -= size;
    pa_base = heap_end;
    pa_size = size;
    pa_first = pa_base + (PA_ALIGN - PA_HDR);                       /* the first payload is 64-byte aligned */
    usable = (size - (PA_ALIGN - PA_HDR)) & ~(uint32_t)(PA_ALIGN - 1);
    pa_end = pa_first + usable;
    memset(P4_G2H(pa_base), 0, size);
    pa_at(pa_first)->size = usable;
    pa_at(pa_first)->prev = 0;
    pa_at(pa_first)->used = 0;
    pa_at(pa_first)->magic = PA_MAGIC;
    fprintf(stderr, "p4pc: port arena %lu MB at %08x..%08x (the guest heap ends at %08x)\n", mb, (unsigned)pa_base, (unsigned)(pa_base + size), (unsigned)heap_end);
}

static int pa_owns(const void *p) {
    uint32_t g;
    if (pa_size == 0 || p == NULL) return 0;
    g = P4_H2G(p);
    return g >= pa_first + PA_HDR && g < pa_end;
}

static void *pa_alloc(size_t n) {
    uint32_t need, at;

    if (pa_size == 0 || n > pa_size) return NULL;
    need = ((uint32_t)n + PA_HDR + PA_ALIGN - 1) & ~(uint32_t)(PA_ALIGN - 1);
    for (at = pa_first; at < pa_end; at += pa_at(at)->size) {
        pa_hdr *h = pa_at(at);

        if (!h->used && h->size >= need) {
            if (h->size - need >= PA_ALIGN) {                      /* split: the rest stays free */
                pa_hdr *rest = pa_at(at + need);
                rest->size = h->size - need;
                rest->prev = need;
                rest->used = 0;
                rest->magic = PA_MAGIC;
                if (at + h->size < pa_end) pa_at(at + h->size)->prev = rest->size;
                h->size = need;
            }
            h->used = 1;
            pa_live += h->size;
            if (pa_live > pa_peak) {
                pa_peak = pa_live;
                if (pa_log && pa_peak >= pa_peak_logged + (512u << 10)) {
                    pa_peak_logged = pa_peak;
                    fprintf(stderr, "p4pc: port arena peak %u KB of %u KB (fallbacks %u, %u KB)\n", (unsigned)(pa_peak >> 10), (unsigned)(pa_size >> 10), (unsigned)pa_fallbacks, (unsigned)(pa_fallback_bytes >> 10));
                }
            }
            memset((uint8_t *)h + PA_HDR, 0, h->size - PA_HDR);
            return (uint8_t *)h + PA_HDR;
        }
    }
    return NULL;
}

static void pa_note_fallback(size_t n) {
    pa_fallbacks++;
    pa_fallback_bytes += (uint32_t)n;
    if (pa_log) fprintf(stderr, "p4pc: port arena cannot take %lu bytes (live %u KB of %u KB): guest heap (fallback %u)\n", (unsigned long)n, (unsigned)(pa_live >> 10), (unsigned)(pa_size >> 10), (unsigned)pa_fallbacks);
}

static size_t pa_payload(const void *p) { return ((const pa_hdr *)((const uint8_t *)p - PA_HDR))->size - PA_HDR; }

static void pa_free(void *p) {
    uint32_t at = P4_H2G(p) - PA_HDR;
    pa_hdr *h = pa_at(at);
    uint32_t next;

    if (h->magic != PA_MAGIC || !h->used) {
        fprintf(stderr, "p4pc: port arena: bad free of %08x (magic %08x used %u)\n", (unsigned)P4_H2G(p), (unsigned)h->magic, (unsigned)h->used);
        return;
    }
    heap_observe(p, pa_payload(p));
    pa_live -= h->size;
    h->used = 0;
    next = at + h->size;
    if (next < pa_end && !pa_at(next)->used) {                     /* coalesce with the block after */
        h->size += pa_at(next)->size;
        pa_at(next)->magic = 0;
        if (at + h->size < pa_end) pa_at(at + h->size)->prev = h->size;
    }
    if (h->prev != 0 && !pa_at(at - h->prev)->used) {              /* and with the one before */
        pa_hdr *before = pa_at(at - h->prev);
        before->size += h->size;
        h->magic = 0;
        if (at - h->prev + before->size < pa_end) pa_at(at - h->prev + before->size)->prev = before->size;
    }
}

/* P4PC_HEAP_CHECK=1: an explicitly perturbing debugging layer over the retail heap. Every block gets a 48-byte header (magic, size, the three
 * return addresses that allocated it, links) and a 16-byte tail guard, both pattern-filled; a freed block is poisoned
 * and kept in a quarantine of 8192 blocks before its memory is really freed. Every block is verified when it is freed
 * and the whole list once per presented frame (p4pc_heap_verify, called from the flip): a header or guard that was
 * written, or a freed block written to (a use after free), is reported with its address, size and allocation sites
 * (resolve them with gdb `info symbol`) and the program aborts. P4PC_HEAP_CHECK=2 also fills new blocks with 0xCD.
 * P4PC_HEAP_CHECK=3 also makes the whole pages of a freed block of 4 KB or more inaccessible while it is quarantined, so
 * the first stale read or write of such a block faults at the user (the gdb report names it); smaller blocks stay poisoned. */

/* The debug header holds host pointers (return addresses, links): 48 bytes on i386, 80 on a 64-bit host. */
enum { HDR = sizeof(void *) == 4 ? 48 : 80, GUARD = 16, QUARANTINE = 8192 };
typedef struct hdr {
    uint32_t magic, size;
    void *site[3];
    struct hdr *prev, *next;
    uint32_t state, protected_pages; /* bit 0, mode 3: the block's whole pages are PROT_NONE while quarantined; bit 1: its tail overflow was reported, bit 2: its write after free was (P4PC_HEAP_CHECK_CONTINUE) */
    void *freed_by[3]; /* the callers of the free that poisoned the block (frame-pointer walk) */
} hdr;

_Static_assert(sizeof(hdr) <= HDR, "header fits");
static int dbg_mode = -1;
static hdr *dbg_all;
static hdr *quarantine[QUARANTINE];
static unsigned qhead, qcount;
static size_t qbytes;
#define QUARANTINE_BYTES (2u << 20)

int p4pc_heap_guest_host_overlap(uint32_t address, size_t size) {
    if (size == 0 || dbg_mode <= 0) return 0;
    if (size > UINT64_C(0x100000000) - address) return 1;
    uint64_t end = (uint64_t)address + size;
    for (const hdr *h = dbg_all; h != NULL; h = h->next) {
        uint64_t begin = P4_H2G(h);
        uint64_t payload = begin + HDR;
        uint64_t tail = payload + h->size;
        if ((address < payload && begin < end) ||
            (address < tail + GUARD && tail < end) ||
            (h->state == 1 && address < tail && payload < end))
            return 1;
    }
    return 0;
}

static int dbg_on(void) {
    if (dbg_mode < 0) {
        const char *e = getenv("P4PC_HEAP_CHECK");
        dbg_mode = (e != NULL && *e != '\0') ? atoi(e) : 0;
        if (dbg_mode) {
            fprintf(stderr, "p4pc: heap check on (mode %d)\n", dbg_mode);
        }
    }
    return dbg_mode;
}

static int dbg_continue = -1;
static unsigned dbg_reports;

/* P4PC_HEAP_CHECK_CONTINUE=1 (dev, the differential-build hunt of docs/p3/bug-classes.md class 22): a finding is reported (block, size, allocation and free sites, the bytes that were written) and the guard /
 * poison is restored; the run goes on, so one run lists every overflow and every write after free instead of stopping at the first. */
static int dbg_continuing(void) {
    if (dbg_continue < 0) {
        const char *e = getenv("P4PC_HEAP_CHECK_CONTINUE");
        dbg_continue = (e != NULL && *e != '\0' && *e != '0');
    }
    return dbg_continue;
}

static void dbg_fail(const hdr *h, const char *what) {
    fprintf(stderr, "p4pc: HEAP CORRUPTION: %s: block %p size %u allocated by %p %p %p (state %u)\n", what,
            (const void *)((const uint8_t *)h + HDR), h->size, h->site[0], h->site[1], h->site[2], h->state);
    if (h->state == 1) {
        fprintf(stderr, "p4pc: freed by %p %p %p\n", h->freed_by[0], h->freed_by[1], h->freed_by[2]);
    }
    fflush(stderr);
    if (dbg_continuing() && h->magic == 0xC0FFEE01u && ++dbg_reports < 5000) {
        return;
    }
    abort();
}

static void dbg_check(const hdr *h) {
    const uint8_t *raw = (const uint8_t *)h, *user = raw + HDR;
    uint32_t i;

    if (h->magic != 0xC0FFEE01u) {
        dbg_fail(h, "header magic");
    }
    for (i = sizeof(hdr); i < HDR; i++) {
        if (raw[i] != 0xA5) {
            dbg_fail(h, "header padding written");
        }
    }
    for (i = 0; i < GUARD && !(h->protected_pages & 2u); i++) {
        if (user[h->size + i] != 0xA5) {
            fprintf(stderr, "p4pc: guard bytes after the block (offsets %u..%u from its start):", h->size, h->size + GUARD - 1);
            for (uint32_t k = 0; k < GUARD; k++) {
                fprintf(stderr, " %02x", user[h->size + k]);
            }
            fprintf(stderr, "\n");
            dbg_fail(h, "tail guard written (overflow)");
            ((hdr *)h)->protected_pages |= 2u;      /* only reached with P4PC_HEAP_CHECK_CONTINUE: reported once, the bytes stay (the game reads them back) */
            break;
        }
    }
    if (h->state == 1 && !(h->protected_pages & 5u)) {
        for (i = 0; i < h->size; i++) {
            if (user[i] != 0xDD) {
                fprintf(stderr, "p4pc: first stale write at block offset %u (%02x), block holds:", i, user[i]);
                for (uint32_t k = 0; k < 16 && i + k < h->size; k++) {
                    fprintf(stderr, " %02x", user[i + k]);
                }
                fprintf(stderr, "\n");
                dbg_fail(h, "freed block written (use after free)");
                ((hdr *)h)->protected_pages |= 4u;               /* only reached with P4PC_HEAP_CHECK_CONTINUE: reported once, the bytes stay */
                break;
            }
        }
    }
}

static void dbg_link(hdr *h) {
    h->prev = NULL;
    h->next = dbg_all;
    if (dbg_all != NULL) {
        dbg_all->prev = h;
    }
    dbg_all = h;
}

static void dbg_unlink(hdr *h) {
    if (h->prev != NULL) {
        h->prev->next = h->next;
    } else {
        dbg_all = h->next;
    }
    if (h->next != NULL) {
        h->next->prev = h->prev;
    }
}

void p4pc_heap_verify(void) {
    hdr *h;

    if (dbg_on()) {
        for (h = dbg_all; h != NULL; h = h->next) {
            dbg_check(h);
        }
    }
}

static void *dbg_malloc(size_t n, void *s0, void *s1, void *s2) {
    static unsigned count;

    if ((++count & 31) == 0) {
        p4pc_heap_verify();                           /* narrows a corruption to a few allocations */
    }
    uint8_t *raw = heap_raw_malloc(HDR + n + GUARD);
    hdr *h = (hdr *)raw;

    if (raw == NULL) {
        {
            fprintf(stderr, "p4pc: heap check: allocation of %lu bytes failed (caller %p): footprint %lu\n", (unsigned long)n, s0,
                    (unsigned long)(P4_G32(0x0077f494u) - heap_base));
        }
        return NULL;
    }
    memset(raw, 0xA5, HDR);                       /* leave fresh payload bytes as the retail heap supplied them */
    memset(raw + HDR + n, 0xA5, GUARD);
    h->magic = 0xC0FFEE01u;
    h->size = (uint32_t)n;
    h->site[0] = s0;
    h->site[1] = s1;
    h->site[2] = s2;
    h->state = 0;
    h->protected_pages = 0;
    dbg_link(h);
    if (dbg_mode >= 2) {
        memset(raw + HDR, 0xCD, n);
    }
    return raw + HDR;
}

static void dbg_free(void *p, void *ra) {
    hdr *h;
    void **fp = (void **)__builtin_frame_address(0);
    unsigned k;

    if (p == NULL) {
        return;
    }
    h = (hdr *)((uint8_t *)p - HDR);
    if (h->state == 1) {
        dbg_fail(h, "double free");
    }
    dbg_check(h);
    h->state = 1;
    h->freed_by[0] = ra;                         /* func_00520748's caller, then the frames above it while the chain is sane */
    h->freed_by[1] = h->freed_by[2] = NULL;
    for (k = 1; k < 3; k++) {
        void **next = (void **)fp[0];

        if (next <= fp || (uintptr_t)next - (uintptr_t)fp > (1u << 20) || ((uintptr_t)next & 3) != 0) {
            break;
        }
        fp = next;
        h->freed_by[k] = fp[1];
    }
    memset(p, 0xDD, h->size);
    if (dbg_mode >= 3 && h->size >= 4096) {
        h->protected_pages |= p4_os_protect_pages(p, h->size, 0) == 0;
    }
    quarantine[(qhead + qcount++) % QUARANTINE] = h;
    qbytes += h->size + HDR + GUARD;
    while (qcount == QUARANTINE || qbytes > QUARANTINE_BYTES) {      /* release the oldest, verified, as fresh memory */
        hdr *old = quarantine[qhead];
        if (old->protected_pages & 1u) {
            p4_os_protect_pages((uint8_t *)old + HDR, old->size, 1);
            old->protected_pages &= ~1u;
        }
        dbg_check(old);
        dbg_unlink(old);
        qbytes -= old->size + HDR + GUARD;
        qhead = (qhead + 1) % QUARANTINE;
        qcount--;
        memset((uint8_t *)old + HDR, 0, old->size);
        heap_raw_free(old);
    }
}

static inline __attribute__((always_inline)) void *p4_malloc(size_t n) {
    return dbg_on() ? dbg_malloc(n, __builtin_return_address(0), 0, 0)
                    : heap_raw_malloc(n);
}

/* Attribution is host-only metadata. Forget before poisoning/protecting/freeing
 * bytes; never change the EE allocator's chunk headers or allocation choices. */
static void forget_content_allocation(void *p)
{
    if ((heap_observers[0] || heap_observers[1]) && p && !pa_owns(p)) {
        if (dbg_on()) {
            hdr *h=(hdr *)((uint8_t *)p-HDR);
            heap_observe(p,h->size);
        } else {
            /* Retail free 0043e194 reads chunk size at user-4. The next
             * chunk's prev_size word is usable while this chunk is live. */
            uint32_t size=P4_G32(P4_H2G(p)-4u)&~3u;
            if (size>=8u) heap_observe(p,size-4u);
        }
    }
}

static inline __attribute__((always_inline)) void p4_free(void *p) {
    if (pa_owns(p)) {                                  /* a port block (p4pc_heap_*) that the game frees */
        pa_free(p);
        return;
    }
    forget_content_allocation(p);
    if (dbg_on()) {
        dbg_free(p, __builtin_return_address(0));
    } else {
        heap_raw_free(p);
    }
}

static inline __attribute__((always_inline)) void *p4_realloc(void *p, size_t n) {
    void *q;
    if (pa_owns(p)) {                                  /* a port block that the game reallocates: the new block is the game's */
        size_t keep = pa_payload(p);
        q = p4_malloc(n);
        if (q != NULL) {
            memcpy(q, p, keep < n ? keep : n);
            pa_free(p);
        }
        return q;
    }
    forget_content_allocation(p);
    heap_pad_once();

    if (!dbg_on()) {
        return P4_G2H(p4pc_ee_heap_realloc(heap_reent(), P4_H2G(p), (uint32_t)n));
    }
    if (p == NULL) {
        return p4_malloc(n);
    }
    q = dbg_malloc(n, __builtin_return_address(0), 0, 0);
    if (q != NULL) {
        uint32_t old = ((hdr *)((uint8_t *)p - HDR))->size;
        memcpy(q, p, old < n ? old : n);
        dbg_free(p, __builtin_return_address(0));
    }
    return q;
}

static inline __attribute__((always_inline)) void *p4_calloc(size_t count, size_t size) {
    heap_pad_once();
    if (!dbg_on())
        return P4_G2H(p4pc_ee_heap_calloc(heap_reent(), (uint32_t)count, (uint32_t)size));
    void *p = p4_malloc(count * size);

    if (p != NULL) {
        memset(p, 0, count * size);
    }
    return p;
}

/* malloc(n): returns the block, or 0. */
uint8_t *func_00520728(int32_t n) {
    return p4_malloc((size_t)(uint32_t)n);
}

/* free(p). */
void func_00520748(uint8_t *p) {
    p4_free(p);
}
/* 0043c710 -> 0043c738: mult a1,a1,a2 at 0043c748 passes the low
 * 32-bit product to _malloc_r, not a host-size_t product or checked multiply.
 * The raw core also clears the original chunk's usable bytes, including padding. */
void *func_0051e150(uint32_t count, uint32_t size) {
    return p4_calloc(1, (uint32_t)(count * size));
}

/* 00441558 forwards (active reent, pointer, 32-bit size) to 00441580.
 * A null pointer allocates; zero size retains a minimum allocation rather
 * than implicitly freeing it (004415b4..00441620). */
void *func_00522f98(void *pointer, uint32_t size) {
    return p4_realloc(pointer, size);
}


/* Native adapters that explicitly need guest-visible storage, not the host heap. */
void *p4pc_heap_realloc(void *p, size_t n) {
    if (pa_size != 0) {
        void *q;

        if (p == NULL || pa_owns(p)) {
            q = pa_alloc(n);
            if (q != NULL) {
                if (p != NULL) {
                    size_t keep = pa_payload(p);
                    memcpy(q, p, keep < n ? keep : n);
                    pa_free(p);
                }
                return q;
            }
            pa_note_fallback(n);
            if (p != NULL) {                           /* the block outgrew the arena: it moves to the guest heap */
                size_t keep = pa_payload(p);
                q = p4_malloc(n);
                if (q != NULL) {
                    memcpy(q, p, keep < n ? keep : n);
                    pa_free(p);
                }
                return q;
            }
        }
    }
    return p4_realloc(p, n);
}

void *p4pc_heap_calloc(size_t count, size_t size) {
    if (pa_size != 0) {
        uint64_t bytes = (uint64_t)(uint32_t)count * (uint32_t)size;   /* the EE's 32-bit product, as func_0051e150 */
        void *q = bytes <= UINT32_MAX ? pa_alloc((size_t)bytes) : NULL;

        if (q != NULL) return q;
        pa_note_fallback((size_t)bytes);
    }
    return p4_calloc(count, size);
}

void *p4pc_heap_malloc(size_t n) {
    if (pa_size != 0) {
        void *q = pa_alloc(n);

        if (q != NULL) return q;
        pa_note_fallback(n);
    }
    return p4_malloc(n);
}

void p4pc_heap_free(void *p) {
    p4_free(p);
}

/* _malloc_r(reent, n). */
uint8_t *func_005209c0(void *reent, int32_t n) {
    heap_pad_once();
    return dbg_on() ? p4_malloc((uint32_t)n)
                    : P4_G2H(p4pc_ee_heap_malloc(P4_H2G(reent), (uint32_t)n));
}

/* _free_r(reent, p). */
void func_0051fbb0(void *reent, uint8_t *p) {
    if (dbg_on() || pa_owns(p)) p4_free(p);
    else {
        forget_content_allocation(p);
        p4pc_ee_heap_free(P4_H2G(reent), P4_H2G(p));
    }
}

#ifdef P3_HEAP_FILL
/* Dev only (docs/p3/bug-classes.md class 22, the differential-build hunt): the decomp's own allocator, H_Malloc / H_Free (`Kernel/h_malloc.c`: a first-fit table over a block of guest RAM that
 * nothing clears), fills fresh blocks with a byte and poisons freed ones, so that a read of memory the game never wrote (or wrote and freed) shows as a divergence between a run with the
 * byte and a run with another. Built with -DP3_HEAP_FILL=1 and `-Wl,--wrap=H_Malloc,--wrap=H_Free` (rbuild.sh --cmake "-DCMAKE_C_FLAGS=-DP3_HEAP_FILL=1 -DCMAKE_EXE_LINKER_FLAGS=..."); off at run
 * time unless P4PC_HMALLOC_FILL=<byte> (fresh blocks) and / or P4PC_HMALLOC_POISON=<byte> (freed blocks) is set. The libc heap (RwMalloc) has P4PC_HEAP_CHECK=2 above. */
extern void *__real_H_Malloc(size_t size);
extern void __real_H_Free(void *memory);
extern struct HHeapAllocDev { void *memory; uint32_t size; } *gHeapAllocs;
extern uint32_t gHeapAllocSlotCount;

static int hmalloc_env(const char *name) {
    const char *e = getenv(name);
    return (e != NULL && *e != '\0') ? (int)(strtol(e, NULL, 0) & 0xff) : -1;
}

void *__wrap_H_Malloc(size_t size) {
    static int fill = -2;
    void *memory = __real_H_Malloc(size);
    if (fill == -2) fill = hmalloc_env("P4PC_HMALLOC_FILL");
    if (fill >= 0 && memory != NULL) memset(memory, fill, (size + 0xf) & ~(size_t)0xf);
    return memory;
}

void __wrap_H_Free(void *memory) {
    static int poison = -2;
    if (poison == -2) poison = hmalloc_env("P4PC_HMALLOC_POISON");
    if (poison >= 0 && memory != NULL) {
        for (uint32_t i = 0; i < gHeapAllocSlotCount; i++) {
            if (gHeapAllocs[i].memory == memory && gHeapAllocs[i].size != 0) {
                memset(memory, poison, gHeapAllocs[i].size);
                break;
            }
        }
    }
    __real_H_Free(memory);
}
#endif
