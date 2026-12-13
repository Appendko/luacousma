/*
 * dualvm.c - feasibility spike.
 *
 * Question: can a Lua C module that statically embeds its OWN copy of
 * Lua 5.4.7 safely operate on a lua_State owned by a host (mGBA) that has a
 * separate, statically-linked copy of Lua 5.4.7 and exports no Lua symbols?
 *
 * Each function below exercises one risk area. Every call into lua_* here
 * runs the module's copy of the Lua core against the host's state.
 */
#include "lua.h"
#include "lauxlib.h"
#include <string.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT
#endif

static int g_gc_count = 0;   /* how many of our userdata were finalized */

/* info() -> our LUA_RELEASE, lua_version(L) seen by our copy */
static int l_info(lua_State *L) {
    lua_pushstring(L, LUA_RELEASE);
    lua_pushnumber(L, lua_version(L));
    return 2;
}

/* alloc_stress(n) -> checksum. Allocates tables, short/long strings,
 * closures; keeps some alive in a result table, drops the rest, steps GC. */
static int l_closure_add(lua_State *L) {
    lua_Integer base = lua_tointeger(L, lua_upvalueindex(1));
    lua_pushinteger(L, base + luaL_checkinteger(L, 1));
    return 1;
}
static int l_alloc_stress(lua_State *L) {
    lua_Integer n = luaL_checkinteger(L, 1);
    lua_Integer sum = 0;
    char big[512];
    memset(big, 'x', sizeof big);
    lua_createtable(L, 0, 0);                    /* keep table */
    for (lua_Integer i = 1; i <= n; ++i) {
        lua_createtable(L, 4, 4);                /* t */
        lua_pushfstring(L, "key%d", (int)(i % 97));   /* short, interned */
        lua_pushinteger(L, i);
        lua_settable(L, -3);
        lua_pushlstring(L, big, sizeof big - (size_t)(i % 50)); /* long str */
        lua_rawseti(L, -2, 1);
        lua_pushinteger(L, i);
        lua_pushcclosure(L, l_closure_add, 1);
        lua_setfield(L, -2, "f");
        /* read back through the table */
        lua_getfield(L, -1, "f");
        lua_pushinteger(L, 1);
        lua_call(L, 1, 1);
        sum += lua_tointeger(L, -1);
        lua_pop(L, 1);
        if (i % 10 == 0) lua_rawseti(L, -2, (lua_Integer)lua_rawlen(L, -2) + 1);
        else lua_pop(L, 1);
        if (i % 1000 == 0) lua_gc(L, LUA_GCSTEP, 0);
    }
    lua_pushinteger(L, sum);
    lua_insert(L, -2);
    return 2;                                    /* sum, kept-table */
}

/* new_obj(v) -> userdata with __gc (counted) and __index:get() */
static int l_obj_gc(lua_State *L) { (void)L; ++g_gc_count; return 0; }
static int l_obj_get(lua_State *L) {
    lua_Integer *p = (lua_Integer *)luaL_checkudata(L, 1, "dualvm.obj");
    lua_pushinteger(L, *p);
    return 1;
}
static int l_new_obj(lua_State *L) {
    lua_Integer v = luaL_checkinteger(L, 1);
    lua_Integer *p = (lua_Integer *)lua_newuserdatauv(L, sizeof *p, 1);
    *p = v;
    if (luaL_newmetatable(L, "dualvm.obj")) {
        lua_pushcfunction(L, l_obj_gc);  lua_setfield(L, -2, "__gc");
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, l_obj_get); lua_setfield(L, -2, "get");
        lua_setfield(L, -2, "__index");
    }
    lua_setmetatable(L, -2);
    return 1;
}
static int l_gc_count(lua_State *L) { lua_pushinteger(L, g_gc_count); return 1; }

/* full_gc() -> runs a full collection with OUR copy of the collector */
static int l_full_gc(lua_State *L) {
    lua_gc(L, LUA_GCCOLLECT);
    lua_pushinteger(L, lua_gc(L, LUA_GCCOUNT));
    return 1;
}

/* call(fn, ...) -> calls a host Lua function from our C frame */
static int l_call(lua_State *L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

/* throw(msg): error raised by OUR luaD_throw, caught by HOST's pcall */
static int l_throw(lua_State *L) {
    return luaL_error(L, "dualvm: %s", luaL_checkstring(L, 1));
}

/* pcall_c(fn) -> ok, err : OUR lua_pcall catches an error thrown by HOST */
static int l_pcall_c(lua_State *L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    int st = lua_pcall(L, 0, 1, 0);
    lua_pushboolean(L, st == LUA_OK);
    lua_insert(L, -2);
    return 2;
}

/* buffer(n) -> string of n bytes built with luaL_Buffer (box userdata path) */
static int l_buffer(lua_State *L) {
    lua_Integer n = luaL_checkinteger(L, 1);
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (lua_Integer i = 0; i < n; ++i) luaL_addchar(&b, (char)('a' + i % 26));
    luaL_pushresult(&b);
    return 1;
}

/* resume(co) : OUR lua_resume drives a host-created coroutine */
static int l_resume(lua_State *L) {
    lua_State *co = lua_tothread(L, 1);
    luaL_argcheck(L, co != NULL, 1, "coroutine expected");
    int nres = 0;
    int st = lua_resume(co, L, 0, &nres);
    lua_pushinteger(L, st);
    if (nres > 0) { lua_xmove(co, L, 1); lua_pop(co, nres - 1); }
    else lua_pushnil(L);
    return 2;
}

static const luaL_Reg funcs[] = {
    {"info", l_info}, {"alloc_stress", l_alloc_stress}, {"new_obj", l_new_obj},
    {"gc_count", l_gc_count}, {"full_gc", l_full_gc}, {"call", l_call},
    {"throw", l_throw}, {"pcall_c", l_pcall_c}, {"buffer", l_buffer},
    {"resume", l_resume}, {NULL, NULL}
};

EXPORT int luaopen_dualvm(lua_State *L) {
    luaL_newlib(L, funcs);
    return 1;
}
