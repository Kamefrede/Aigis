// p3script_test: the host harness of the restricted deterministic Luau profile (lane o1-luau, B1 + E1).
// Every subcommand except `bench` prints a transcript that must be byte-identical on lx, l64, w32, w64, linux-aarch64 and
// android-arm64 (tools/p3/luau/build.sh compares them; docs/p3/MODAPI-SCRIPT.md).
//   units                 fixed vectors: p3num, Scale, game-int rounding, stream v1, stops and dependents
//   scripts DIR           every DIR/*.luau case (directives in "--!" lines), transcript = golden.txt
//   corpus N SEED         C-level FP corpus: N operand pairs through every profile number operation, SHA-256 per class
//   vmcorpus FILE         the same through the interpreter (TestHash), plus the bytecode digest
//   fpdirty FILE N SEED   hostile FP environment (FTZ+DAZ+round-up): vmcorpus must not change; the C corpus does
//   bench                 ns per VM step and per work unit (timing: not part of any transcript)
#include "p3num.h"
#include "p3script.h"

#include <algorithm>
#include <chrono>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

extern "C" {
#include "p4pc/content_digest.h"
}

static int g_fail = 0;

static void sink_print(void*, const char* line)
{
    printf("  | %s\n", line);
}

static std::string num(double x)
{
    char b[P3N_NUM2STR_MAX];
    p3n_num2str(b, x);
    return b;
}

static std::string hex16(uint64_t v)
{
    char b[20];
    snprintf(b, sizeof b, "%016llx", (unsigned long long)v);
    return b;
}

#define EXPECT(cond, what) \
    do \
    { \
        if (!(cond)) \
        { \
            printf("FAIL %s (line %d)\n", what, __LINE__); \
            g_fail = 1; \
        } \
    } while (0)

static bool read_file(const std::string& path, std::string& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buf[65536];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    fclose(f);
    return true;
}

// ------------------------------------------------------------------------------------------------------------------
// units

static P3sLimits default_limits()
{
    P3sLimits l;
    l.load_steps = 100000;
    l.load_work = 100000;
    l.call_steps = 20000;
    l.call_work = 5000;
    l.heap_bytes = 32u << 20; // >= what the work limits can use (p3s_mod_load refuses smaller caps)
    return l;
}

