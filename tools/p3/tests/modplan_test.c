/* The launch planner's tests (src/platform/mod/modplan.c): the corpus of tools/p3/tests/modplan/ (every .plan file: positive and negative cases, each
 * with its `expect` line), every case again under permutations of the order its sources and files were found in (the plan and the refusal
 * must not change), and unit checks of the canonical key, the hashes and the lock. A case with a `<name>.golden` next to it must also give that
 * canonical plan byte for byte (the data cases: golden inputs -> golden plans; MODPLAN_BLESS=1 writes the missing goldens of data-* cases,
 * review the diff before committing); the units check the data calculus (docs/p3/MODAPI-DATA.md) on its own.
 *
 *   cc -Iinclude -Isrc/platform/mod tools/p3/tests/modplan_test.c src/platform/mod/modplan.c src/platform/content_digest.c -o modplan_test
 *   ./modplan_test tools/p3/tests/modplan/<every .plan file>
 *
 * With `--explain FILE` it prints the plan of one input (what `p3pc --orpheus-mods plan --explain --input FILE` prints). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "modplan.h"

static int checks, failures;

#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                    \
            printf(__VA_ARGS__);                                           \
            printf("\n");                                                  \
        }                                                                  \
    } while (0)

static char *read_all(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *text;
    long n;
    if (f == NULL) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    text = malloc((size_t)n + 1);
    if (text && fread(text, 1, (size_t)n, f) != (size_t)n) { free(text); text = NULL; }
    if (text) text[n] = '\0';
    fclose(f);
    return text;
}

static uint32_t rng_state;
static uint32_t rng(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static void reverse_data(MpInput *in)
{
    for (int s = 0; s < in->n_sources; s++)
        for (int i = 0, j = in->sources[s].n_patches - 1; i < j; i++, j--) {
            MpPatch t = in->sources[s].patches[i]; in->sources[s].patches[i] = in->sources[s].patches[j]; in->sources[s].patches[j] = t;
        }
    for (int i = 0, j = in->n_pristine - 1; i < j; i++, j--) { MpPristine t = in->pristine[i]; in->pristine[i] = in->pristine[j]; in->pristine[j] = t; }
    for (int i = 0, j = in->n_choices - 1; i < j; i++, j--) { MpChoice t = in->choices[i]; in->choices[i] = in->choices[j]; in->choices[j] = t; }
}

static void shuffle_data(MpInput *in)
{
    for (int s = 0; s < in->n_sources; s++)
        for (int i = in->sources[s].n_patches - 1; i > 0; i--) {
            int j = (int)(rng() % (uint32_t)(i + 1));
            MpPatch t = in->sources[s].patches[i]; in->sources[s].patches[i] = in->sources[s].patches[j]; in->sources[s].patches[j] = t;
        }
    for (int i = in->n_pristine - 1; i > 0; i--) { int j = (int)(rng() % (uint32_t)(i + 1)); MpPristine t = in->pristine[i]; in->pristine[i] = in->pristine[j]; in->pristine[j] = t; }
    for (int i = in->n_choices - 1; i > 0; i--) { int j = (int)(rng() % (uint32_t)(i + 1)); MpChoice t = in->choices[i]; in->choices[i] = in->choices[j]; in->choices[j] = t; }
}

/* reorders the sources and each source's files (and data patches, pristine rows, recorded picks): what a different directory enumeration
 * or another TOML key order would give */
static void permute(MpInput *in, int mode)
{
    if (mode == 1) { /* reversed */
        reverse_data(in);
        for (int i = 0, j = in->n_sources - 1; i < j; i++, j--) { MpSource t = in->sources[i]; in->sources[i] = in->sources[j]; in->sources[j] = t; }
        for (int s = 0; s < in->n_sources; s++)
            for (int i = 0, j = in->sources[s].n_files - 1; i < j; i++, j--) {
                MpFile t = in->sources[s].files[i]; in->sources[s].files[i] = in->sources[s].files[j]; in->sources[s].files[j] = t;
            }
        return;
    }
    shuffle_data(in);
    for (int i = in->n_sources - 1; i > 0; i--) { int j = (int)(rng() % (uint32_t)(i + 1)); MpSource t = in->sources[i]; in->sources[i] = in->sources[j]; in->sources[j] = t; }
    for (int s = 0; s < in->n_sources; s++)
        for (int i = in->sources[s].n_files - 1; i > 0; i--) {
            int j = (int)(rng() % (uint32_t)(i + 1));
            MpFile t = in->sources[s].files[i]; in->sources[s].files[i] = in->sources[s].files[j]; in->sources[s].files[j] = t;
        }
}

