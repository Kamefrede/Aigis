/* The memory-card device (src/platform/memcard/ps2_memcard.c) driven the way the game's save code drives it (Kernel/h_memcard.c
 * H_Memcard_StepSave: GetInfo, Search, Mkdir, Create + Write of the data file, icon.ico, icon.sys, each completion collected by
 * CheckAsync; the load: Search + a full Read). Built three ways by managed_pair_host.sh:
 *   control      the base commit's ps2_memcard.c
 *   off          this branch's ps2_memcard.c without P3_MODSAVE_INTERNAL (what every player build is)
 *   on           with P3_MODSAVE_INTERNAL
 * `managed_route_test ordinary ROOT` runs the ordinary sequence and prints the digest of the ordinary card it produced: the three
 * builds (and `on` with no plan, a player plan or safe mode cleared) must print the same line. `managed_route_test managed ROOT`
 * (the `on` build, P4PC_MODS_PROFILE=proof) checks that the game's sequence publishes into the managed namespace only, that the
 * ordinary card is never created, that loads return the verified bytes, and the routing refusals. */
#include "managed_pair.h"
#include "p4pc/hostpath.h"
#include "p4pc/os.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int32_t func_005130e8(int32_t flag);
int32_t func_00513368(void *params, void *extra);
int32_t func_005136f8(int32_t socket, int32_t *status);
int32_t func_005137b8(int32_t socket, const char *name, void *result);
int32_t func_00513968(int32_t socket, const char *name, void *buf, uint32_t offset, uint32_t size);
int32_t func_00513cc8(int32_t socket, const char *name, const void *data, uint32_t offset, uint32_t size);
int32_t func_00513de8(int32_t socket, const char *name);
int32_t func_005140f8(int32_t socket, const char *name);
int32_t func_005141f0(int32_t socket, const char *name);
int32_t func_00514900(int32_t *cmd, int32_t *result);

/* the gate is not linked here: this test stands for a start whose plan the gate armed (managed_route.c asks p3gate_armed) */
int p3gate_armed(void);
int p3gate_armed(void) { return getenv("MRT_GATE_OFF") ? 0 : 1; }

static unsigned g_checks, g_failed;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int32_t done(int32_t issued)
{
    int32_t cmd = 0, result = 0;
    if (issued < 0) return issued;
    if (func_00514900(&cmd, &result) != 1) return (int32_t)0x8101ffff;
    return result;
}
#define FAILCODE(r) ((r) < 0 ? (int)((uint32_t)(r) & 0xffffu) : 0)

static int socket0(void)
{
    int32_t params[3] = {0, 2, 0};
    func_005130e8(0);
    return func_00513368(params, NULL);
}

/* a valid retail image (summary sum, one record, the end tag), icons */
static size_t make_image(uint8_t *p, unsigned seed)
{
    unsigned sum = 0;
    size_t off = 56, len = 4200 - 56 - 8 - 13;
    for (size_t i = 0; i < 4200; i++) p[i] = (uint8_t)(i * 5 + seed * 11);
    p[0] = 1; p[1] = p[2] = p[3] = 0;
    for (size_t i = 4; i < 54; i++) sum = (sum + p[i]) & 255u;
    p[54] = (uint8_t)sum; p[55] = 0;
    p[off] = 1; p[off + 1] = p[off + 2] = p[off + 3] = 0;
    p[off + 4] = (uint8_t)len; p[off + 5] = (uint8_t)(len >> 8); p[off + 6] = p[off + 7] = 0;
    sum = 0;
    for (size_t i = 0; i < len + 8; i++) sum = (sum + p[off + i]) & 255u;
    off += len + 8;
    p[off] = 0; p[off + 1] = 0x20; p[off + 2] = p[off + 3] = 0; p[off + 4] = 1; p[off + 5] = p[off + 6] = p[off + 7] = 0;
    p[off + 8] = (uint8_t)sum;
    memset(p + off + 9, 0xff, 4);
    return off + 13;
}

