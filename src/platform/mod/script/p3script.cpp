// p3script: the restricted deterministic Luau profile host (see p3script.h, docs/p3/MODAPI-SCRIPT.md).
// Built only with LUAU_P3_PROFILE (the patched VM of third_party/luau_patches/0002). Not linked into the game.
#include "p3script.h"
#include "p3num.h"

#include "lua.h"
#include "lualib.h"
#include "luacode.h"

// VM internals: the profile's budget counters live in global_State (0002); table sizes and function prototypes are
// read for the work charges and the integer-only constant check.
#include "lstate.h"
#include "lnumutils.h"
#include "lobject.h"
#include "ltable.h"

#include "Luau/Ast.h"
#include "Luau/Parser.h"

#include "p4pc/content_digest.h"

#include <algorithm>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <unordered_set>
#include <vector>

#if defined(_WIN32) && !defined(_WIN64)
#include <malloc.h>
#endif

#ifndef LUAU_P3_PROFILE
#error "p3script needs the Luau VM built with LUAU_P3_PROFILE"
#endif

extern "C" size_t p3n_num2str(char* buf, double x)
{
    char* end = luai_num2str(buf, x);
    *end = 0;
    return size_t(end - buf);
}

namespace
{

enum ModState
{
    MOD_RUNNING,
    MOD_POISONED,
    MOD_STOPPED
};

struct Stream
{
    std::string name;
    uint64_t counter;
};

} // namespace

struct P3sHost
{
    P3sSink sink;
    void* ud;
    int numbers;
    int testHash;
    std::vector<P3sMod*> mods;
    // FP environment of the host while a script runs (the sink is called with it restored: both directions guarded)
    int inVm;
    uint64_t hostFp;
};

// Resource bounds of the profile (the interpreter security review). A mod's source is at most kMaxSource bytes; it may use at most kMaxStreams
// random streams; a player-facing stop text keeps at most kMaxReason bytes of the script's error text; one print line
// at most kMaxPrint bytes. Work units bound real memory: no allocation path costs more than kBytesPerWork bytes per work
// unit (64-bit; measured worst case ~72), a prototype at most kBytesPerBytecode per bytecode byte, the empty profile
// VM less than kHeapBase. p3s_mod_load refuses limits whose heap cap could be reached before the work limit (the cap
// must stay an infrastructure backstop that no script can reach on any target, or 32/64-bit builds would diverge).
static const size_t kMaxSource = 512 * 1024;
static const size_t kMaxStreams = 64;
static const size_t kMaxReason = 300;
static const size_t kMaxPrint = 1000;
static const size_t kBytesPerWork = 128;
static const size_t kBytesPerBytecode = 16;
static const size_t kHeapBase = 512 * 1024;

struct P3sMod
{
    P3sHost* host;
    std::string id, display, file;
    uint64_t seed;
    P3sLimits limits;
    lua_State* L;
    int envRef;
    ModState state;
    int status;
    std::string message; // player-facing
    std::string reason;  // "file:line: text" of the stop
    int budgetHit;       // 0, 1 = steps, 2 = work
    int oom;
    int inRule;
    size_t heap;
    int64_t lastSteps, lastWork;
    int64_t stepLimit, workLimit;
    int64_t stepsLeftAtStop, workLeftAtStop;
    std::vector<Stream> streams;
    std::vector<P3sMod*> dependsOn;
    int reported;
    int loaded;            // the module body ran and the mod was sealed
    int intMode;           // P3S_NUMBERS_INTEGER at load
    size_t bcSize;         // bytecode bytes (the heap requirement)
    std::string firstStop; // "file:line: text" of the first budget stop of the current run (the sticky re-raises don't move it)
    char bcDigest[65];     // SHA-256 of the bytecode that was actually loaded (compiled under the FP guard)
    P4ContentDigest hashCanon, hashRaw;
};

static void emit(P3sHost* host, const char* line)
{
    if (host && host->sink)
    {
        // the sink is host code: it runs in the host's FP environment, then the profile's is forced again
        uint64_t fp = host->inVm ? p3n_fpenv_enter() : 0;
        if (host->inVm)
            p3n_fpenv_leave(host->hostFp);
        host->sink(host->ud, line);
        if (host->inVm)
            p3n_fpenv_leave(fp);
    }
}

static void emit(P3sHost* host, const std::string& line)
{
    emit(host, line.c_str());
}

static P3sMod* mod_of(lua_State* L)
{
    return static_cast<P3sMod*>(lua_callbacks(L)->userdata);
}

// ---------------------------------------------------------------------------------------------------------------
// Allocator: real bytes against a hard cap (an infrastructure stop, never a script-visible branch); 16-byte aligned.

static void* p3_alloc(void* ud, void* ptr, size_t osize, size_t nsize)
{
    P3sMod* m = static_cast<P3sMod*>(ud);
    if (!ptr)
        osize = 0;
    if (nsize == 0)
    {
#if defined(_WIN32) && !defined(_WIN64)
        _aligned_free(ptr);
#else
        free(ptr);
#endif
        m->heap -= osize;
        return nullptr;
    }
    if (nsize > osize && m->heap - osize + nsize > m->limits.heap_bytes)
    {
        // sticky like a budget stop: pcall can't turn the cap into a branch (the next instruction anywhere re-raises)
        m->oom = 1;
        if (m->L)
            m->L->p3steps = -1;
        return nullptr;
    }
#if defined(_WIN32) && !defined(_WIN64)
    void* p = _aligned_realloc(ptr, nsize, 16);
#else
    void* p = realloc(ptr, nsize);
#endif
    if (!p)
    {
        m->oom = 1;
        if (m->L)
            m->L->p3steps = -1;
        return nullptr;
    }
    m->heap = m->heap - osize + nsize;
    return p;
}

// ---------------------------------------------------------------------------------------------------------------
// Errors: every message gets "file:line:" of the innermost script line.

// No C++ object with a destructor may be live across a Lua error (the VM unwinds with longjmp): these use char buffers.
static bool innermost_line(lua_State* L, char* where, size_t size)
{
    lua_Debug ar;
    for (int level = 0; level < 64 && lua_getinfo(L, level, "sl", &ar); level++)
    {
        if (ar.currentline > 0)
        {
            snprintf(where, size, "%s:%d", ar.short_src ? ar.short_src : "?", ar.currentline);
            return true;
        }
    }
    return false;
}

[[noreturn]] static void raise_located(lua_State* L, const char* text)
{
    char where[160];
    if (!innermost_line(L, where, sizeof where))
        snprintf(where, sizeof where, "?");
    lua_pushfstring(L, "%s: %s", where, text);
    lua_error(L);
}

static void p3_exhausted(lua_State* L, int what)
{
    P3sMod* m = mod_of(L);
    global_State* g = L->global;
    const char* text = what ? "it did too much work in one go" : "it ran too long in one go";
    int64_t stepsLeft = L->p3steps, workLeft = g->p3work;
    L->p3steps = -1; // sticky: the next instruction anywhere raises again (pcall can't swallow the stop)
    if (what == 1 && g->p3work < (int64_t(1) << 20))
        g->p3work = int64_t(1) << 20; // grace for building the error text only
    if (m && !m->budgetHit && !m->oom)
    {
        m->budgetHit = what ? 2 : 1;
        m->stepsLeftAtStop = stepsLeft;
        m->workLeftAtStop = workLeft;
        // the first stop names the place that ran out; the sticky re-raises (outer pcall lines) never replace it
        char where[160];
        if (!innermost_line(L, where, sizeof where))
            snprintf(where, sizeof where, "?");
        m->firstStop.assign(where);
        m->firstStop.append(": ");
        m->firstStop.append(text);
    }
    raise_located(L, text);
}

static bool has_location(const char* s)
{
    // "<name>:<digits>:"
    const char* c = strchr(s, ':');
    if (!c || c == s)
        return false;
    const char* d = c + 1;
    if (*d < '0' || *d > '9')
        return false;
    while (*d >= '0' && *d <= '9')
        d++;
    return *d == ':';
}

static int p3_errfunc(lua_State* L)
{
    if (lua_type(L, 1) != LUA_TSTRING)
    {
        const char* tn = luaL_typename(L, 1);
        lua_settop(L, 0);
        lua_pushfstring(L, "the script raised an error value that isn't text (a %s)", tn);
    }
    const char* msg = lua_tostring(L, -1);
    if (!has_location(msg))
    {
        char where[160];
        if (innermost_line(L, where, sizeof where))
        {
            lua_pushfstring(L, "%s: %s", where, msg);
            return 1;
        }
    }
    return 1;
}

// ---------------------------------------------------------------------------------------------------------------
// The checker: refuses at check (and at load) what the VM boundary also refuses at run time.