static void units()
{
    struct
    {
        double x, f, c, r, t;
    } rv[] = {
        {0.5, 0, 1, 1, 0}, {-0.5, -1, -0.0, -1, -0.0}, {2.5, 2, 3, 3, 2}, {-2.5, -3, -2, -3, -2}, {1.15 * 100, 114, 115, 115, 114},
        {4503599627370495.5, 4503599627370495, 4503599627370496, 4503599627370496, 4503599627370495},
        {-4503599627370495.5, -4503599627370496, -4503599627370495, -4503599627370496, -4503599627370495},
        {0.49999999999999994, 0, 1, 0, 0}, {1e300, 1e300, 1e300, 1e300, 1e300}, {-0.0, -0.0, -0.0, -0.0, -0.0},
        {5e-324, 0, 1, 0, 0}, {-5e-324, -1, -0.0, -0.0, -0.0}, {0.9999999999999999, 0, 1, 1, 0},
    };
    for (auto& v : rv)
    {
        bool ok = p3n_bits(p3n_floor(v.x)) == p3n_bits(v.f) && p3n_bits(p3n_ceil(v.x)) == p3n_bits(v.c) &&
                  p3n_bits(p3n_round(v.x)) == p3n_bits(v.r) && p3n_bits(p3n_trunc(v.x)) == p3n_bits(v.t);
        printf("unit round %s floor=%s ceil=%s round=%s trunc=%s %s\n", num(v.x).c_str(), num(p3n_floor(v.x)).c_str(),
            num(p3n_ceil(v.x)).c_str(), num(p3n_round(v.x)).c_str(), num(p3n_trunc(v.x)).c_str(), ok ? "ok" : "BAD");
        EXPECT(ok, "round vector");
    }
    struct
    {
        const char* s;
        int rc;
        uint64_t bits;
    } sv[] = {
        {"1.3", P3N_OK, 0x3FF4CCCCCCCCCCCDull}, {"0.1", P3N_OK, 0x3FB999999999999Aull}, {"100", P3N_OK, 0x4059000000000000ull},
        {"1e22", P3N_OK, 0x4480F0CF064DD592ull}, {"9007199254740993", P3N_TOO_PRECISE, 0}, {"0.12345678901234567", P3N_TOO_PRECISE, 0},
        {"123456789012345", P3N_OK, 0x42DC12218377DE40ull}, {"1e-22", P3N_OK, 0x3B5E392010175EE6ull}, {"1e-23", P3N_RANGE, 0},
        {"1e400", P3N_RANGE, 0}, {"-0", P3N_OK, 0x8000000000000000ull}, {"0x10", P3N_OK, 0x4030000000000000ull},
        {"  12  ", P3N_OK, 0x4028000000000000ull}, {"1.", P3N_OK, 0x3FF0000000000000ull}, {".5", P3N_OK, 0x3FE0000000000000ull},
        {"nan", P3N_MALFORMED, 0}, {"inf", P3N_MALFORMED, 0}, {"1e", P3N_MALFORMED, 0}, {"", P3N_MALFORMED, 0},
        {"2.5e3", P3N_OK, 0x40A3880000000000ull}, {"12345678901234567890000", P3N_TOO_PRECISE, 0},
        {"1000000000000000000000000", P3N_OK, 0x44EA784379D99DB4ull},
    };
    for (auto& v : sv)
    {
        double d = 0;
        int rc = p3n_str2d(v.s, strlen(v.s), 1, &d);
        bool ok = rc == v.rc && (rc != P3N_OK || p3n_bits(d) == v.bits);
        printf("unit str2d \"%s\" rc=%d bits=%s %s\n", v.s, rc, rc == P3N_OK ? hex16(p3n_bits(d)).c_str() : "-", ok ? "ok" : "BAD");
        EXPECT(ok, "str2d vector");
    }
    struct
    {
        double x;
        int rc;
        int64_t v;
    } gv[] = {{100 * 1.3, P3N_OK, 130}, {1.15 * 100, P3N_OK, 115}, {2.5, P3N_OK, 3}, {-2.5, P3N_OK, -3}, {-0.4, P3N_OK, 0},
        {2147483647.4, P3N_OK, 2147483647}, {2147483647.5, P3N_RANGE, 0}, {0.0 / 0.0 * 0, P3N_NOT_FINITE, 0}, {1e300 * 1e300, P3N_NOT_FINITE, 0}};
    for (auto& v : gv)
    {
        int64_t out = 0;
        int rc = p3n_to_game_int(v.x, -2147483647 - 1, 2147483647, &out);
        bool ok = rc == v.rc && (rc != P3N_OK || out == v.v);
        printf("unit gameint %s rc=%d v=%lld %s\n", num(v.x).c_str(), rc, (long long)out, ok ? "ok" : "BAD");
        EXPECT(ok, "gameint vector");
    }
    {
        // full int64 bounds (luaurev §2.6): 2^63 must not pass as INT64_MAX (it isn't representable)
        int64_t o1 = 0, o2 = 0;
        int r1 = p3n_to_game_int(9223372036854775808.0, INT64_MIN, INT64_MAX, &o1);
        int r2 = p3n_to_game_int(-9223372036854775808.0, INT64_MIN, INT64_MAX, &o2);
        bool ok = r1 == P3N_RANGE && r2 == P3N_OK && o2 == INT64_MIN;
        printf("unit gameint64 2^63 rc=%d -2^63 rc=%d %s\n", r1, r2, ok ? "ok" : "BAD");
        EXPECT(ok, "gameint int64 bounds");
    }
    struct
    {
        double x, n, d;
        int rc;
        double v;
    } cv[] = {{100, 13, 10, P3N_OK, 130}, {-7, 1, 2, P3N_OK, -3}, {7, -1, 2, P3N_OK, -3}, {-1, 1, 3, P3N_OK, 0},
        {9007199254740991.0, 9007199254740991.0, 9007199254740991.0, P3N_OK, 9007199254740991.0},
        {9007199254740991.0, 3, 2, P3N_RANGE, 0}, {1.5, 1, 1, P3N_FRACTION, 0}, {1, 1, 0, P3N_ZERO_DIV, 0},
        {9007199254740991.0, 9007199254740990.0, 9007199254740991.0, P3N_OK, 9007199254740990.0}, {250, 150, 100, P3N_OK, 375}};
    for (auto& v : cv)
    {
        double out = -1;
        int rc = p3n_scale(v.x, v.n, v.d, &out);
        bool ok = rc == v.rc && (rc != P3N_OK || p3n_bits(out) == p3n_bits(v.v));
        printf("unit scale %s*%s/%s rc=%d v=%s %s\n", num(v.x).c_str(), num(v.n).c_str(), num(v.d).c_str(), rc,
            rc == P3N_OK ? num(out).c_str() : "-", ok ? "ok" : "BAD");
        EXPECT(ok, "scale vector");
    }
    // stream v1 test vectors, asserted (independently recomputed with Python's hashlib by luaurev, REVIEW.md §4)
    static const uint32_t kWords[4] = {0x7cdc74bdu, 0xf64b3d67u, 0x8f0b0dcdu, 0x01af917fu};
    for (uint64_t c = 0; c < 4; c++)
    {
        uint32_t w = p3s_stream_word(1, "demo.mod", "default", c);
        printf("unit stream seed=1 mod=demo.mod name=default counter=%llu word=%08x %s\n", (unsigned long long)c, w,
            w == kWords[c] ? "ok" : "BAD");
        EXPECT(w == kWords[c], "stream vector");
    }
    uint32_t w7 = p3s_stream_word(UINT64_MAX, "orpheus.tartarus-climb", "floors", 7);
    printf("unit stream seed=18446744073709551615 mod=orpheus.tartarus-climb name=floors counter=7 word=%08x %s\n", w7,
        w7 == 0x5606b69au ? "ok" : "BAD");
    EXPECT(w7 == 0x5606b69au, "stream vector");

    // dependents stop at the same safe point (D5)
    P3sHost* h = p3s_host_new(sink_print, nullptr);
    P3sLimits lim = default_limits();
    const char* a = "function Hit(x) if x > 2 then error('too big') end return x end";
    const char* b = "function Hit(x) return x + 1 end";
    P3sMod* ma = p3s_mod_load(h, "base.mod", "Base Mod", 1, &lim, "main.luau", a, strlen(a));
    P3sMod* mb = p3s_mod_load(h, "addon.mod", "Add-on", 1, &lim, "main.luau", b, strlen(b));
    P3sMod* mc = p3s_mod_load(h, "other.mod", "Other", 1, &lim, "main.luau", b, strlen(b));
    p3s_mod_depends(mb, ma);
    double args[1] = {3}, r = 0;
    int has = 0;
    int sa = p3s_call(ma, "Hit", args, 1, 0, &r, &has);
    int sb = p3s_call(mb, "Hit", args, 1, 0, &r, &has); // still running until the safe point
    printf("unit d5 base=%d addon=%d (addon runs until the safe point)\n", sa, sb);
    int n = p3s_safe_point(h);
    int sb2 = p3s_call(mb, "Hit", args, 1, 0, &r, &has);
    int sc = p3s_call(mc, "Hit", args, 1, 0, &r, &has);
    printf("unit d5 stopped=%d addon-after=%d other=%d result=%s\n", n, sb2, sc, num(r).c_str());
    EXPECT(sa == P3S_ERROR && sb == P3S_OK && n == 2 && sb2 == P3S_STOPPED && sc == P3S_OK, "d5 dependents");
    p3s_host_free(h);
}