static void run_case(const char *path)
{
    char *text = read_all(path), expect[512], why[256], code0[32];
    MpInput in;
    MpPlan plan, again;
    char *tok[16];
    int n = 0;

    CHECK(text != NULL, "%s: cannot read", path);
    if (text == NULL) return;
    mp_input_init(&in);
    if (mp_parse_input(text, &in, expect, sizeof expect, why, sizeof why) != 0) {
        CHECK(0, "%s: %s", path, why);
        free(text);
        mp_input_free(&in);
        return;
    }
    CHECK(expect[0] != '\0', "%s: no expect line", path);
    for (char *p = expect; *p && n < 16;) {
        tok[n++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = '\0';
    }
    mp_resolve(&in, &plan);
    snprintf(code0, sizeof code0, "%s", mp_code_name(plan.code));
    if (n > 0 && !strcmp(tok[0], "ok")) {
        CHECK(plan.code == MP_OK, "%s: expected ok, got %s: %s", path, code0, plan.refusal);
        if (n > 1) CHECK(!strcmp(mp_mode_name(plan.mode), tok[1]), "%s: expected mode %s, got %s", path, tok[1], mp_mode_name(plan.mode));
    } else if (n > 0) {
        CHECK(!strcmp(code0, tok[0]), "%s: expected %s, got %s (%s)", path, tok[0], code0, plan.refusal);
        for (int k = 1; k < n; k++) CHECK(strstr(plan.refusal, tok[k]) != NULL, "%s: the refusal does not name %s: %s", path, tok[k], plan.refusal);
        CHECK(plan.refusal[0] != '\0', "%s: a refusal without a reason", path);
    }
    CHECK(plan.canonical != NULL && strstr(plan.canonical, "orpheus-launch-plan") == plan.canonical, "%s: no canonical text", path);
    CHECK(plan.canonical == NULL || (strstr(plan.canonical, ":/") == NULL && strstr(plan.canonical, ":\\") == NULL), "%s: an absolute path in the plan", path);
    /* golden plan: the canonical text byte for byte */
    {
        char gpath[1024];
        const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
        char *golden;
        snprintf(gpath, sizeof gpath, "%.*s.golden", (int)(strlen(path) > 5 ? strlen(path) - 5 : strlen(path)), path);
        golden = read_all(gpath);
        if (getenv("MODPLAN_BLESS") && !strcmp(getenv("MODPLAN_BLESS"), "2") && golden && strcmp(golden, plan.canonical ? plan.canonical : "")) {
            free(golden); /* MODPLAN_BLESS=2: rewrite a differing golden too (review the diff) */
            golden = NULL;
        }
        if (golden == NULL && getenv("MODPLAN_BLESS") && !strncmp(base, "data-", 5) && plan.canonical) {
            FILE *g = fopen(gpath, "wb");
            if (g) { fputs(plan.canonical, g); fclose(g); printf("blessed %s\n", gpath); }
        } else if (golden) {
            CHECK(plan.canonical && !strcmp(golden, plan.canonical), "%s: the canonical plan differs from %s", path, gpath);
            free(golden);
        } else {
            CHECK(strncmp(base, "data-", 5) != 0, "%s: a data case needs its golden plan %s", path, gpath);
        }
    }
    /* the same plan whatever the discovery order: reversed, then 24 shuffles */
    rng_state = 0x5eed1234u;
    for (int p = 0; p < 25; p++) {
        permute(&in, p == 0 ? 1 : 2);
        mp_resolve(&in, &again);
        CHECK(again.code == plan.code, "%s: permutation %d: %s instead of %s", path, p, mp_code_name(again.code), code0);
        CHECK(!strcmp(again.refusal, plan.refusal), "%s: permutation %d: another refusal text: %s", path, p, again.refusal);
        CHECK(!strcmp(again.plan_sha256, plan.plan_sha256), "%s: permutation %d: plan %.16s vs %.16s", path, p, again.plan_sha256, plan.plan_sha256);
        CHECK(!strcmp(again.content_sha256, plan.content_sha256), "%s: permutation %d: content hash differs", path, p);
        mp_plan_free(&again);
    }
    printf("case %-28s %-18s plan %.16s content %.16s\n", strrchr(path, '/') ? strrchr(path, '/') + 1 : path, code0, plan.plan_sha256, plan.content_sha256);
    mp_plan_free(&plan);
    mp_input_free(&in);
    free(text);
}

/* plans TEXT (an orpheus-plan-input); the plan is returned, the input freed */
static int plan_text(const char *text, MpPlan *plan)
{
    MpInput in;
    char why[256];
    mp_input_init(&in);
    if (mp_parse_input(text, &in, NULL, 0, why, sizeof why) != 0) {
        CHECK(0, "unit input: %s", why);
        mp_input_free(&in);
        memset(plan, 0, sizeof *plan);
        return -1;
    }
    mp_resolve(&in, plan);
    mp_input_free(&in);
    return plan->code;
}

/* the final value of `row field` in a plan's canonical text ("value" record), or LLONG_MIN */
static long long value_of(const MpPlan *plan, const char *row, const char *field)
{
    char want[160];
    const char *p;
    snprintf(want, sizeof want, "value %u:%s %u:%s ", (unsigned)strlen(row), row, (unsigned)strlen(field), field);
    if (plan->canonical == NULL || (p = strstr(plan->canonical, want)) == NULL) return -0x7fffffffffffffffLL - 1;
    p += strlen(want);
    p = strchr(p, ' ');            /* past the pristine value */
    return p ? strtoll(strchr(p, ':') + 1, NULL, 10) : -0x7fffffffffffffffLL - 1;
}

#define DATA_HEAD "orpheus-plan-input 1\nlimit data=1\npristine skill/agi Power=40 EffectKind=1 Flags=0\n"

static void data_units(void)
{
    MpPlan a, b, c;
    /* REVIEW 6.1's example: 5 x 3/2 x 2/3 + 1 = 6 (one truncation at the end of the exact product, not 5 after a truncation per step) */
    plan_text("orpheus-plan-input 1\nlimit data=1\npristine skill/agi Power=5 EffectKind=1 Flags=0\n"
              "source data a.mod 1\npatch 1 skill/agi Power scale 3/2\npatch 2 skill/agi Power add 1\n"
              "source data b.mod 1\npatch 1 skill/agi Power scale 2/3\n", &a);
    CHECK(a.code == MP_OK && value_of(&a, "skill/agi", "Power") == 6, "5 x 3/2 x 2/3 + 1 must be 6 (%s, %lld)", a.refusal, value_of(&a, "skill/agi", "Power"));
    mp_plan_free(&a);
    /* truncation toward zero, once: 7 x 1/2 = 3 (not 4), -7 x 1/2 = -3 (not -4) */
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power set 7\npatch 2 skill/agi Power scale 1/2\n", &a);
    CHECK(value_of(&a, "skill/agi", "Power") == 3, "7 x 1/2 = 3 (%lld)", value_of(&a, "skill/agi", "Power"));
    mp_plan_free(&a);
    plan_text("orpheus-plan-input 1\nlimit data=1\npristine skill/agi Power=-7 EffectKind=0 Flags=0\n"
              "source data a.mod 1\npatch 1 skill/agi Power scale 1/2\n", &a);
    CHECK(a.code == MP_ERR_DATA_SEMANTIC, "EffectKind 0 does not read Power: a change is refused (%s)", mp_code_name(a.code));
    mp_plan_free(&a);
    /* two independent `add 2` mean +4; equal set values coalesce (both credited) */
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power add 2\npatch 2 skill/agi Power set 50\n"
              "source data b.mod 1\npatch 1 skill/agi Power add 2\npatch 2 skill/agi Power set 50\n", &a);
    CHECK(a.code == MP_OK && value_of(&a, "skill/agi", "Power") == 54, "set 50 (twice, equal) + 2 + 2 = 54 (%s, %lld)", a.refusal, value_of(&a, "skill/agi", "Power"));
    mp_plan_free(&a);
    /* clamps after the adds: atLeast is a lower bound, atMost an upper one */
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power add 100\npatch 2 skill/agi Power atMost 90\n"
              "source data b.mod 1\npatch 1 skill/agi Power atMost 120\n", &a);
    CHECK(value_of(&a, "skill/agi", "Power") == 90, "40 + 100 at most min(90, 120) = 90 (%lld)", value_of(&a, "skill/agi", "Power"));
    mp_plan_free(&a);
    /* rebuild from pristine: adding then removing a package gives the first plan back, byte for byte (no reapplication to patched data) */
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power add 5\n", &a);
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power add 5\nsource data b.mod 1\npatch 1 skill/agi Power scale 2/1\n", &b);
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power add 5\n", &c);
    CHECK(a.code == MP_OK && b.code == MP_OK && value_of(&b, "skill/agi", "Power") == 85 && !strcmp(a.plan_sha256, c.plan_sha256) &&
              strcmp(a.content_sha256, b.content_sha256) != 0,
          "rebuild from pristine: (40 x 2) + 5 = 85 with b, and the plan without b again equals the first one");
    mp_plan_free(&a); mp_plan_free(&b); mp_plan_free(&c);
    /* a source line is support text: it changes the plan, never the content closure */
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power add 5 at=data/skills.toml:3\n", &a);
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power add 5 at=data/skills.toml:9\n", &b);
    CHECK(strcmp(a.plan_sha256, b.plan_sha256) != 0 && !strcmp(a.content_sha256, b.content_sha256), "a moved source line: same content hash");
    mp_plan_free(&a); mp_plan_free(&b);
    /* fail closed: without data planning (every game start until A3) a data package is refused UNAVAILABLE, never silently skipped */
    plan_text("orpheus-plan-input 1\npristine skill/agi Power=40\nsource data a.mod 1\npatch 1 skill/agi Power add 5\n", &a);
    CHECK(a.code == MP_ERR_UNAVAILABLE && strstr(a.refusal, "a.mod") && strstr(a.refusal, "A3"), "data without planning: UNAVAILABLE (%s)", a.refusal);
    mp_plan_free(&a);
    /* overflow of the exact intermediate is refused, not wrapped */
    plan_text(DATA_HEAD "source data a.mod 1\npatch 1 skill/agi Power scale 1000000/1\npatch 2 skill/agi Power scale 1000000/1\n"
              "patch 3 skill/agi Power scale 1000000/1\npatch 4 skill/agi Power scale 1000000/1\n", &a);
    CHECK(a.code == MP_ERR_DATA_VALUE, "10^24 overflows the exact range (%s)", mp_code_name(a.code));
    mp_plan_free(&a);
    /* a plan without data keeps its bytes whatever the data settings say (the data records exist only with a data source) */
    plan_text("orpheus-plan-input 1\nsource files a.mod 1\nfile DATA/X.BIN @x\n", &a);
    plan_text("orpheus-plan-input 1\nlimit data=1\nscenario journey\npristine skill/agi Power=40\nsource files a.mod 1\nfile DATA/X.BIN @x\n", &b);
    CHECK(!strcmp(a.plan_sha256, b.plan_sha256) && strstr(a.canonical, "\ndata ") == NULL, "no data source: no data record, the same plan");
    mp_plan_free(&a); mp_plan_free(&b);
    CHECK(strlen(mp_schema_sha256()) == 64 && strlen(mp_schema_pin()) >= 7, "the built-in schema identity");
    /* no partial recipe: a refused data plan carries the operations it was asked for, never a resolved value */
    plan_text(DATA_HEAD "pristine skill/bufu Power=40 EffectKind=1 Flags=0\nsource data a.mod 1\npatch 1 skill/agi Power add 5\npatch 2 skill/bufu Power set 99999\n", &a);
    CHECK(a.code == MP_ERR_DATA_VALUE && a.canonical && strstr(a.canonical, "\nvalue ") == NULL && a.data_values == 0,
          "a refused data plan has no value record (%s)", mp_code_name(a.code));
    mp_plan_free(&a);
    /* strict numbers in the input: a negative, garbage or huge limit / rank is a parse error, not an unlimited count */
    {
        static const char *const bad[] = {"limit rules=-1", "limit legacy=x", "limit data=1x", "limit textures=99999999999", "source files a.mod 1 rank=1e3"};
        for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            char text[256], why[256];
            MpInput in;
            snprintf(text, sizeof text, "orpheus-plan-input 1\n%s\n", bad[i]);
            mp_input_init(&in);
            CHECK(mp_parse_input(text, &in, NULL, 0, why, sizeof why) != 0, "'%s' must be a parse error", bad[i]);
            mp_input_free(&in);
        }
    }
}