namespace
{

struct Names
{
    const char* name;
    const char* why; // nullptr = allowed
};

static const Names kGlobals[] = {
    {"assert", nullptr}, {"error", nullptr}, {"ipairs", nullptr}, {"pcall", nullptr}, {"xpcall", nullptr},
    {"print", nullptr}, {"rawequal", nullptr}, {"rawget", nullptr}, {"rawset", nullptr}, {"rawlen", nullptr},
    {"select", nullptr}, {"setmetatable", nullptr}, {"getmetatable", nullptr}, {"tonumber", nullptr},
    {"tostring", nullptr}, {"type", nullptr}, {"typeof", nullptr}, {"unpack", nullptr}, {"math", nullptr},
    {"string", nullptr}, {"table", nullptr}, {"bit32", nullptr}, {"utf8", nullptr}, {"Data", nullptr},
    {"Random", nullptr}, {"Scale", nullptr}, {"Percent", nullptr},
    {"pairs", "pairs() isn't allowed: the order of a table's keys isn't the same on every computer. Loop over a list with "
              "ipairs(list), or over text keys with Data.SortedPairs(map)"},
    {"next", "next() isn't allowed: the order of a table's keys isn't the same on every computer. Use Data.SortedPairs(map)"},
    {"os", "'os' isn't available: scripts can't read the clock or the computer (Game.Frame is the game's time)"},
    {"io", "'io' isn't available: scripts can't read or write files"},
    {"debug", "'debug' isn't available in mod scripts"},
    {"coroutine", "coroutines aren't available: a script waits only inside Scene tasks"},
    {"require", "'require' isn't available yet: put the code in this file"},
    {"loadstring", "'loadstring' isn't available: scripts can't make new code while running"},
    {"load", "'load' isn't available: scripts can't make new code while running"},
    {"dofile", "'dofile' isn't available in mod scripts"},
    {"getfenv", "'getfenv' isn't available in mod scripts"},
    {"setfenv", "'setfenv' isn't available in mod scripts"},
    {"collectgarbage", "'collectgarbage' isn't available: memory isn't visible to scripts"},
    {"gcinfo", "'gcinfo' isn't available: memory isn't visible to scripts"},
    {"newproxy", "'newproxy' isn't available in mod scripts"},
    {"_G", "'_G' isn't available: use the names directly"},
    {"_VERSION", "'_VERSION' isn't available in mod scripts"},
    {"vector", "'vector' isn't available: vectors use float math that differs between computers"},
    {"buffer", "'buffer' isn't available in mod scripts yet"},
    {"integer", "'integer' isn't available in mod scripts"},
};

static const char* kMathOk[] = {"abs", "floor", "ceil", "sqrt", "min", "max", "clamp", "sign", "round", "huge", "pi", "random"};
static const char* kStringOk[] = {"byte", "char", "find", "gmatch", "gsub", "len", "lower", "match", "rep", "reverse", "sub",
    "upper", "split", "format"};
static const char* kTableOk[] = {"concat", "insert", "remove", "sort", "unpack", "pack", "create", "find", "clear", "clone",
    "freeze", "isfrozen", "move", "maxn"};
static const char* kBit32Ok[] = {"arshift", "band", "bnot", "bor", "btest", "bxor", "byteswap", "countlz", "countrz", "extract",
    "lrotate", "lshift", "replace", "rrotate", "rshift"};
static const char* kUtf8Ok[] = {"char", "charpattern", "codepoint", "codes", "len", "offset"};
static const char* kDataOk[] = {"SortedPairs"};
static const char* kRandomOk[] = {"Roll", "Chance", "Pick", "Shuffle", "Stream"};

template<size_t N>
static bool in_list(const char* (&list)[N], const char* s)
{
    for (const char* e : list)
        if (strcmp(e, s) == 0)
            return true;
    return false;
}

static const Names* find_global(const char* s)
{
    for (const Names& n : kGlobals)
        if (strcmp(n.name, s) == 0)
            return &n;
    return nullptr;
}

struct Diag
{
    int line;
    std::string text;
};

struct DefinedGlobals : Luau::AstVisitor
{
    std::unordered_set<std::string> names;
    bool visit(Luau::AstStatFunction* node) override
    {
        if (auto* g = node->name->as<Luau::AstExprGlobal>())
            names.insert(g->name.value);
        return true;
    }
    bool visit(Luau::AstStatAssign* node) override
    {
        for (Luau::AstExpr* v : node->vars)
            if (auto* g = v->as<Luau::AstExprGlobal>())
                names.insert(g->name.value);
        return true;
    }
};

struct Checker : Luau::AstVisitor
{
    const std::unordered_set<std::string>* defined;
    bool testHash = false;
    int numbers;
    std::vector<Diag> diags;

    void add(const Luau::Location& loc, const std::string& text)
    {
        diags.push_back({int(loc.begin.line) + 1, text});
    }

    bool visit(Luau::AstExprGlobal* node) override
    {
        const char* name = node->name.value;
        const Names* n = find_global(name);
        if (n && n->why)
            add(node->location, n->why);
        else if (!n && !defined->count(name) && !(testHash && strcmp(name, "TestHash") == 0))
            add(node->location, std::string("'") + name + "' isn't a name Orpheus scripts know (check the spelling)");
        return true;
    }

    bool visit(Luau::AstExprIndexName* node) override
    {
        auto* g = node->expr->as<Luau::AstExprGlobal>();
        if (!g || defined->count(g->name.value))
            return true;
        const char* lib = g->name.value;
        const char* member = node->index.value;
        bool ok = true;
        std::string why;
        if (strcmp(lib, "math") == 0)
        {
            ok = in_list(kMathOk, member);
            if (ok && numbers == P3S_NUMBERS_INTEGER && (strcmp(member, "pi") == 0 || strcmp(member, "huge") == 0))
            {
                ok = false;
                why = std::string("math.") + member + " isn't available in this Orpheus (whole numbers only)";
            }
            else if (!ok && strcmp(member, "randomseed") == 0)
                why = "math.randomseed isn't available: a mod's random numbers come from Random streams seeded by the run";
            else if (!ok)
                why = std::string("math.") + member +
                      " isn't available: it can give different answers on different computers (Orpheus has math.abs, floor, ceil, "
                      "sqrt, min, max, clamp, sign, round)";
        }
        else if (strcmp(lib, "string") == 0)
        {
            ok = in_list(kStringOk, member);
            if (!ok)
                why = std::string("string.") + member + " isn't available in mod scripts (it exposes the raw bits of numbers)";
        }
        else if (strcmp(lib, "table") == 0)
        {
            ok = in_list(kTableOk, member);
            if (!ok)
                why = std::string("table.") + member + " isn't available: loop over a list with ipairs, or use Data.SortedPairs";
        }
        else if (strcmp(lib, "bit32") == 0)
            ok = in_list(kBit32Ok, member);
        else if (strcmp(lib, "utf8") == 0)
            ok = in_list(kUtf8Ok, member);
        else if (strcmp(lib, "Data") == 0)
            ok = in_list(kDataOk, member);
        else if (strcmp(lib, "Random") == 0)
            ok = in_list(kRandomOk, member);
        else
            return true;
        if (!ok)
            add(node->location, why.empty() ? std::string(lib) + "." + member + " isn't something Orpheus scripts have" : why);
        return true;
    }

    void refuse_op(const Luau::Location& loc, Luau::AstExprBinary::Op op)
    {
        if (op == Luau::AstExprBinary::Pow)
            add(loc, "x ^ y isn't available: it can give different answers on different computers. Multiply instead (x * x)");
        else if (op == Luau::AstExprBinary::Div && numbers == P3S_NUMBERS_INTEGER)
            add(loc, "'/' isn't available in this Orpheus (whole numbers only): use x // y, or Scale(x, num, den)");
    }

    bool visit(Luau::AstExprBinary* node) override
    {
        refuse_op(node->location, node->op);
        return true;
    }

    bool visit(Luau::AstStatCompoundAssign* node) override
    {
        refuse_op(node->location, node->op);
        return true;
    }

    bool visit(Luau::AstExprConstantNumber* node) override
    {
        if (numbers == P3S_NUMBERS_INTEGER && !p3n_is_safe_int(node->value))
            add(node->location, "decimals aren't available in this Orpheus (whole numbers only): write Scale(x, 13, 10) "
                                "instead of x * 1.3");
        return true;
    }

    bool visit(Luau::AstExprCall* node) override
    {
        // string.format("...") / ("..."):format(...) with a constant format: refuse float conversions at check
        const Luau::AstExprConstantString* fmt = nullptr;
        if (auto* ix = node->func->as<Luau::AstExprIndexName>())
        {
            if (strcmp(ix->index.value, "format") == 0)
            {
                if (node->self)
                    fmt = ix->expr->as<Luau::AstExprConstantString>();
                else if (auto* g = ix->expr->as<Luau::AstExprGlobal>(); g && strcmp(g->name.value, "string") == 0 && node->args.size > 0)
                    fmt = node->args.data[0]->as<Luau::AstExprConstantString>();
            }
        }
        if (fmt)
        {
            for (size_t i = 0; i + 1 < fmt->value.size; i++)
            {
                if (fmt->value.data[i] != '%')
                    continue;
                size_t j = i + 1;
                while (j < fmt->value.size && strchr("-0123456789", fmt->value.data[j]))
                    j++;
                if (j >= fmt->value.size)
                    break;
                char c = fmt->value.data[j];
                if (c == '%')
                {
                    i = j;
                    continue;
                }
                if (!strchr("dixXsc", c))
                {
                    size_t k = j;
                    while (k < fmt->value.size && k < i + 12 && !((fmt->value.data[k] | 32) >= 'a' && (fmt->value.data[k] | 32) <= 'z'))
                        k++;
                    std::string spec(fmt->value.data + i, (k < fmt->value.size ? k + 1 : k) - i);
                    add(node->location, std::string("string.format '") + spec +
                                            "' isn't available: decimal formatting can differ between computers (use tostring(x), "
                                            "or math.round(x) with %d)");
                    break;
                }
                i = j;
            }
        }
        return true;
    }
};

} // namespace