// ------------------------------------------------------------------------------------------------------------------
// scripts

static std::vector<std::string> split_ws(const std::string& s)
{
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size())
    {
        while (i < s.size() && s[i] == ' ')
            i++;
        if (i >= s.size())
            break;
        size_t j = i;
        if (s[i] == '"')
        {
            j = s.find('"', i + 1);
            if (j == std::string::npos)
                j = s.size();
            out.push_back(s.substr(i + 1, j - i - 1));
            i = j + 1;
            continue;
        }
        while (j < s.size() && s[j] != ' ')
            j++;
        out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

// a directive value: decimal digits only (no sign, no garbage, no overflow); anything else fails the run
static bool parse_count(const std::string& s, int64_t& out)
{
    if (s.empty() || s.size() > 18)
        return false;
    int64_t v = 0;
    for (char c : s)
    {
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + (c - '0');
    }
    out = v;
    return true;
}

static void bad_directive(const std::string& name, const std::string& line)
{
    printf("FAIL %s: malformed directive '%s'\n", name.c_str(), line.c_str());
    g_fail = 1;
}

static void run_case(const std::string& dir, const std::string& name)
{
    std::string src;
    if (!read_file(dir + "/" + name, src))
    {
        printf("FAIL cannot read %s\n", name.c_str());
        g_fail = 1;
        return;
    }
    printf("== %s\n", name.c_str());
    P3sLimits lim = default_limits();
    uint64_t seed = 1;
    int numbers = P3S_NUMBERS_DECIMAL;
    std::string id = name.substr(0, name.find('.')), display = "Test " + id;
    std::vector<std::vector<std::string>> steps;
    size_t pos = 0;
    while (pos < src.size())
    {
        size_t e = src.find('\n', pos);
        if (e == std::string::npos)
            e = src.size();
        std::string line = src.substr(pos, e - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        pos = e + 1;
        if (line.compare(0, 4, "--! ") != 0)
            continue;
        std::vector<std::string> w = split_ws(line.substr(4));
        if (w.empty())
            continue;
        if (w[0] == "limits" && w.size() == 6)
        {
            int64_t v[5];
            for (int k = 0; k < 5; k++)
                if (!parse_count(w[k + 1], v[k]))
                    bad_directive(name, line);
            lim.load_steps = v[0];
            lim.load_work = v[1];
            lim.call_steps = v[2];
            lim.call_work = v[3];
            lim.heap_bytes = size_t(v[4]);
        }
        else if (w[0] == "seed" && w.size() == 2)
        {
            int64_t v;
            if (!parse_count(w[1], v))
                bad_directive(name, line);
            seed = uint64_t(v);
        }
        else if (w[0] == "numbers" && w.size() == 2 && (w[1] == "integer" || w[1] == "decimal"))
            numbers = w[1] == "integer" ? P3S_NUMBERS_INTEGER : P3S_NUMBERS_DECIMAL;
        else if (w[0] == "mod" && w.size() == 3)
        {
            id = w[1];
            display = w[2];
        }
        else
            steps.push_back(w);
    }
    P3sHost* h = p3s_host_new(sink_print, nullptr);
    p3s_host_set_numbers(h, numbers);
    P3sMod* m = p3s_mod_load(h, id.c_str(), display.c_str(), seed, &lim, "main.luau", src.data(), src.size());
    printf("load status=%d steps=%lld work=%lld%s%s\n", p3s_mod_status(m), (long long)p3s_mod_last_steps(m),
        (long long)p3s_mod_last_work(m), *p3s_mod_message(m) ? " msg=" : "", p3s_mod_message(m));
    for (auto& w : steps)
    {
        if (w[0] == "safepoint")
        {
            int n = p3s_safe_point(h);
            printf("safepoint stopped=%d\n", n);
            continue;
        }
        if (w[0] == "stream" && w.size() == 2)
        {
            printf("stream %s counter=%llu\n", w[1].c_str(), (unsigned long long)p3s_mod_stream_counter(m, w[1].c_str()));
            continue;
        }
        if ((w[0] == "call" || w[0] == "rule" || w[0] == "gameint") && w.size() >= 2)
        {
            std::vector<double> args;
            std::string shown;
            for (size_t i = 2; i < w.size(); i++)
            {
                double d = 0;
                if (p3n_str2d(w[i].c_str(), w[i].size(), 0, &d) != P3N_OK)
                {
                    printf("FAIL %s: malformed call argument '%s'\n", name.c_str(), w[i].c_str());
                    g_fail = 1;
                }
                args.push_back(d);
                shown += (i > 2 ? "," : "") + w[i];
            }
            double r = 0;
            int has = 0;
            int st = p3s_call(m, w[1].c_str(), args.data(), int(args.size()), w[0] == "rule", &r, &has);
            std::string res = has ? num(r) : "-";
            if (w[0] == "gameint" && st == P3S_OK)
            {
                int64_t gi = 0;
                int rc = has ? p3n_to_game_int(r, -2147483647 - 1, 2147483647, &gi) : P3N_NOT_FINITE;
                res += rc == P3N_OK ? " game=" + std::to_string(gi) : " game=refused(" + std::to_string(rc) + ")";
            }
            printf("%s %s(%s) status=%d ret=%s steps=%lld work=%lld%s%s\n", w[0].c_str(), w[1].c_str(), shown.c_str(), st,
                res.c_str(), (long long)p3s_mod_last_steps(m), (long long)p3s_mod_last_work(m), st ? " msg=" : "",
                st ? p3s_mod_message(m) : "");
            continue;
        }
        printf("FAIL unknown directive %s\n", w[0].c_str());
        g_fail = 1;
    }
    p3s_host_free(h);
}

static void scripts(const char* dir)
{
    std::vector<std::string> names;
    DIR* d = opendir(dir);
    if (!d)
    {
        printf("FAIL cannot open %s\n", dir);
        g_fail = 1;
        return;
    }
    while (dirent* e = readdir(d))
    {
        std::string n = e->d_name;
        if (n.size() > 5 && n.compare(n.size() - 5, 5, ".luau") == 0 && n != "corpus.luau")
            names.push_back(n);
    }
    closedir(d);
    std::sort(names.begin(), names.end());
    for (const std::string& n : names)
        run_case(dir, n);
    // the checker alone (the `check` tool's output) for every case
    for (const std::string& n : names)
    {
        std::string src;
        read_file(std::string(dir) + "/" + n, src);
        int numbers = src.find("--! numbers integer") != std::string::npos ? P3S_NUMBERS_INTEGER : P3S_NUMBERS_DECIMAL;
        int c = p3s_check(n.c_str(), src.data(), src.size(), numbers, [](void*, const char* l) { printf("  check %s\n", l); }, nullptr);
        printf("check %s problems=%d\n", n.c_str(), c);
    }
}

// ------------------------------------------------------------------------------------------------------------------
// FP corpus

struct Rng
{
    uint64_t s;
    uint64_t next()
    {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
};

static double operand(Rng& r)
{
    static const uint64_t kSpecial[] = {0, 0x8000000000000000ull, 0x7FF0000000000000ull, 0xFFF0000000000000ull,
        0x7FF8000000000000ull, 0xFFF8000000000000ull, 0x7FF0000000000001ull, 0x7FF4000000000123ull, 0xFFFFFFFFFFFFFFFFull,
        1, 0x000FFFFFFFFFFFFFull, 0x0010000000000000ull, 0x7FEFFFFFFFFFFFFFull, 0x3FF0000000000000ull, 0xBFF0000000000000ull,
        0x3FE0000000000000ull, 0x4340000000000000ull, 0x4340000000000001ull, 0x7FE1CCF385EBC8A0ull, 0x3CB0000000000000ull,
        0x433FFFFFFFFFFFFFull, 0x3FB999999999999Aull, 0x3FF4CCCCCCCCCCCDull, 0x41DFFFFFFFC00000ull, 0xC1E0000000000000ull};
    uint64_t x = r.next();
    switch (x & 15)
    {
    case 0:
    case 1:
    case 2:
    case 3:
        return p3n_from_bits(r.next());
    case 4:
        return p3n_from_bits(kSpecial[(x >> 8) % (sizeof kSpecial / sizeof kSpecial[0])]);
    case 5:
    case 6:
    case 7:
    {
        static const double p10[] = {1, 10, 100, 1000, 10000, 100000, 1000000};
        double k = double((x >> 8) % 2000001) - 1000000.0;
        return k / p10[(x >> 40) % 7];
    }
    case 8:
    case 9:
        return double(int64_t((x >> 8) & ((1ull << 53) - 1))) * ((x >> 63) ? -1.0 : 1.0);
    case 10:
        return 9007199254740992.0 + double(int64_t((x >> 8) % 64) - 32);
    case 11:
        return double(int64_t((x >> 8) % 2000001) - 1000000) + 0.5;
    case 12:
        return p3n_from_bits(((x >> 63) << 63) | (r.next() & 0x000FFFFFFFFFFFFFull));
    case 13:
        return p3n_from_bits(((x >> 63) << 63) | (uint64_t(0x7C0 + ((x >> 8) % 0x3F)) << 52) | (r.next() & 0x000FFFFFFFFFFFFFull));
    default:
        return double(int64_t((x >> 8) % 2048001) - 1024000) / 1024.0;
    }
}

enum
{
    C_ADD,
    C_SUB,
    C_MUL,
    C_DIV,
    C_MOD,
    C_IDIV,
    C_NEG,
    C_SQRT,
    C_FLOOR,
    C_CEIL,
    C_ROUND,
    C_CMP,
    C_GAMEINT,
    C_NUM2STR,
    C_STR2D,
    C_SCALE,
    C_DECIMAL,
    C_COUNT
};
static const char* kClass[C_COUNT] = {"add", "sub", "mul", "div", "mod", "idiv", "neg", "sqrt", "floor", "ceil", "round", "cmp",
    "gameint", "num2str", "str2d", "scale", "decimal"};

struct Acc
{
    P4ContentDigest canon, raw;
    uint64_t n, nanResults;
};

static void put(Acc& a, double v)
{
    uint64_t c = p3n_canon_bits(v), r = p3n_bits(v);
    p4_content_digest_update(&a.canon, &c, 8); // little-endian on every target this runs on
    p4_content_digest_update(&a.raw, &r, 8);
    a.n++;
    if (c != r)
        a.nanResults++;
}
static void put_bytes(Acc& a, const void* p, size_t n)
{
    p4_content_digest_update(&a.canon, p, n);
    p4_content_digest_update(&a.raw, p, n);
    a.n++;
}

static std::string corpus(uint64_t pairs, uint64_t seed, bool quiet = false)
{
    static Acc acc[C_COUNT];
    for (Acc& a : acc)
    {
        p4_content_digest_begin(&a.canon);
        p4_content_digest_begin(&a.raw);
        a.n = a.nanResults = 0;
    }
    Rng r{seed};
    static const double kKid[] = {1.3, 0.1, 0.25, 1.5, 0.8, 2.75, 0.333, 1.05, 0.9};
    for (uint64_t i = 0; i < pairs; i++)
    {
        double a = operand(r), b = operand(r);
        put(acc[C_ADD], a + b);
        put(acc[C_SUB], a - b);
        put(acc[C_MUL], a * b);
        put(acc[C_DIV], a / b);
        put(acc[C_MOD], p3n_mod(a, b));
        put(acc[C_IDIV], p3n_idiv(a, b));
        put(acc[C_NEG], -a);
        put(acc[C_SQRT], p3n_sqrt(a));
        put(acc[C_FLOOR], p3n_floor(a));
        put(acc[C_CEIL], p3n_ceil(a));
        put(acc[C_ROUND], p3n_round(a));
        uint8_t cmp = uint8_t((a < b) | ((a <= b) << 1) | ((a == b) << 2) | ((a != a) << 3));
        put_bytes(acc[C_CMP], &cmp, 1);
        int64_t gi = 0;
        int rc = p3n_to_game_int(a, -2147483647 - 1, 2147483647, &gi);
        int64_t gv[2] = {rc, gi};
        put_bytes(acc[C_GAMEINT], gv, sizeof gv);
        char buf[P3N_NUM2STR_MAX];
        size_t n = p3n_num2str(buf, a);
        put_bytes(acc[C_NUM2STR], buf, n);
        double back = 0;
        int src = p3n_str2d(buf, n, 0, &back);
        put_bytes(acc[C_STR2D], &src, sizeof src);
        put(acc[C_STR2D], src == P3N_OK ? back : 0.0);
        double sv = 0;
        int sc = p3n_scale(p3n_trunc(a / 1024.0), p3n_trunc(b), 7, &sv);
        put_bytes(acc[C_SCALE], &sc, sizeof sc);
        put(acc[C_SCALE], sv);
        // the kid case: an integer stat times a short decimal, rounded once into the game
        double stat = double(int64_t(r.next() % 100000));
        double k = kKid[i % (sizeof kKid / sizeof kKid[0])];
        double prod = stat * k;
        int64_t g2 = 0;
        int rc2 = p3n_to_game_int(prod, -2147483647 - 1, 2147483647, &g2);
        put(acc[C_DECIMAL], prod);
        int64_t gv2[2] = {rc2, g2};
        put_bytes(acc[C_DECIMAL], gv2, sizeof gv2);
    }
    P4ContentDigest allc, allr;
    p4_content_digest_begin(&allc);
    p4_content_digest_begin(&allr);
    uint64_t total = 0;
    for (int c = 0; c < C_COUNT; c++)
    {
        char hc[65], hr[65];
        p4_content_digest_end(&acc[c].canon, hc);
        p4_content_digest_end(&acc[c].raw, hr);
        p4_content_digest_update(&allc, hc, 64);
        p4_content_digest_update(&allr, hr, 64);
        total += acc[c].n;
        if (!quiet)
        {
            printf("corpus %-8s n=%llu canon=%.16s\n", kClass[c], (unsigned long long)acc[c].n, hc);
            // raw bits are informative only: NaN sign/payload differs between CPUs and is never observable in the profile
            printf("raw %-8s raw=%.16s nan_results=%llu\n", kClass[c], hr, (unsigned long long)acc[c].nanResults);
        }
    }
    char hc[65], hr[65];
    p4_content_digest_end(&allc, hc);
    p4_content_digest_end(&allr, hr);
    if (!quiet)
    {
        printf("corpus TOTAL pairs=%llu results=%llu canon=%s\n", (unsigned long long)pairs, (unsigned long long)total, hc);
        printf("raw TOTAL raw=%s\n", hr);
    }
    return hc;
}

static int vmcorpus(const char* file, bool quiet_bytecode)
{
    std::string src;
    if (!read_file(file, src))
    {
        printf("FAIL cannot read %s\n", file);
        return 1;
    }
    char bc[65];
    p3s_bytecode_digest(src.data(), src.size(), bc);
    if (!quiet_bytecode)
        printf("vmcorpus bytecode=%s\n", bc);
    P3sHost* h = p3s_host_new(sink_print, nullptr);
    p3s_host_enable_test_hash(h);
    P3sLimits lim;
    lim.load_steps = int64_t(1) << 40;
    lim.load_work = 1000000; // the corpus uses ~310k (the heap cap must cover kBytesPerWork per work unit)
    lim.call_steps = int64_t(1) << 40;
    lim.call_work = 1000;
    lim.heap_bytes = 256u << 20;
    P3sMod* m = p3s_mod_load(h, "corpus", "Corpus", 12345, &lim, "corpus.luau", src.data(), src.size());
    char loaded[65];
    p3s_mod_bytecode_digest(m, loaded);
    // the bytecode that was actually loaded (compiled under the FP guard) must equal the separately computed digest
    printf("vmcorpus loaded-bytecode %s\n", strcmp(loaded, bc) == 0 ? "= bytecode" : loaded);
    if (strcmp(loaded, bc) != 0)
        g_fail = 1;
    char c[65], r[65];
    p3s_mod_test_hash(m, c, r);
    printf("vmcorpus status=%d steps=%lld work=%lld %s\n", p3s_mod_status(m), (long long)p3s_mod_last_steps(m),
        (long long)p3s_mod_last_work(m), p3s_mod_message(m));
    printf("vmcorpus canon=%s\n", c);
    printf("raw vmcorpus raw=%s\n", r);
    int st = p3s_mod_status(m);
    p3s_host_free(h);
    return st;
}

// ------------------------------------------------------------------------------------------------------------------
// bench

static double now_s()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void bench_one(const char* label, const char* body)
{
    P3sHost* h = p3s_host_new(sink_print, nullptr);
    P3sLimits lim;
    lim.load_steps = lim.load_work = 1 << 20;
    lim.call_steps = int64_t(1) << 40;
    lim.call_work = 3000000;
    lim.heap_bytes = size_t(1) << 30; // a cap, not an allocation: >= what the work limits can use
    P3sMod* m = p3s_mod_load(h, "bench", "Bench", 1, &lim, "bench.luau", body, strlen(body));
    double best = 1e30;
    int64_t steps = 0, work = 0;
    for (int rep = 0; rep < 5; rep++)
    {
        double t0 = now_s();
        int st = p3s_call(m, "Run", nullptr, 0, 0, nullptr, nullptr);
        double t1 = now_s();
        if (st != P3S_OK)
        {
            printf("bench %s FAILED %s\n", label, p3s_mod_message(m));
            break;
        }
        best = std::min(best, t1 - t0);
        steps = p3s_mod_last_steps(m);
        work = p3s_mod_last_work(m);
    }
    printf("bench %-10s steps=%lld work=%lld best=%.4fs ns/step=%.2f ns/work=%.2f\n", label, (long long)steps, (long long)work,
        best, best * 1e9 / double(steps ? steps : 1), work ? best * 1e9 / double(work) : 0.0);
    p3s_host_free(h);
}

static void bench()
{
    bench_one("arith", "function Run() local s = 0 for i = 1, 3000000 do s = s + i * 1.3 end return s end");
    bench_one("calls", "local function f(x) return x + 1 end function Run() local s = 0 for i = 1, 1000000 do s = f(s) end return s end");
    bench_one("tables", "function Run() local t for i = 1, 300000 do t = {i, i, i} end return #t end");
    bench_one("strings", "function Run() local s for i = 1, 200000 do s = 'k' .. i end return #s end");
    bench_one("closures", "function Run() local f for i = 1, 300000 do local j = i f = function() return j end end return f() end");
}

int main(int argc, char** argv)
{
    // -o FILE: the transcript goes to FILE, opened by the program itself, so nothing a runner (wine, xvfb-run) writes
    // to the process's stdout/stderr can ever land in a transcript (luaurev: "X connection to :99 broken" lines)
    if (argc >= 3 && strcmp(argv[1], "-o") == 0)
    {
        if (!freopen(argv[2], "wb", stdout))
        {
            fprintf(stderr, "cannot write %s\n", argv[2]);
            return 2;
        }
        argc -= 2;
        argv += 2;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY); // the same bytes as every other target (no CRLF)
#endif
    if (argc < 2)
    {
        fprintf(stderr, "usage: p3script_test [-o FILE] units | scripts DIR | corpus N SEED | vmcorpus FILE | fpdirty FILE N SEED | bench\n");
        return 2;
    }
    std::string cmd = argv[1];
    if (cmd == "units")
        units();
    else if (cmd == "scripts" && argc == 3)
        scripts(argv[2]);
    else if (cmd == "corpus" && argc == 4)
        corpus(strtoull(argv[2], nullptr, 10), strtoull(argv[3], nullptr, 10));
    else if (cmd == "vmcorpus" && argc == 3)
        g_fail |= vmcorpus(argv[2], false) != 0;
    else if (cmd == "fpdirty" && argc == 5)
    {
        // the same C corpus twice (clean, then hostile environment), then the VM corpus under the hostile environment:
        // the guard of every host call (p3n_fpenv_enter) must give the clean vmcorpus hashes
        p3n_fpenv_enter();
        std::string clean = corpus(strtoull(argv[3], nullptr, 10), strtoull(argv[4], nullptr, 10), true);
        p3n_fpenv_dirty();
        std::string dirty = corpus(strtoull(argv[3], nullptr, 10), strtoull(argv[4], nullptr, 10), true);
        printf("fpdirty: C corpus clean=%.16s; under FTZ+DAZ+round-up without the host guard it %s\n", clean.c_str(),
            clean == dirty ? "DID NOT CHANGE (the hostile environment had no effect?)" : "changes (expected)");
        printf("fpdirty: VM corpus with FTZ+DAZ+round-up set before the host call (must equal vmcorpus.txt)\n");
        g_fail |= vmcorpus(argv[2], true) != 0;
    }
    else if (cmd == "bench")
        bench();
    else
    {
        fprintf(stderr, "bad arguments\n");
        return 2;
    }
    if (g_fail)
        printf("RESULT FAIL\n");
    return g_fail;
}
