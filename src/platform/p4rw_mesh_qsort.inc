/* Retail's qsort (func_005225f8, decomp/src/libc_core.c: Bentley and McIlroy's) step for step on 32-bit words, for
 * p4rw_mesh_sort.c. Before including, define QSORT_NAME(part) to name the functions and QSORT_CMP(a, b) to compare two words the
 * way retail's comparator compares the elements they stand for. */

static inline void QSORT_NAME(swap)(uint32_t *a, uint32_t *b)
{
    const uint32_t t = *a;
    *a = *b;
    *b = t;
}

static void QSORT_NAME(swap_run)(uint32_t *a, uint32_t *b, ptrdiff_t n)
{
    while (n-- > 0)
        QSORT_NAME(swap)(a++, b++);
}

static inline uint32_t *QSORT_NAME(med3)(uint32_t *a, uint32_t *b, uint32_t *c)
{
    return QSORT_CMP(*a, *b) < 0
        ? (QSORT_CMP(*b, *c) < 0 ? b : (QSORT_CMP(*a, *c) < 0 ? c : a))
        : (QSORT_CMP(*b, *c) > 0 ? b : (QSORT_CMP(*a, *c) < 0 ? a : c));
}

static void QSORT_NAME(insertion_sort)(uint32_t *a, uint32_t n)
{
    uint32_t *pm, *pl;
    for (pm = a + 1; pm < a + n; pm++)
        for (pl = pm; pl > a && QSORT_CMP(pl[-1], *pl) > 0; pl--)
            QSORT_NAME(swap)(pl, pl - 1);
}

static void QSORT_NAME(sort)(uint32_t *a, uint32_t n)
{
    uint32_t *pa, *pb, *pc, *pd, *pl, *pm, *pn;
    int swapped;
    ptrdiff_t r;
    uint32_t d;

    for (;;) {
        if (n < 7) {
            QSORT_NAME(insertion_sort)(a, n);
            return;
        }
        pm = a + (n >> 1);
        if (n > 7) {
            pl = a;
            pn = a + (n - 1);
            if (n > 40) {
                d = n >> 3;
                pl = QSORT_NAME(med3)(pl, pl + d, pl + 2 * d);
                pm = QSORT_NAME(med3)(pm - d, pm, pm + d);
                pn = QSORT_NAME(med3)(pn - 2 * d, pn - d, pn);
            }
            pm = QSORT_NAME(med3)(pl, pm, pn);
        }
        QSORT_NAME(swap)(a, pm);
        pa = pb = a + 1;
        pc = pd = a + (n - 1);
        swapped = 0;
        for (;;) {
            int c;
            while (pb <= pc && (c = QSORT_CMP(*pb, *a)) <= 0) {
                if (c == 0) {
                    swapped = 1;
                    QSORT_NAME(swap)(pa, pb);
                    pa++;
                }
                pb++;
            }
            while (pb <= pc && (c = QSORT_CMP(*pc, *a)) >= 0) {
                if (c == 0) {
                    swapped = 1;
                    QSORT_NAME(swap)(pc, pd);
                    pd--;
                }
                pc--;
            }
            if (pb > pc)
                break;
            QSORT_NAME(swap)(pb, pc);
            swapped = 1;
            pb++;
            pc--;
        }
        if (!swapped) {
            QSORT_NAME(insertion_sort)(a, n);
            return;
        }
        pn = a + n;
        r = pa - a < pb - pa ? pa - a : pb - pa;
        QSORT_NAME(swap_run)(a, pb - r, r);
        r = pd - pc < pn - pd - 1 ? pd - pc : pn - pd - 1;
        QSORT_NAME(swap_run)(pb, pn - r, r);
        r = pb - pa;
        if (r > 1)
            QSORT_NAME(sort)(a, (uint32_t)r);
        r = pd - pc;
        if (r <= 1)
            return;
        a = pn - r;
        n = (uint32_t)r;
    }
}

#undef QSORT_NAME
#undef QSORT_CMP