static std::vector<Diag> check_source(const char* source, size_t len, int numbers, bool testHash = false)
{
    std::vector<Diag> out;
    if (len > kMaxSource)
    {
        out.push_back({1, "the script file is too big (" + std::to_string(len) + " bytes; a mod script can have at most " +
                              std::to_string(kMaxSource) + " bytes: split the data into the mod's data files)"});
        return out;
    }
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseOptions opts;
    Luau::ParseResult result = Luau::Parser::parse(source, len, names, allocator, opts);
    for (const Luau::ParseError& e : result.errors)
    {
        std::string text = e.getMessage();
        if (text.find("Malformed number") != std::string::npos)
            text += " (Orpheus numbers have at most 15 significant digits, and are between 1e-22 and about 9e37 or exactly 0)";
        out.push_back({int(e.getLocation().begin.line) + 1, text});
    }
    if (!result.errors.empty() || !result.root)
        return out;
    DefinedGlobals defs;
    result.root->visit(&defs);
    Checker checker;
    checker.defined = &defs.names;
    checker.numbers = numbers;
    checker.testHash = testHash;
    result.root->visit(&checker);
    std::stable_sort(checker.diags.begin(), checker.diags.end(), [](const Diag& a, const Diag& b) {
        return a.line < b.line;
    });
    return checker.diags;
}

struct FpGuard
{
    uint64_t saved;
    FpGuard()
        : saved(p3n_fpenv_enter())
    {
    }
    ~FpGuard()
    {
        p3n_fpenv_leave(saved);
    }
};

extern "C" int p3s_check(const char* file, const char* source, size_t len, int numbers, P3sSink diag, void* ud)
{
    FpGuard fp; // literals are parsed with the profile's FP environment, as at load
    std::vector<Diag> d = check_source(source, len, numbers);
    for (const Diag& x : d)
    {
        std::string line = std::string(file) + ":" + std::to_string(x.line) + ": " + x.text;
        if (diag)
            diag(ud, line.c_str());
    }
    return int(d.size());
}

// ---------------------------------------------------------------------------------------------------------------
// Compiling

static char* compile(const char* source, size_t len, size_t* outsize)
{
    lua_CompileOptions opts;
    memset(&opts, 0, sizeof opts);
    opts.optimizationLevel = 1; // O1: no builtin folding, no inlining; fastcalls fall back (the env is never safeenv)
    opts.debugLevel = 1;
    return luau_compile(source, len, &opts, outsize);
}

extern "C" void p3s_bytecode_digest(const char* source, size_t len, char hex[65])
{
    FpGuard fp; // the same bytecode as p3s_mod_load compiles (literal parsing depends on the rounding mode)
    size_t n = 0;
    char* bc = compile(source, len, &n);
    p4_content_digest(bc, n, hex);
    free(bc);
}

// ---------------------------------------------------------------------------------------------------------------
// Library: the profile's globals.

static double check_safe_int(lua_State* L, int idx, const char* fn, const char* what)
{
    double v = luaL_checknumber(L, idx);
    if (!p3n_is_safe_int(v))
    {
        char b[P3N_NUM2STR_MAX];
        p3n_num2str(b, v);
        luaL_error(L, "%s needs a whole number for %s (got %s)", fn, what, b);
    }
    return v;
}

static void push_text_of(lua_State* L, int idx)
{
    switch (lua_type(L, idx))
    {
    case LUA_TNIL:
    case LUA_TBOOLEAN:
    case LUA_TNUMBER:
    case LUA_TSTRING:
        luaL_tolstring(L, idx, nullptr);
        return;
    default:
        if (luaL_callmeta(L, idx, "__tostring"))
        {
            if (lua_type(L, -1) != LUA_TSTRING)
                luaL_error(L, "'__tostring' must return text");
            return;
        }
        luaL_error(L, "can't turn a %s into text (give it a __tostring metamethod)", luaL_typename(L, idx));
    }
}

static int l_tostring(lua_State* L)
{
    luaL_checkany(L, 1);
    push_text_of(L, 1);
    return 1;
}

static int l_tonumber(lua_State* L)
{
    if (!lua_isnoneornil(L, 2) && luaL_checknumber(L, 2) != 10)
        luaL_error(L, "tonumber only reads base 10 numbers in mod scripts");
    switch (lua_type(L, 1))
    {
    case LUA_TNUMBER:
        lua_pushvalue(L, 1);
        return 1;
    case LUA_TSTRING:
    {
        size_t len;
        const char* s = lua_tolstring(L, 1, &len);
        double v;
        if (p3n_str2d(s, len, 1, &v) == P3N_OK && !(L->global->p3intonly && !p3n_is_safe_int(v)))
            lua_pushnumber(L, v);
        else
            lua_pushnil(L);
        return 1;
    }
    default:
        luaL_checkany(L, 1);
        lua_pushnil(L);
        return 1;
    }
}

// print: one host log line of at most kMaxPrint bytes (longer text is cut, marked "..."); every argument's text is work.
static int l_print(lua_State* L)
{
    P3sMod* m = mod_of(L);
    int n = lua_gettop(L);
    char line[kMaxPrint + 8];
    size_t used = 0;
    bool cut = false;
    auto put = [&](const char* s, size_t len) {
        size_t room = kMaxPrint - used;
        if (len > room)
        {
            len = room;
            cut = true;
        }
        memcpy(line + used, s, len);
        used += len;
    };
    put(m->id.c_str(), m->id.size()); // the id is host-owned and short (no Lua error while it is read)
    put(": ", 2);
    for (int i = 1; i <= n; i++)
    {
        push_text_of(L, i);
        size_t len;
        const char* s = lua_tolstring(L, -1, &len);
        luai_p3work(L, 1 + len / 16);
        if (i > 1)
            put("\t", 1);
        put(s, len);
        lua_pop(L, 1);
    }
    if (cut)
    {
        memcpy(line + used, "...", 3);
        used += 3;
    }
    line[used] = 0;
    emit(m->host, line);
    return 0;
}

static int l_setmetatable(lua_State* L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    int t = lua_type(L, 2);
    luaL_argexpected(L, t == LUA_TNIL || t == LUA_TTABLE, 2, "nil or table");
    if (t == LUA_TTABLE)
    {
        static const char* const kRefused[] = {"__mode", "__gc", "__iter"};
        for (const char* k : kRefused)
        {
            lua_rawgetfield(L, 2, k);
            bool present = !lua_isnil(L, -1);
            lua_pop(L, 1);
            if (present)
                luaL_error(L, "metatables with %s aren't available in mod scripts (%s)", k,
                    strcmp(k, "__iter") == 0 ? "loop over a list, or use Data.SortedPairs" : "memory isn't visible to scripts");
        }
        lua_setreadonly(L, 2, 1); // a metatable is frozen when attached: __mode/__iter can't be added later
    }
    if (luaL_getmetafield(L, 1, "__metatable"))
        luaL_error(L, "cannot change a protected metatable");
    lua_settop(L, 2);
    lua_setmetatable(L, 1);
    return 1;
}

// math
static int m_abs(lua_State* L)
{
    double v = luaL_checknumber(L, 1);
    lua_pushnumber(L, p3n_from_bits(p3n_bits(v) & ~(uint64_t(1) << 63)));
    return 1;
}
static int m_floor(lua_State* L)
{
    lua_pushnumber(L, p3n_floor(luaL_checknumber(L, 1)));
    return 1;
}
static int m_ceil(lua_State* L)
{
    lua_pushnumber(L, p3n_ceil(luaL_checknumber(L, 1)));
    return 1;
}
static int m_sqrt(lua_State* L)
{
    double r = p3n_sqrt(luaL_checknumber(L, 1));
    if (L->global->p3intonly && !p3n_is_safe_int(r))
        luaL_error(L, "math.sqrt gives a decimal here, and this Orpheus uses whole numbers only");
    lua_pushnumber(L, r);
    return 1;
}
static int m_round(lua_State* L)
{
    lua_pushnumber(L, p3n_round(luaL_checknumber(L, 1)));
    return 1;
}
static int m_sign(lua_State* L)
{
    double v = luaL_checknumber(L, 1);
    lua_pushnumber(L, v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0);
    return 1;
}
static int m_min(lua_State* L)
{
    int n = lua_gettop(L);
    double r = luaL_checknumber(L, 1);
    for (int i = 2; i <= n; i++)
    {
        double v = luaL_checknumber(L, i);
        if (v < r)
            r = v;
    }
    lua_pushnumber(L, r);
    return 1;
}
static int m_max(lua_State* L)
{
    int n = lua_gettop(L);
    double r = luaL_checknumber(L, 1);
    for (int i = 2; i <= n; i++)
    {
        double v = luaL_checknumber(L, i);
        if (v > r)
            r = v;
    }
    lua_pushnumber(L, r);
    return 1;
}
static int m_clamp(lua_State* L)
{
    double v = luaL_checknumber(L, 1), lo = luaL_checknumber(L, 2), hi = luaL_checknumber(L, 3);
    luaL_argcheck(L, lo <= hi, 3, "max must be greater than or equal to min");
    double r = v < lo ? lo : v;
    lua_pushnumber(L, r > hi ? hi : r);
    return 1;
}