/* h_memcard.c's save of slot N: returns the completion of the last write (>= 0 = the game says "saved") or the first failure */
static int32_t game_save(int s, unsigned slot, const uint8_t *img, size_t n, const uint8_t *ico, size_t icoN, const uint8_t *sys, size_t sysN)
{
    char folder[64], path[96];
    uint8_t entry[64];
    int32_t status[4] = {0}, r;
    snprintf(folder, sizeof folder, "/BASLUS-21621Save%u", slot);
    if ((r = done(func_005136f8(s, status))) < 0) return r;
    snprintf(path, sizeof path, "%s/BASLUS-21621Save%u", folder, slot);
    done(func_005137b8(s, path, entry));                           /* found -> the overwrite question (answered yes) */
    r = done(func_005140f8(s, folder));
    if (r < 0 && FAILCODE(r) != EEXIST) return r;
    r = done(func_00513de8(s, path));
    if (r < 0 && FAILCODE(r) != EEXIST) return r;
    if ((r = done(func_00513cc8(s, path, img, 0, (uint32_t)n))) < 0) return r;
    snprintf(path, sizeof path, "%s/icon.ico", folder);
    r = done(func_00513de8(s, path));
    if (r < 0 && FAILCODE(r) != EEXIST) return r;
    if ((r = done(func_00513cc8(s, path, ico, 0, (uint32_t)icoN))) < 0) return r;
    snprintf(path, sizeof path, "%s/icon.sys", folder);
    r = done(func_00513de8(s, path));
    if (r < 0 && FAILCODE(r) != EEXIST) return r;
    return done(func_00513cc8(s, path, sys, 0, (uint32_t)sysN));     /* the final poll */
}

static int32_t game_load(int s, unsigned slot, uint8_t *buf, size_t cap)
{
    char path[96];
    uint8_t entry[64];
    uint32_t size;
    int32_t r;
    snprintf(path, sizeof path, "/BASLUS-21621Save%u/BASLUS-21621Save%u", slot, slot);
    if ((r = done(func_005137b8(s, path, entry))) < 0) return r;
    memcpy(&size, entry + 0x10, 4);
    if (size > cap) return -1;
    return done(func_00513968(s, path, buf, 0, size));
}

/* digest of a folder tree (names + bytes, sorted) */
typedef struct Names { char name[64][128]; unsigned n; } Names;
static void collect(const char *name, void *user)
{
    Names *s = user;
    if (!strcmp(name, ".") || !strcmp(name, "..") || s->n >= 64) return;
    snprintf(s->name[s->n++], sizeof s->name[0], "%s", name);
}
static void tree(const char *path, MwWriter *w, uint8_t *buf)
{
    Names s;
    memset(&s, 0, sizeof s);
    p4_os_list_dir(path, collect, &s);
    for (unsigned a = 1; a < s.n; a++)
        for (unsigned b = a; b > 0 && strcmp(s.name[b - 1], s.name[b]) > 0; b--) {
            char t[128];
            memcpy(t, s.name[b - 1], 128); memcpy(s.name[b - 1], s.name[b], 128); memcpy(s.name[b], t, 128);
        }
    for (unsigned i = 0; i < s.n; i++) {
        char c[1200];
        uint8_t h[32];
        snprintf(c, sizeof c, "%s/%s", path, s.name[i]);
        mw_rec_begin(w);
        mw_digest(s.name[i], strlen(s.name[i]), h);
        if (p4_os_is_dir_nofollow(c)) {
            mw_fhash(w, "name", h);
            mw_key(w, "sub");
            mw_seq_begin(w);
            tree(c, w, buf);
            mw_seq_end(w);
        } else {
            FILE *f = p4_os_fopen_rb(c);
            size_t n = f ? fread(buf, 1, 1u << 20, f) : 0;
            uint8_t d[32];
            if (f) fclose(f);
            mw_digest(buf, n, d);
            mw_fhash(w, "data", d);
            mw_fhash(w, "name", h);
        }
        mw_rec_end(w);
    }
}
static void tree_hex(const char *path, char hex[65])
{
    static uint8_t doc[1u << 18], buf[1u << 20];
    MwWriter w;
    size_t len = 0;
    mw_begin(&w, doc, sizeof doc, "test.tree", 1);
    mw_key(&w, "t");
    mw_seq_begin(&w);
    tree(path, &w, buf);
    mw_seq_end(&w);
    if (mw_end(&w, &len)) snprintf(hex, 65, "error");
    else mw_digest_hex(doc, len, hex);
}

static uint8_t g_img[4200], g_img2[4200], g_ico[700], g_sys[964], g_buf[8192];