static void units(void)
{
    static const struct { const char *in, *out; } keys[] = {
        {"btl/battle/aicalc.tbl", "BTL/BATTLE/AICALC.TBL"}, {"BTL.CVM\\BATTLE\\AICALC.TBL;1", "BTL/BATTLE/AICALC.TBL"},
        {"./DATA//FIELD/F001.BIN", "DATA/FIELD/F001.BIN"}, {"VOL:CAMP/PTYPNL.BIN", "DATA/CAMP/PTYPNL.BIN"}, {"BTL:BATTLE/MSG.TBL", "BTL/BATTLE/MSG.TBL"},
        {"CDV:SYSTEM.CNF", "SYSTEM.CNF"}, {"host:DATA.CVM/A.BIN", "DATA/A.BIN"}, {"/BGM/01.ADX/", "BGM/01.ADX"}};
    static const char *const bad[] = {"", "/", "../X", "DATA/../X", "DATA/./X", "C:/Windows/X", "A\tB", "CDV:", "DATA/X:Y"};
    char out[MP_KEY_MAX];
    MpInput in;
    MpPlan a, b, c, d;
    MpSource *s;
    char sha[MP_HEX];

    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        int r = mp_canonical_key(keys[i].in, out, sizeof out);
        CHECK(r == 0 && !strcmp(out, keys[i].out), "key '%s' -> '%s' (want %s)", keys[i].in, r ? "(refused)" : out, keys[i].out);
    }
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) CHECK(mp_canonical_key(bad[i], out, sizeof out) != 0, "key '%s' accepted", bad[i]);
    CHECK(mp_check_id("p3f.NewMoon_2-x") == 0 && mp_check_id("a/b") != 0 && mp_check_id("a..b") != 0 && mp_check_id("") != 0, "ids");

    /* one changed byte changes the plan and the content hash; the old plan as a lock refuses the new one */
    mp_input_init(&in);
    s = mp_add_source(&in, MP_KIND_FILES, "a.mod", "1");
    mp_sha256("one", 3, sha);
    mp_add_file(s, "DATA/X.BIN", 3, sha);
    mp_resolve(&in, &a);
    mp_sha256("onf", 3, sha);
    memcpy(s->files[0].sha256, sha, MP_HEX);
    mp_resolve(&in, &b);
    CHECK(strcmp(a.plan_sha256, b.plan_sha256) && strcmp(a.content_sha256, b.content_sha256), "a changed byte must change both hashes");
    snprintf(in.lock, sizeof in.lock, "%s", a.plan_sha256);
    mp_resolve(&in, &c);
    CHECK(c.code == MP_ERR_LOCK, "a lock on the old plan must refuse the new one (%s)", mp_code_name(c.code));
    snprintf(in.lock, sizeof in.lock, "%s", b.plan_sha256);
    mp_resolve(&in, &d);
    CHECK(d.code == MP_OK, "the matching lock must pass (%s)", d.refusal);
    mp_plan_free(&a); mp_plan_free(&b); mp_plan_free(&c); mp_plan_free(&d);
    in.lock[0] = '\0';

    /* a texture pack and a cosmetic setting change the plan, never the content/rules closure */
    mp_resolve(&in, &a);
    s = mp_add_source(&in, MP_KIND_TEXTURES, "textures.p3hd", "0.14");
    mp_sha256("tex", 3, sha);
    mp_add_file(s, "x.png", 3, sha);
    mp_add_setting(&in, "textures.cache_mb", "512", 1);
    mp_resolve(&in, &b);
    CHECK(strcmp(a.plan_sha256, b.plan_sha256) != 0, "a texture pack must change the plan hash");
    CHECK(strcmp(a.content_sha256, b.content_sha256) == 0, "a texture pack must not change the content hash");
    CHECK(a.mode == MP_MODE_CHECKED && b.mode == MP_MODE_CHECKED, "files + textures = checked");
    mp_add_setting(&in, "rules.x", "1", 0);
    mp_resolve(&in, &c);
    CHECK(strcmp(b.content_sha256, c.content_sha256) != 0, "a gameplay setting must change the content hash");
    mp_plan_free(&a); mp_plan_free(&b); mp_plan_free(&c);
    mp_input_free(&in);

    /* nothing selected: off, and the same empty plan every time */
    mp_input_init(&in);
    mp_resolve(&in, &a);
    mp_resolve(&in, &b);
    CHECK(a.code == MP_OK && a.mode == MP_MODE_OFF && a.n == 0 && !strcmp(a.plan_sha256, b.plan_sha256), "the empty plan");
    mp_plan_free(&a); mp_plan_free(&b);
    mp_input_free(&in);
    data_units();
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[1], "--explain")) {
        char *text = read_all(argv[2]), why[256];
        MpInput in;
        MpPlan plan;
        if (text == NULL) return 2;
        mp_input_init(&in);
        if (mp_parse_input(text, &in, NULL, 0, why, sizeof why) != 0) { fprintf(stderr, "%s\n", why); return 2; }
        mp_resolve(&in, &plan);
        mp_explain(&in, &plan, stdout);
        if (argc > 3 || getenv("MODPLAN_CANONICAL")) fputs(plan.canonical, stdout);
        return plan.code == MP_OK ? 0 : 1;
    }
    units();
    for (int i = 1; i < argc; i++) run_case(argv[i]);
    CHECK(argc > 1, "no corpus given");
    printf("modplan_test: %s (%d checks, %d failed, %d cases)\n", failures ? "FAILED" : "ok", checks, failures, argc - 1);
    return failures ? 1 : 0;
}