// Scale / Percent
static const char* scale_error(int rc)
{
    switch (rc)
    {
    case P3N_FRACTION:
        return "needs whole numbers";
    case P3N_RANGE:
        return "result is too big (more than 9007199254740991)";
    case P3N_ZERO_DIV:
        return "can't divide by zero";
    default:
        return "needs real numbers (not nan or infinity)";
    }
}
static int l_scale(lua_State* L)
{
    double r;
    int rc = p3n_scale(luaL_checknumber(L, 1), luaL_checknumber(L, 2), luaL_checknumber(L, 3), &r);
    if (rc != P3N_OK)
        luaL_error(L, "Scale(x, num, den) %s", scale_error(rc));
    lua_pushnumber(L, r);
    return 1;
}
static int l_percent(lua_State* L)
{
    double r;
    int rc = p3n_scale(luaL_checknumber(L, 1), luaL_checknumber(L, 2), 100.0, &r);
    if (rc != P3N_OK)
        luaL_error(L, "Percent(x, p) %s", scale_error(rc));
    lua_pushnumber(L, r);
    return 1;
}

// string.format, without the C library: %d %i %x %X %s %c %% with '-'/'0' flags and a width up to 99.
static void pad_append(luaL_Strbuf* b, const char* s, size_t len, int width, bool left, bool zero)
{
    size_t w = size_t(width);
    if (!left && w > len)
    {
        size_t pad = w - len;
        if (zero && len > 0 && s[0] == '-')
        {
            luaL_addchar(b, '-');
            s++;
            len--;
        }
        for (size_t i = 0; i < pad; i++)
            luaL_addchar(b, zero ? '0' : ' ');
    }
    luaL_addlstring(b, s, len);
    if (left && w > len)
        for (size_t i = len; i < w; i++)
            luaL_addchar(b, ' ');
}

static size_t int_text(char* buf, double v, int base, bool upper)
{
    char tmp[32];
    size_t n = 0;
    bool neg = v < 0;
    uint64_t u = uint64_t(neg ? -v : v);
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do
    {
        tmp[n++] = digits[u % unsigned(base)];
        u /= unsigned(base);
    } while (u);
    size_t k = 0;
    if (neg)
        buf[k++] = '-';
    while (n)
        buf[k++] = tmp[--n];
    buf[k] = 0;
    return k;
}

static int s_format(lua_State* L)
{
    size_t fl;
    const char* fmt = luaL_checklstring(L, 1, &fl);
    int arg = 1;
    luaL_Strbuf b;
    luaL_buffinit(L, &b);
    for (size_t i = 0; i < fl; i++)
    {
        char c = fmt[i];
        if (c != '%')
        {
            luaL_addchar(&b, c);
            continue;
        }
        if (++i >= fl)
            luaL_error(L, "string.format: the format ends with '%%'");
        if (fmt[i] == '%')
        {
            luaL_addchar(&b, '%');
            continue;
        }
        bool left = false, zero = false;
        while (i < fl && (fmt[i] == '-' || fmt[i] == '0'))
        {
            if (fmt[i] == '-')
                left = true;
            else
                zero = true;
            i++;
        }
        int width = 0, wd = 0;
        while (i < fl && fmt[i] >= '0' && fmt[i] <= '9')
        {
            width = width * 10 + (fmt[i++] - '0');
            if (++wd > 2)
                luaL_error(L, "string.format: width is too big (99 at most)");
        }
        if (i >= fl)
            luaL_error(L, "string.format: the format ends in the middle of a '%%'");
        char conv = fmt[i];
        arg++;
        char num[40];
        switch (conv)
        {
        case 'd':
        case 'i':
        {
            double v = check_safe_int(L, arg, "string.format %d", "its value");
            size_t n = int_text(num, v, 10, false);
            pad_append(&b, num, n, width, left, zero);
            break;
        }
        case 'x':
        case 'X':
        {
            double v = check_safe_int(L, arg, "string.format %x", "its value");
            if (v < 0)
                luaL_error(L, "string.format %%x needs a number that isn't negative");
            size_t n = int_text(num, v, 16, conv == 'X');
            pad_append(&b, num, n, width, left, zero);
            break;
        }
        case 'c':
        {
            double v = check_safe_int(L, arg, "string.format %c", "its value");
            if (v < 0 || v > 255)
                luaL_error(L, "string.format %%c needs a number from 0 to 255");
            char ch = char(int(v));
            pad_append(&b, &ch, 1, width, left, false);
            break;
        }
        case 's':
        {
            luaL_checkany(L, arg);
            push_text_of(L, arg);
            size_t n;
            lua_tolstring(L, -1, &n);
            // no C++ copy (a Lua error must not skip a destructor): pad around luaL_addvalue, which pops the text
            size_t w = size_t(width);
            if (!left)
                for (size_t k = n; k < w; k++)
                    luaL_addchar(&b, ' ');
            luaL_addvalue(&b);
            if (left)
                for (size_t k = n; k < w; k++)
                    luaL_addchar(&b, ' ');
            break;
        }
        default:
            luaL_error(L, "string.format '%%%c' isn't available in mod scripts (use %%d, %%s or %%x)", conv);
        }
    }
    luaL_pushresult(&b);
    return 1;
}

// Charged library wrappers: native work proportional to the input, charged before the work.
enum ChargeKind
{
    CH_STRLEN,
    CH_TABLEN,
    CH_SORT,
    CH_UNPACK,
    CH_TABSIZE, // the table's allocated slots (array + hash): functions that scan the whole table or past the border
    CH_MOVE     // table.move(a1, f, e, t [, a2]): the range e - f + 1
};

static int64_t table_slots(lua_State* L, int idx)
{
    const LuaTable* h = static_cast<const LuaTable*>(lua_topointer(L, idx));
    return int64_t(h->sizearray) + (h->node == &luaH_dummynode ? 0 : int64_t(sizenode(h)));
}

// a range [i, j] of positions: its length, clamped (a huge range is a huge charge, i.e. an immediate stop)
static int64_t range_cost(double i, double j)
{
    if (!(j >= i))
        return 0;
    double n = j - i + 1;
    return n > 1e15 ? int64_t(1e15) : int64_t(n);
}

static int charged(lua_State* L)
{
    lua_CFunction fn = lua_tocfunction(L, lua_upvalueindex(1));
    int kind = int(lua_tonumber(L, lua_upvalueindex(2)));
    int64_t cost = 1;
    switch (kind)
    {
    case CH_STRLEN:
        if (lua_type(L, 1) == LUA_TSTRING)
            cost += int64_t(lua_objlen(L, 1) / 16);
        break;
    case CH_TABLEN:
        if (lua_type(L, 1) == LUA_TTABLE)
            cost += lua_objlen(L, 1);
        break;
    case CH_SORT:
        if (lua_type(L, 1) == LUA_TTABLE)
        {
            int64_t n = lua_objlen(L, 1), lg = 1;
            while ((int64_t(1) << lg) < n && lg < 62)
                lg++;
            cost += n * lg;
        }
        break;
    case CH_UNPACK:
        if (lua_type(L, 1) == LUA_TTABLE)
        {
            double i = lua_isnoneornil(L, 2) ? 1 : luaL_checknumber(L, 2);
            double j = lua_isnoneornil(L, 3) ? double(lua_objlen(L, 1)) : luaL_checknumber(L, 3);
            cost += range_cost(i, j);
        }
        break;
    case CH_MOVE:
        if (lua_type(L, 1) == LUA_TTABLE)
            cost += range_cost(luaL_checknumber(L, 2), luaL_checknumber(L, 3));
        break;
    case CH_TABSIZE:
        if (lua_type(L, 1) == LUA_TTABLE)
            cost += table_slots(L, 1);
        break;
    }
    luai_p3work(L, cost);
    return fn(L);
}

static void wrap_field(lua_State* L, int lib, const char* name, int kind)
{
    lua_getfield(L, lib, name);
    if (lua_type(L, -1) != LUA_TFUNCTION)
    {
        lua_pop(L, 1);
        return;
    }
    lua_pushnumber(L, kind);
    lua_pushcclosure(L, charged, name, 2);
    lua_setfield(L, lib, name);
}

static void remove_fields(lua_State* L, int lib, const char* const* keep, size_t nkeep)
{
    std::vector<std::string> drop;
    lua_pushnil(L);
    while (lua_next(L, lib))
    {
        lua_pop(L, 1);
        if (lua_type(L, -1) != LUA_TSTRING)
            continue;
        const char* k = lua_tostring(L, -1);
        bool ok = false;
        for (size_t i = 0; i < nkeep; i++)
            if (strcmp(keep[i], k) == 0)
                ok = true;
        if (!ok)
            drop.push_back(k);
    }
    for (const std::string& k : drop)
    {
        lua_pushnil(L);
        lua_setfield(L, lib, k.c_str());
    }
}

