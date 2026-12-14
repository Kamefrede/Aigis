// The same bench loops as `p3script_test bench`, on the unmodified upstream Luau VM (no metering, no profile): the
// difference is the cost of metering steps and work inside the interpreter. Timing only, never part of a transcript.
#include "lua.h"
#include "lualib.h"
#include "luacode.h"

#include <algorithm>
#include <chrono>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double now_s()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static void bench_one(const char* label, const char* body)
{
    lua_State* L = luaL_newstate();
    luaL_openlibs(L);
    lua_CompileOptions opts;
    memset(&opts, 0, sizeof opts);
    opts.optimizationLevel = 1;
    opts.debugLevel = 1;
    size_t n = 0;
    char* bc = luau_compile(body, strlen(body), &opts, &n);
    // a fresh non-safeenv environment, as the profile host uses (fastcalls take the ordinary path)
    lua_newtable(L);
    lua_newtable(L);
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    int env = lua_gettop(L);
    if (luau_load(L, "=bench.luau", bc, n, env) != 0 || lua_pcall(L, 0, 0, 0) != 0)
    {
        printf("vanilla %s FAILED %s\n", label, lua_tostring(L, -1));
        return;
    }
    free(bc);
    double best = 1e30;
    for (int rep = 0; rep < 5; rep++)
    {
        lua_getfield(L, env, "Run");
        double t0 = now_s();
        if (lua_pcall(L, 0, 1, 0) != 0)
        {
            printf("vanilla %s FAILED %s\n", label, lua_tostring(L, -1));
            break;
        }
        double t1 = now_s();
        lua_pop(L, 1);
        best = std::min(best, t1 - t0);
    }
    printf("vanilla %-10s best=%.4fs\n", label, best);
    lua_close(L);
}

int main()
{
    bench_one("arith", "function Run() local s = 0 for i = 1, 3000000 do s = s + i * 1.3 end return s end");
    bench_one("calls", "local function f(x) return x + 1 end function Run() local s = 0 for i = 1, 1000000 do s = f(s) end return s end");
    bench_one("tables", "function Run() local t for i = 1, 300000 do t = {i, i, i} end return #t end");
    bench_one("strings", "function Run() local s for i = 1, 200000 do s = 'k' .. i end return #s end");
    bench_one("closures", "function Run() local f for i = 1, 300000 do local j = i f = function() return j end end return f() end");
    return 0;
}