int main(int argc, char **argv)
{
    char root[1024], card[1100], hex[65];
    size_t n, n2;
    int s;
    if (argc < 3) { fprintf(stderr, "usage: managed_route_test ordinary|managed ROOT\n"); return 2; }
    snprintf(root, sizeof root, "%s", argv[2]);
    p4_os_setenv("P4PC_SAVE_DIR", root, 1);
    n = make_image(g_img, 1);
    n2 = make_image(g_img2, 2);
    for (size_t i = 0; i < sizeof g_ico; i++) g_ico[i] = (uint8_t)(i ^ 0x33);
    for (size_t i = 0; i < sizeof g_sys; i++) g_sys[i] = (uint8_t)(i + 7);
    s = socket0();
    CHECK(s == 0, "socket %d", s);
    snprintf(card, sizeof card, "%s/mc0", root);
    if (!strcmp(argv[1], "ordinary")) {
        int32_t r = game_save(s, 1, g_img, n, g_ico, sizeof g_ico, g_sys, sizeof g_sys);
        CHECK(r >= 0, "ordinary save: %d", (int)r);
        r = game_save(s, 1, g_img2, n2, g_ico, sizeof g_ico, g_sys, sizeof g_sys);       /* the overwrite */
        CHECK(r >= 0, "ordinary overwrite: %d", (int)r);
        r = game_load(s, 1, g_buf, sizeof g_buf);
        CHECK(r == (int32_t)n2 && !memcmp(g_buf, g_img2, n2), "ordinary load: %d", (int)r);
        tree_hex(card, hex);
        printf("ordinary card %s\n", hex);
        tree_hex(root, hex);
        printf("save root %s\n", hex);
    } else {
        char ns[1200];
        int32_t r;
        r = game_save(s, 1, g_img, n, g_ico, sizeof g_ico, g_sys, sizeof g_sys);
        CHECK(r == (int32_t)sizeof g_sys, "managed save: the final poll says %d", (int)r);
        r = game_load(s, 1, g_buf, sizeof g_buf);
        CHECK(r == (int32_t)n && !memcmp(g_buf, g_img, n), "managed load: %d", (int)r);
        r = game_save(s, 1, g_img2, n2, g_ico, sizeof g_ico, g_sys, sizeof g_sys);        /* overwrite: Search finds it, Mkdir EEXIST */
        CHECK(r == (int32_t)sizeof g_sys, "managed overwrite: %d", (int)r);
        r = game_load(s, 1, g_buf, sizeof g_buf);
        CHECK(r == (int32_t)n2 && !memcmp(g_buf, g_img2, n2), "managed load after overwrite: %d", (int)r);
        CHECK(!p4_os_is_dir_nofollow(card), "the ordinary card was created by a managed run");
        snprintf(ns, sizeof ns, "%s/orpheus-managed/v1/proof/mc0/journey-01/current", root);
        CHECK(p4_os_is_file_nofollow(ns), "the managed pair is in the namespace");
        /* refusals: an Answer folder, a write with no save open, a slot with no managed pair */
        r = done(func_005140f8(s, "/BASLUS-21621SaveG0"));
        CHECK(r < 0, "SaveG mkdir refused: %d", (int)r);
        r = done(func_00513cc8(s, "/BASLUS-21621Save2/BASLUS-21621Save2", g_img, 0, (uint32_t)n));
        CHECK(r < 0, "a write with no save open refused: %d", (int)r);
        r = game_load(s, 2, g_buf, sizeof g_buf);
        CHECK(r < 0, "a slot without a managed pair is not found: %d", (int)r);
        /* a save the game abandons half way (killed or declined): the next card open restores the old pair */
        r = done(func_005140f8(s, "/BASLUS-21621Save1"));
        r = done(func_00513de8(s, "/BASLUS-21621Save1/BASLUS-21621Save1"));
        r = done(func_00513cc8(s, "/BASLUS-21621Save1/BASLUS-21621Save1", g_img, 0, (uint32_t)n));
        CHECK(r == (int32_t)n, "the data write of an abandoned save: %d", (int)r);
        s = socket0();                                                                  /* the card is opened again */
        r = game_load(s, 1, g_buf, sizeof g_buf);
        CHECK(r == (int32_t)n2 && !memcmp(g_buf, g_img2, n2), "after an abandoned save the pair is the last published one: %d", (int)r);
        CHECK(!p4_os_is_dir_nofollow(card), "the ordinary card was created by a managed run");
        tree_hex(card, hex);
        printf("managed run: ordinary card %s\n", p4_os_is_dir_nofollow(card) ? hex : "absent");
    }
    printf("managed_route_test %s: %s (%u checks, %u failed)\n", argv[1], g_failed ? "FAIL" : "ok", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