// Data.SortedPairs: text keys only, in unsigned byte order (UTF-8 code point order), from a snapshot of the keys.
static int sorted_next(lua_State* L)
{
    int i = int(lua_tonumber(L, lua_upvalueindex(3))) + 1;
    lua_rawgeti(L, lua_upvalueindex(1), i);
    if (lua_isnil(L, -1))
        return 0;
    lua_pushnumber(L, i);
    lua_replace(L, lua_upvalueindex(3));
    lua_pushvalue(L, -1);
    lua_rawget(L, lua_upvalueindex(2));
    return 2;
}

// Byte order of two text keys; the compare is work (1 + common length / 16).
static int key_less(lua_State* L, int keys, int i, int j)
{
    lua_rawgeti(L, keys, i);
    lua_rawgeti(L, keys, j);
    size_t na, nb;
    const char* a = lua_tolstring(L, -2, &na);
    const char* b = lua_tolstring(L, -1, &nb);
    size_t m = na < nb ? na : nb;
    luai_p3work(L, 1 + m / 16);
    int c = memcmp(a, b, m);
    lua_pop(L, 2);
    return c != 0 ? c < 0 : na < nb;
}

static void key_swap(lua_State* L, int keys, int i, int j)
{
    lua_rawgeti(L, keys, i);
    lua_rawgeti(L, keys, j);
    lua_rawseti(L, keys, i);
    lua_rawseti(L, keys, j);
}

static void key_sift(lua_State* L, int keys, int root, int n)
{
    for (;;)
    {
        int child = 2 * root;
        if (child > n)
            return;
        if (child < n && key_less(L, keys, child, child + 1))
            child++;
        if (!key_less(L, keys, root, child))
            return;
        key_swap(L, keys, root, child);
        root = child;
    }
}

// Data.SortedPairs: text keys only, in unsigned byte order (UTF-8 code point order), from a snapshot of the keys.
// Everything lives in Lua values (no C++ container is live across a Lua error); the scan of the whole table is
// charged by its allocated slots, every key compare by its length (heap sort: a defined sequence of compares).
static int l_sortedpairs(lua_State* L)
{
    luaL_checktype(L, 1, LUA_TTABLE);
    luai_p3work(L, 1 + table_slots(L, 1));
    int n = 0;
    lua_pushnil(L);
    while (lua_next(L, 1))
    {
        lua_pop(L, 1);
        if (lua_type(L, -1) != LUA_TSTRING)
            luaL_error(L, "Data.SortedPairs needs a table whose keys are all text (it has a %s key)", luaL_typename(L, -1));
        n++;
    }
    lua_createtable(L, n, 0);
    int keys = lua_gettop(L);
    int i = 0;
    lua_pushnil(L);
    while (lua_next(L, 1))
    {
        lua_pop(L, 1);
        lua_pushvalue(L, -1);
        lua_rawseti(L, keys, ++i);
    }
    for (int root = n / 2; root >= 1; root--)
        key_sift(L, keys, root, n);
    for (int end = n; end > 1; end--)
    {
        key_swap(L, keys, 1, end);
        key_sift(L, keys, 1, end - 1);
    }
    lua_pushvalue(L, 1);
    lua_pushnumber(L, 0);
    lua_pushcclosure(L, sorted_next, "SortedPairs", 3);
    return 1;
}

// Random streams v1.
extern "C" uint32_t p3s_stream_word(uint64_t seed, const char* mod_id, const char* name, uint64_t counter)
{
    std::string msg;
    auto lp = [&msg](const void* p, size_t n) {
        uint8_t l[4] = {uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24)};
        msg.append(reinterpret_cast<const char*>(l), 4);
        msg.append(static_cast<const char*>(p), n);
    };
    auto le64 = [](uint64_t v, uint8_t* o) {
        for (int i = 0; i < 8; i++)
            o[i] = uint8_t(v >> (8 * i));
    };
    uint8_t b[8];
    lp("p3.stream/1", 11);
    le64(seed, b);
    lp(b, 8);
    lp(mod_id, strlen(mod_id));
    lp(name, strlen(name));
    le64(counter, b);
    msg.append(reinterpret_cast<const char*>(b), 8);
    char hex[P4_CONTENT_DIGEST_HEX + 1];
    p4_content_digest(msg.data(), msg.size(), hex);
    auto nib = [](char c) -> uint32_t {
        return c >= 'a' ? uint32_t(c - 'a' + 10) : uint32_t(c - '0');
    };
    uint32_t w = 0;
    for (int i = 0; i < 4; i++)
        w |= ((nib(hex[2 * i]) << 4) | nib(hex[2 * i + 1])) << (8 * i);
    return w;
}

static Stream& stream_at(P3sMod* m, int idx)
{
    return m->streams[size_t(idx)];
}

static int stream_index(lua_State* L, P3sMod* m, const char* name)
{
    for (size_t i = 0; i < m->streams.size(); i++)
        if (m->streams[i].name == name)
            return int(i);
    // stream state lives in the host (outside the VM's memory cap) and persists: bounded per mod
    if (m->streams.size() >= kMaxStreams)
        luaL_error(L, "a mod can use at most %d random streams (Random.Stream(name) with a new name makes one)", int(kMaxStreams));
    luai_p3work(L, 1 + strlen(name) / 16);
    m->streams.push_back({name, 0});
    return int(m->streams.size() - 1);
}

static double roll(lua_State* L, P3sMod* m, int idx, double lo, double hi)
{
    if (m->inRule)
        luaL_error(L, "a rule can't use Random: a rule must give the same answer every time it is asked");
    if (!(lo <= hi) || hi - lo >= 4294967296.0)
        luaL_error(L, "Random.Roll(lo, hi) needs lo <= hi and at most 4294967296 possible values");
    uint64_t span = uint64_t(hi - lo) + 1;
    uint64_t limit = ((uint64_t(1) << 32) / span) * span;
    Stream& s = stream_at(m, idx);
    for (;;)
    {
        luai_p3work(L, 1);
        uint32_t w = p3s_stream_word(m->seed, m->id.c_str(), s.name.c_str(), s.counter++);
        if (uint64_t(w) < limit)
            return lo + double(uint64_t(w) % span);
    }
}

static int stream_arg(lua_State* L)
{
    return int(lua_tonumber(L, lua_upvalueindex(1)));
}

// stream:Roll(...) and Random.Roll(...) both work: a first argument that is the receiver itself is skipped
static void drop_self(lua_State* L)
{
    if (lua_type(L, 1) == LUA_TTABLE && lua_rawequal(L, 1, lua_upvalueindex(2)))
        lua_remove(L, 1);
}

static int r_roll(lua_State* L)
{
    drop_self(L);
    double lo = check_safe_int(L, 1, "Random.Roll", "lo"), hi = check_safe_int(L, 2, "Random.Roll", "hi");
    lua_pushnumber(L, roll(L, mod_of(L), stream_arg(L), lo, hi));
    return 1;
}

static int r_chance(lua_State* L)
{
    drop_self(L);
    double p = check_safe_int(L, 1, "Random.Chance", "the percent");
    if (p < 0 || p > 100)
        luaL_error(L, "Random.Chance(percent) needs a percent from 0 to 100");
    lua_pushboolean(L, roll(L, mod_of(L), stream_arg(L), 1, 100) <= p); // always one draw, whatever the percent
    return 1;
}

static int dense_len(lua_State* L, int idx, const char* fn)
{
    luaL_checktype(L, idx, LUA_TTABLE);
    int n = lua_objlen(L, idx);
    luai_p3work(L, 1 + n);
    for (int i = 1; i <= n; i++)
    {
        lua_rawgeti(L, idx, i);
        bool hole = lua_isnil(L, -1);
        lua_pop(L, 1);
        if (hole)
            luaL_error(L, "%s needs a list without holes", fn);
    }
    return n;
}

static int r_pick(lua_State* L)
{
    drop_self(L);
    int n = dense_len(L, 1, "Random.Pick");
    if (n == 0)
        luaL_error(L, "Random.Pick needs a list with at least one value");
    int i = int(roll(L, mod_of(L), stream_arg(L), 1, n));
    lua_rawgeti(L, 1, i);
    return 1;
}

static int r_shuffle(lua_State* L)
{
    drop_self(L);
    int n = dense_len(L, 1, "Random.Shuffle");
    lua_createtable(L, n, 0);
    for (int i = 1; i <= n; i++)
    {
        lua_rawgeti(L, 1, i);
        lua_rawseti(L, -2, i);
    }
    for (int i = n; i >= 2; i--) // Fisher-Yates over the dense copy
    {
        int j = int(roll(L, mod_of(L), stream_arg(L), 1, i));
        lua_rawgeti(L, -1, i);
        lua_rawgeti(L, -2, j);
        lua_rawseti(L, -3, i);
        lua_rawseti(L, -2, j);
    }
    return 1;
}

static void push_stream_table(lua_State* L, int idx, bool freeze)
{
    static const struct
    {
        const char* name;
        lua_CFunction fn;
    } kFns[] = {{"Roll", r_roll}, {"Chance", r_chance}, {"Pick", r_pick}, {"Shuffle", r_shuffle}};
    lua_createtable(L, 0, 5);
    for (const auto& f : kFns)
    {
        lua_pushnumber(L, idx);
        lua_pushvalue(L, -2);
        lua_pushcclosure(L, f.fn, f.name, 2);
        lua_setfield(L, -2, f.name);
    }
    if (freeze)
        lua_setreadonly(L, -1, 1);
}

static int r_stream(lua_State* L)
{
    if (lua_type(L, 1) == LUA_TTABLE) // Random:Stream(name)
        lua_remove(L, 1);
    size_t n;
    const char* name = luaL_checklstring(L, 1, &n);
    if (n == 0 || n > 64 || strlen(name) != n)
        luaL_error(L, "Random.Stream(name) needs a name of 1 to 64 characters");
    P3sMod* m = mod_of(L);
    if (m->inRule)
        luaL_error(L, "a rule can't use Random: a rule must give the same answer every time it is asked");
    push_stream_table(L, stream_index(L, m, name), true);
    return 1;
}

// math.random: the default stream (outside rules). random() = [0, 1) in steps of 2^-32; random(n); random(m, n).
static int m_random(lua_State* L)
{
    P3sMod* m = mod_of(L);
    int idx = stream_index(L, m, "default");
    switch (lua_gettop(L))
    {
    case 0:
        if (L->global->p3intonly)
            luaL_error(L, "math.random() gives a decimal, and this Orpheus uses whole numbers only: use math.random(n) or "
                          "Random.Roll(lo, hi)");
        lua_pushnumber(L, roll(L, m, idx, 0, 4294967295.0) / 4294967296.0);
        return 1;
    case 1:
        lua_pushnumber(L, roll(L, m, idx, 1, check_safe_int(L, 1, "math.random", "n")));
        return 1;
    default:
        lua_pushnumber(L, roll(L, m, idx, check_safe_int(L, 1, "math.random", "m"), check_safe_int(L, 2, "math.random", "n")));
        return 1;
    }
}

static void set_fn(lua_State* L, int t, const char* name, lua_CFunction fn)
{
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, t, name);
}

static int l_testhash(lua_State* L)
{
    P3sMod* m = mod_of(L);
    int n = lua_gettop(L);
    for (int i = 1; i <= n; i++)
    {
        uint8_t tag = uint8_t(lua_type(L, i));
        p4_content_digest_update(&m->hashCanon, &tag, 1);
        p4_content_digest_update(&m->hashRaw, &tag, 1);
        if (lua_type(L, i) == LUA_TNUMBER)
        {
            double v = lua_tonumber(L, i);
            uint64_t c = p3n_canon_bits(v), r = p3n_bits(v);
            uint8_t bc[8], br[8];
            for (int k = 0; k < 8; k++)
            {
                bc[k] = uint8_t(c >> (8 * k));
                br[k] = uint8_t(r >> (8 * k));
            }
            p4_content_digest_update(&m->hashCanon, bc, 8);
            p4_content_digest_update(&m->hashRaw, br, 8);
        }
        else if (lua_type(L, i) == LUA_TSTRING)
        {
            size_t len;
            const char* s = lua_tolstring(L, i, &len);
            uint8_t bl[8]; // length-framed (LE64 length, then the bytes): "ab","c" and "a","bc" differ
            for (int k = 0; k < 8; k++)
                bl[k] = uint8_t(uint64_t(len) >> (8 * k));
            p4_content_digest_update(&m->hashCanon, bl, 8);
            p4_content_digest_update(&m->hashRaw, bl, 8);
            p4_content_digest_update(&m->hashCanon, s, len);
            p4_content_digest_update(&m->hashRaw, s, len);
        }
        else if (lua_type(L, i) == LUA_TBOOLEAN)
        {
            uint8_t b = uint8_t(lua_toboolean(L, i));
            p4_content_digest_update(&m->hashCanon, &b, 1);
            p4_content_digest_update(&m->hashRaw, &b, 1);
        }
    }
    return 0;
}

static void open_profile(lua_State* L, bool testHash, bool intMode)
{
    static const lua_CFunction kOpen[] = {luaopen_base, luaopen_string, luaopen_table, luaopen_bit32, luaopen_utf8};
    for (lua_CFunction f : kOpen)
    {
        lua_pushcfunction(L, f, nullptr);
        lua_call(L, 0, 0);
    }
    int G = lua_gettop(L) + 1;
    lua_pushvalue(L, LUA_GLOBALSINDEX);

    // globals: keep the allowlist, replace the ones that would leak addresses or use the C library
    {
        const char* keep[sizeof kGlobals / sizeof kGlobals[0]];
        size_t nkeep = 0;
        for (const Names& n : kGlobals)
            if (!n.why)
                keep[nkeep++] = n.name;
        remove_fields(L, G, keep, nkeep);
    }
    set_fn(L, G, "tostring", l_tostring);
    set_fn(L, G, "tonumber", l_tonumber);
    set_fn(L, G, "print", l_print);
    set_fn(L, G, "setmetatable", l_setmetatable);
    set_fn(L, G, "Scale", l_scale);
    set_fn(L, G, "Percent", l_percent);
    wrap_field(L, G, "unpack", CH_UNPACK);

    lua_getfield(L, G, "string");
    int S = lua_gettop(L);
    remove_fields(L, S, kStringOk, sizeof kStringOk / sizeof kStringOk[0]);
    set_fn(L, S, "format", s_format);
    for (const char* f : {"byte", "find", "gmatch", "gsub", "lower", "match", "rep", "reverse", "sub", "upper", "split"})
        wrap_field(L, S, f, CH_STRLEN);
    lua_pop(L, 1);

    lua_getfield(L, G, "table");
    int T = lua_gettop(L);
    remove_fields(L, T, kTableOk, sizeof kTableOk / sizeof kTableOk[0]);
    for (const char* f : {"concat", "insert", "remove"})
        wrap_field(L, T, f, CH_TABLEN);
    for (const char* f : {"find", "maxn", "clear"}) // these scan the whole allocated table (or past the border)
        wrap_field(L, T, f, CH_TABSIZE);
    wrap_field(L, T, "sort", CH_SORT);
    wrap_field(L, T, "unpack", CH_UNPACK);
    wrap_field(L, T, "move", CH_MOVE);
    lua_pop(L, 1);

    lua_getfield(L, G, "utf8");
    int U = lua_gettop(L);
    for (const char* f : {"len", "offset", "codepoint"}) // O(length) scans
        wrap_field(L, U, f, CH_STRLEN);
    lua_pop(L, 1);

    lua_createtable(L, 0, 12);
    int M = lua_gettop(L);
    set_fn(L, M, "abs", m_abs);
    set_fn(L, M, "floor", m_floor);
    set_fn(L, M, "ceil", m_ceil);
    set_fn(L, M, "sqrt", m_sqrt);
    set_fn(L, M, "min", m_min);
    set_fn(L, M, "max", m_max);
    set_fn(L, M, "clamp", m_clamp);
    set_fn(L, M, "sign", m_sign);
    set_fn(L, M, "round", m_round);
    set_fn(L, M, "random", m_random);
    if (!intMode) // the integer-only profile has no decimal constants (absent, not hidden)
    {
        lua_pushnumber(L, p3n_from_bits(UINT64_C(0x7FF0000000000000)));
        lua_setfield(L, M, "huge");
        lua_pushnumber(L, p3n_from_bits(UINT64_C(0x400921FB54442D18)));
        lua_setfield(L, M, "pi");
    }
    lua_setfield(L, G, "math");

    lua_createtable(L, 0, 1);
    set_fn(L, lua_gettop(L), "SortedPairs", l_sortedpairs);
    lua_setfield(L, G, "Data");

    push_stream_table(L, 0, false); // stream 0 = "default", created first in p3s_mod_load; luaL_sandbox freezes it
    lua_pushcfunction(L, r_stream, "Stream");
    lua_setfield(L, -2, "Stream");
    lua_setfield(L, G, "Random");
    if (testHash)
        set_fn(L, G, "TestHash", l_testhash);
    lua_pop(L, 1); // G
}

// ---------------------------------------------------------------------------------------------------------------
// Sealing: freeze everything the module can reach (stateless callbacks and rules).

// Iterative (no C recursion: any nesting depth is fine) and kept in Lua tables (no C++ container is live across a
// Lua error). Runs under lua_cpcall in p3s_mod_load, so an error here is a load failure, never an unprotected abort.
static void deep_freeze(lua_State* L, int root)
{
    root = lua_absindex(L, root);
    lua_checkstack(L, 8);
    lua_createtable(L, 0, 0); // seen: object -> true
    int seen = lua_gettop(L);
    lua_createtable(L, 0, 0); // todo: a list used as a stack
    int todo = lua_gettop(L);
    int top = 0;
    lua_pushvalue(L, LUA_GLOBALSINDEX); // already frozen by luaL_sandbox
    lua_pushboolean(L, 1);
    lua_rawset(L, seen);
    lua_pushvalue(L, root);
    lua_rawseti(L, todo, ++top);
    auto push_todo = [&](int idx) {
        int t = lua_type(L, idx);
        if (t != LUA_TTABLE && t != LUA_TFUNCTION)
            return;
        lua_pushvalue(L, idx);
        lua_rawseti(L, todo, ++top);
    };
    while (top > 0)
    {
        lua_rawgeti(L, todo, top);
        lua_pushnil(L);
        lua_rawseti(L, todo, top--);
        int v = lua_gettop(L);
        lua_pushvalue(L, v);
        lua_rawget(L, seen);
        bool done = !lua_isnil(L, -1);
        lua_pop(L, 1);
        if (!done)
        {
            lua_pushvalue(L, v);
            lua_pushboolean(L, 1);
            lua_rawset(L, seen);
            if (lua_type(L, v) == LUA_TTABLE)
            {
                if (!lua_getreadonly(L, v))
                    lua_setreadonly(L, v, 1);
                lua_pushnil(L);
                while (lua_next(L, v))
                {
                    push_todo(-2);
                    push_todo(-1);
                    lua_pop(L, 1);
                }
                if (lua_getmetatable(L, v))
                {
                    push_todo(-1);
                    lua_pop(L, 1);
                }
            }
            else
            {
                for (int i = 1; lua_getupvalue(L, v, i); i++)
                {
                    push_todo(-1);
                    lua_pop(L, 1);
                }
            }
        }
        lua_settop(L, v - 1);
    }
    lua_settop(L, seen - 1);
}

// ---------------------------------------------------------------------------------------------------------------
// Host

extern "C" P3sHost* p3s_host_new(P3sSink sink, void* ud)
{
    P3sHost* h = new P3sHost();
    h->sink = sink;
    h->ud = ud;
    h->numbers = P3S_NUMBERS_DECIMAL;
    h->testHash = 0;
    return h;
}

extern "C" void p3s_host_enable_test_hash(P3sHost* host)
{
    host->testHash = 1;
}

extern "C" void p3s_mod_test_hash(const P3sMod* m, char canon[65], char raw[65])
{
    P4ContentDigest a = m->hashCanon, b = m->hashRaw;
    p4_content_digest_end(&a, canon);
    p4_content_digest_end(&b, raw);
}

extern "C" void p3s_host_set_numbers(P3sHost* host, int numbers)
{
    host->numbers = numbers;
}

extern "C" void p3s_host_free(P3sHost* host)
{
    for (P3sMod* m : host->mods)
    {
        if (m->L)
            lua_close(m->L);
        delete m;
    }
    delete host;
}

static void poison(P3sMod* m, int status, const std::string& reasonIn)
{
    // the script's own text is display detail: bounded (a huge error() argument must not become a huge log line)
    std::string reason = reasonIn.size() > kMaxReason ? reasonIn.substr(0, kMaxReason) + "..." : reasonIn;
    m->status = status;
    m->state = MOD_POISONED;
    m->reason = reason;
    // "file:line: text" -> "Display's script stopped (file:line): text."
    std::string where, text = reason;
    size_t c1 = reason.find(':');
    if (c1 != std::string::npos)
    {
        size_t c2 = reason.find(':', c1 + 1);
        if (c2 != std::string::npos && has_location(reason.c_str()))
        {
            where = reason.substr(0, c2);
            text = reason.substr(c2 + 1);
            while (!text.empty() && text[0] == ' ')
                text.erase(0, 1);
        }
    }
    if (status == P3S_INFRA)
    {
        m->message = "Orpheus stopped " + m->display + "'s script" + (where.empty() ? std::string() : " (" + where + ")") + ": " +
                     text + " (an infrastructure stop, not a game decision)";
        return;
    }
    const char* verb = status == P3S_CHECK ? "was refused" : m->loaded ? "stopped" : "stopped while starting";
    m->message = m->display + "'s script " + verb + (where.empty() ? std::string() : " (" + where + ")") + ": " + text;
    if (status == P3S_BUDGET)
        m->message += m->budgetHit == 2 ? " (limit " + std::to_string(m->workLimit) + " work units)"
                                         : " (limit " + std::to_string(m->stepLimit) + " steps)";
    if (status != P3S_CHECK)
        m->message += m->loaded ? ". Changes it already made and its data patches stay." : ". Its data patches stay.";
}

// Runs the function at the top of the stack (below it: nargs arguments) under the budgets. Returns status; leaves one
// result or nothing. Always called inside lua_cpcall (load_entry / call_entry): nothing here can abort the process.
static int run_protected(P3sMod* m, int nargs, int64_t steps, int64_t work)
{
    lua_State* L = m->L;
    int base = lua_gettop(L) - nargs; // the function
    lua_pushcfunction(L, p3_errfunc, "errfunc");
    lua_insert(L, base);
    global_State* g = L->global;
    m->budgetHit = 0;
    m->firstStop.clear();
    m->stepLimit = steps;
    m->workLimit = work;
    m->host->inVm = 1;
    L->p3steps = steps;
    g->p3work = work;
    int rc = lua_pcall(L, nargs, 1, base);
    int64_t leftSteps = L->p3steps, leftWork = g->p3work;
    L->p3steps = LUAI_P3_UNLIMITED;
    g->p3work = LUAI_P3_UNLIMITED;
    m->host->inVm = 0;
    if (m->budgetHit)
    {
        leftSteps = m->stepsLeftAtStop < 0 ? 0 : m->stepsLeftAtStop;
        leftWork = m->workLeftAtStop < 0 ? 0 : m->workLeftAtStop;
    }
    m->lastSteps = steps - (leftSteps < 0 ? 0 : leftSteps);
    m->lastWork = work - (leftWork < 0 ? 0 : leftWork);
    lua_remove(L, base); // errfunc
    // a budget stop or the memory cap ends the run even if the script's own pcall caught the error and it returned
    // normally (it can't: the stop is sticky, but the classification must not depend on that)
    if (rc == 0 && !m->oom && !m->budgetHit)
        return P3S_OK;
    std::string reason = rc != 0 && lua_isstring(L, -1) ? lua_tostring(L, -1) : "error";
    lua_pop(L, 1);
    if (m->oom)
        poison(m, P3S_INFRA, m->file + ": Orpheus ran out of memory for this mod");
    else if (m->budgetHit)
        poison(m, P3S_BUDGET, m->firstStop.empty() ? reason : m->firstStop);
    else
        poison(m, P3S_ERROR, reason);
    return m->status;
}

// Integer-only profile: every number constant of every function must be a safe whole number (a VM rule, enforced on the
// loaded prototypes, independent of the checker).
static bool constants_are_whole(lua_State* L, int idx)
{
    std::vector<const Proto*> todo; // no Lua error can happen while this vector lives (reads only)
    todo.push_back(clvalue(L->base + (idx - 1))->l.p);
    while (!todo.empty())
    {
        const Proto* p = todo.back();
        todo.pop_back();
        for (int i = 0; i < p->sizek; i++)
            if (ttisnumber(&p->k[i]) && !p3n_is_safe_int(nvalue(&p->k[i])))
                return false;
        for (int i = 0; i < p->sizep; i++)
            todo.push_back(p->p[i]);
    }
    return true;
}

struct LoadCtx
{
    P3sMod* m;
    const char* bc;
    size_t bcsize;
};

static int load_entry(lua_State* L)
{
    LoadCtx* c = static_cast<LoadCtx*>(lua_touserdata(L, 1));
    P3sMod* m = c->m;
    lua_settop(L, 0);
    L->global->p3exhausted = p3_exhausted;
    L->global->p3intonly = m->intMode;
    lua_checkstack(L, 48); // headroom for host pushes
    open_profile(L, m->host->testHash != 0, m->intMode != 0);
    // Random: a frozen table with the default stream's functions plus Stream (open_profile left it writable)
    luaL_sandbox(L); // freezes the globals and every library table, string metatable included

    // the script's own environment: writes land here (until sealed), reads fall through to the frozen globals.
    // It is never "safeenv", so fastcalls and import caching always take the ordinary path.
    lua_newtable(L);
    lua_newtable(L);
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    lua_setfield(L, -2, "__index");
    lua_setreadonly(L, -1, 1);
    lua_setmetatable(L, -2);
    lua_setsafeenv(L, -1, 0);
    int env = lua_gettop(L);

    char chunk[160];
    snprintf(chunk, sizeof chunk, "=%s", m->file.c_str());
    if (luau_load(L, chunk, c->bc, c->bcsize, env) != 0)
    {
        const char* msg = lua_isstring(L, -1) ? lua_tostring(L, -1) : "compile error";
        if (m->oom)
            poison(m, P3S_INFRA, m->file + ": Orpheus ran out of memory for this mod");
        else
            poison(m, P3S_CHECK, has_location(msg) ? std::string(msg) : m->file + ":1: " + msg);
        return 0;
    }
    if (m->intMode && !constants_are_whole(L, lua_gettop(L)))
    {
        poison(m, P3S_CHECK, m->file + ":1: decimals aren't available in this Orpheus (whole numbers only)");
        return 0;
    }
    if (run_protected(m, 0, m->limits.load_steps, m->limits.load_work) != P3S_OK)
        return 0;
    lua_settop(L, env);
    // seal: module tables and captures are frozen; globals and closed upvalues can't change any more
    deep_freeze(L, env);
    L->global->p3sealed = 1;
    m->envRef = lua_ref(L, env);
    m->loaded = 1;
    lua_settop(L, 0);
    return 0;
}

static size_t sat_add(size_t a, size_t b)
{
    return a + b < a ? SIZE_MAX : a + b;
}
static size_t sat_mul(size_t a, size_t b)
{
    return b && a > SIZE_MAX / b ? SIZE_MAX : a * b;
}

extern "C" P3sMod* p3s_mod_load(P3sHost* host, const char* mod_id, const char* display, uint64_t run_seed, const P3sLimits* limits,
    const char* file, const char* source, size_t len)
{
    FpGuard fp;
    host->hostFp = fp.saved;
    P3sMod* m = new P3sMod();
    host->mods.push_back(m);
    m->host = host;
    m->id = mod_id;
    m->display = display;
    m->file = file;
    m->seed = run_seed;
    m->limits = *limits;
    m->L = nullptr;
    m->envRef = 0;
    m->state = MOD_RUNNING;
    m->status = P3S_OK;
    m->budgetHit = m->oom = m->inRule = 0;
    m->heap = 0;
    m->lastSteps = m->lastWork = 0;
    m->stepLimit = m->workLimit = 0;
    m->stepsLeftAtStop = m->workLeftAtStop = 0;
    m->reported = 0;
    m->loaded = 0;
    m->intMode = host->numbers == P3S_NUMBERS_INTEGER;
    m->bcSize = 0;
    m->bcDigest[0] = 0;
    m->streams.push_back({"default", 0});

    p4_content_digest_begin(&m->hashCanon);
    p4_content_digest_begin(&m->hashRaw);
    std::vector<Diag> diags = check_source(source, len, host->numbers, host->testHash != 0);
    if (!diags.empty())
    {
        poison(m, P3S_CHECK, std::string(file) + ":" + std::to_string(diags[0].line) + ": " + diags[0].text);
        for (size_t i = 0; i < diags.size(); i++)
            emit(host, std::string("check ") + mod_id + " " + file + ":" + std::to_string(diags[i].line) + ": " + diags[i].text);
        return m;
    }

    size_t bcsize = 0;
    char* bc = compile(source, len, &bcsize);
    m->bcSize = bcsize;
    p4_content_digest(bc, bcsize, m->bcDigest);
    // the memory cap must be out of reach of every script on every target (work units bound real bytes): refuse
    // limits that don't guarantee it, deterministically (from the bytecode size and the limits only)
    size_t need = sat_add(sat_add(kHeapBase, sat_mul(kBytesPerBytecode, bcsize)),
        sat_mul(kBytesPerWork, sat_add(size_t(limits->load_work > 0 ? limits->load_work : 0), size_t(limits->call_work > 0 ? limits->call_work : 0))));
    if (limits->heap_bytes < need)
    {
        free(bc);
        poison(m, P3S_INFRA, std::string(file) + ": its memory cap (" + std::to_string(limits->heap_bytes) +
                                 " bytes) is below what its work limits can use (" + std::to_string(need) + " bytes)");
        return m;
    }

    lua_State* L = lua_newstate(p3_alloc, m);
    if (!L)
    {
        free(bc);
        poison(m, P3S_INFRA, std::string(file) + ": Orpheus ran out of memory for this mod");
        return m;
    }
    m->L = L;
    lua_callbacks(L)->userdata = m;
    LoadCtx ctx = {m, bc, bcsize};
    int st = lua_cpcall(L, load_entry, &ctx);
    free(bc);
    if (st != 0 && m->state == MOD_RUNNING) // a Lua error outside the script's run (setup or sealing): out of memory
        poison(m, P3S_INFRA, m->file + ": Orpheus couldn't set up this mod (out of memory)");
    lua_settop(L, 0);
    return m;
}

extern "C" void p3s_mod_bytecode_digest(const P3sMod* m, char hex[65])
{
    memcpy(hex, m->bcDigest, 65);
}

extern "C" void p3s_mod_depends(P3sMod* dependent, P3sMod* on)
{
    dependent->dependsOn.push_back(on);
}

struct CallCtx
{
    P3sMod* m;
    const char* fn;
    const double* args;
    int nargs, rule, rc, noFn, hasRet;
    double ret;
};

static int call_entry(lua_State* L)
{
    CallCtx* c = static_cast<CallCtx*>(lua_touserdata(L, 1));
    P3sMod* m = c->m;
    lua_settop(L, 0);
    // garbage of earlier calls never brings the cap within reach of this call's work limit (GC is unobservable)
    size_t callBytes = sat_mul(kBytesPerWork, size_t(m->limits.call_work > 0 ? m->limits.call_work : 0));
    if (m->heap > m->limits.heap_bytes - (callBytes < m->limits.heap_bytes ? callBytes : m->limits.heap_bytes))
        lua_gc(L, LUA_GCCOLLECT, 0);
    lua_getref(L, m->envRef);
    lua_getfield(L, -1, c->fn);
    lua_remove(L, -2);
    if (lua_type(L, -1) != LUA_TFUNCTION)
    {
        c->noFn = 1;
        return 0;
    }
    lua_checkstack(L, c->nargs + 4);
    for (int i = 0; i < c->nargs; i++)
        lua_pushnumber(L, c->args[i]);
    m->inRule = c->rule;
    c->rc = run_protected(m, c->nargs, m->limits.call_steps, m->limits.call_work);
    m->inRule = 0;
    if (c->rc == P3S_OK && lua_type(L, -1) == LUA_TNUMBER)
    {
        c->ret = lua_tonumber(L, -1);
        c->hasRet = 1;
    }
    return 0;
}

extern "C" int p3s_call(P3sMod* m, const char* fn, const double* args, int nargs, int rule, double* ret, int* has_ret)
{
    if (has_ret)
        *has_ret = 0;
    if (m->state != MOD_RUNNING || !m->L)
    {
        m->lastSteps = m->lastWork = 0;
        return P3S_STOPPED;
    }
    FpGuard fp;
    m->host->hostFp = fp.saved;
    if (m->intMode)
        for (int i = 0; i < nargs; i++)
            if (!p3n_is_safe_int(args[i]))
            {
                m->lastSteps = m->lastWork = 0;
                poison(m, P3S_INFRA, m->file + ": the game passed a decimal to a whole-number script");
                return m->status;
            }
    lua_State* L = m->L;
    CallCtx c = {m, fn, args, nargs, rule, P3S_OK, 0, 0, 0.0};
    int st = lua_cpcall(L, call_entry, &c);
    m->inRule = 0;
    m->host->inVm = 0;
    L->p3steps = LUAI_P3_UNLIMITED;
    L->global->p3work = LUAI_P3_UNLIMITED;
    lua_settop(L, 0);
    if (st != 0)
    {
        if (m->state == MOD_RUNNING)
            poison(m, P3S_INFRA, m->file + ": Orpheus couldn't call this mod (out of memory)");
        return m->status;
    }
    if (c.noFn)
    {
        m->lastSteps = m->lastWork = 0;
        poison(m, P3S_ERROR, m->file + ":1: the script has no function named " + fn);
        return m->status;
    }
    if (c.rc != P3S_OK)
        return c.rc;
    if (c.hasRet && ret)
    {
        *ret = c.ret;
        if (has_ret)
            *has_ret = 1;
    }
    m->status = P3S_OK;
    return P3S_OK;
}

extern "C" int p3s_mod_status(const P3sMod* m)
{
    return m->status;
}
extern "C" const char* p3s_mod_message(const P3sMod* m)
{
    return m->message.c_str();
}
extern "C" int p3s_mod_running(const P3sMod* m)
{
    return m->state == MOD_RUNNING;
}
extern "C" int64_t p3s_mod_last_steps(const P3sMod* m)
{
    return m->lastSteps;
}
extern "C" int64_t p3s_mod_last_work(const P3sMod* m)
{
    return m->lastWork;
}
extern "C" uint64_t p3s_mod_stream_counter(const P3sMod* m, const char* name)
{
    for (const Stream& s : m->streams)
        if (s.name == name)
            return s.counter;
    return 0;
}

extern "C" int p3s_safe_point(P3sHost* host)
{
    int stopped = 0;
    for (P3sMod* m : host->mods)
        if (m->state == MOD_POISONED)
        {
            m->state = MOD_STOPPED;
            stopped++;
        }
    bool changed = true;
    while (changed)
    {
        changed = false;
        for (P3sMod* m : host->mods)
        {
            if (m->state != MOD_RUNNING)
                continue;
            for (P3sMod* d : m->dependsOn)
                if (d->state == MOD_STOPPED)
                {
                    m->state = MOD_STOPPED;
                    m->status = P3S_STOPPED;
                    m->message = m->display + "'s script stopped because " + d->display + " (which it needs) stopped.";
                    stopped++;
                    changed = true;
                    break;
                }
        }
    }
    for (P3sMod* m : host->mods)
        if (m->state == MOD_STOPPED && !m->reported)
        {
            m->reported = 1;
            emit(host, "stop " + m->id + ": " + m->message);
            if (m->L)
            {
                lua_close(m->L); // detach: no callback of this mod runs again
                m->L = nullptr;
            }
        }
    return stopped;
}
