/* lcm_lua.c - Lua 5.4 binding for Luacousma (require "luacousma"). */
#include "lauxlib.h"
#include "lcm_engine.h"
#include "lua.h"
#include <string.h>

#ifndef LCM_VARIANT
#define LCM_VARIANT "generic"
#endif
#ifdef LCM_LUA_EMBEDDED
#define LCM_LUA_KIND "embedded"
#else
#define LCM_LUA_KIND "linked"
#endif
#ifdef _WIN32
#define LCM_EXPORT __declspec(dllexport)
#else
#define LCM_EXPORT __attribute__((visibility("default")))
#endif

#define SOUND_MT  "luacousma.sound"
#define GUARD_KEY "luacousma.guard"

typedef struct { int acquired; } lcm_guard;      /* one per Lua state; its address is the owner key */
typedef struct { lcm_handle h; } lcm_sound_ud;

static lcm_guard *guard(lua_State *L) {
    lua_getfield(L, LUA_REGISTRYINDEX, GUARD_KEY);
    lcm_guard *g = (lcm_guard *)lua_touserdata(L, -1);
    lua_pop(L, 1);
    return g;
}

/* Runs when the Lua state closes (script stop/reload). Finalizers run in reverse creation order and
 * the guard is created after package's CLIBS table, so audio is fully stopped before the DLL unloads. */
static int guard_gc(lua_State *L) {
    lcm_guard *g = (lcm_guard *)lua_touserdata(L, 1);
    if (g && g->acquired) {
        g->acquired = 0;
        lcm_stop_owner(g);
        lcm_engine_release();
    }
    return 0;
}

static int ensure_open(lua_State *L, const lcm_open_opts *o, char *err, size_t errsz) {
    lcm_guard *g = guard(L);
    if (g->acquired) return 0;
    if (lcm_engine_acquire(o, err, errsz) != 0) return -1;
    g->acquired = 1;
    return 0;
}

/* Optional integer field of the table at index t; raises unless an integer in [lo, hi]. */
static int opt_int(lua_State *L, int t, const char *name, lua_Integer lo, lua_Integer hi, lua_Integer *out) {
    lua_getfield(L, t, name);
    int present = !lua_isnil(L, -1);
    if (present) {
        int isint = 0;
        lua_Integer v = lua_tointegerx(L, -1, &isint);
        if (!isint || v < lo || v > hi)
            return luaL_error(L, "luacousma: '%s' must be an integer in %I..%I", name, lo, hi);
        *out = v;
    }
    lua_pop(L, 1);
    return present;
}

static int push_fail(lua_State *L, const char *msg) {
    lua_pushnil(L);
    lua_pushstring(L, msg);
    return 2;
}

/* ---- module functions ---- */

static int l_open(lua_State *L) {
    lcm_open_opts o;
    memset(&o, 0, sizeof o);
    if (!lua_isnoneornil(L, 1)) {
        lua_Integer v;
        luaL_checktype(L, 1, LUA_TTABLE);
        if (opt_int(L, 1, "sample_rate", 8000, 384000, &v)) o.sample_rate = (uint32_t)v;
        if (opt_int(L, 1, "max_sounds", 1, LCM_MAX_SOUNDS_LIMIT, &v)) o.max_sounds = (uint32_t)v;
        lua_getfield(L, 1, "backend");
        if (!lua_isnil(L, -1)) {
            const char *b = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            if (strcmp(b, "default") == 0) o.backend = LCM_BACKEND_DEFAULT;
            else if (strcmp(b, "null") == 0) o.backend = LCM_BACKEND_NULL;
            else if (strcmp(b, "nodevice") == 0) o.backend = LCM_BACKEND_NODEVICE;
            else return luaL_error(L, "luacousma: 'backend' must be \"default\", \"null\" or \"nodevice\"");
        }
        lua_pop(L, 1);
    }
    char err[LCM_ERRSZ];
    if (ensure_open(L, &o, err, sizeof err) != 0) return push_fail(L, err);
    lua_pushboolean(L, 1);
    return 1;
}

static int l_close(lua_State *L) {
    lcm_guard *g = guard(L);
    if (g->acquired) {
        g->acquired = 0;
        lcm_stop_owner(g);
        lcm_engine_release();
    }
    return 0;
}

static int l_play(lua_State *L) {
    const char *path = luaL_checkstring(L, 1);
    lcm_play_opts o;
    memset(&o, 0, sizeof o);
    o.volume = 1.0f;
    if (!lua_isnoneornil(L, 2)) {
        lua_Integer v;
        luaL_checktype(L, 2, LUA_TTABLE);
        lua_getfield(L, 2, "loop");
        if (!lua_isnil(L, -1)) {
            if (lua_type(L, -1) != LUA_TBOOLEAN) return luaL_error(L, "luacousma: 'loop' must be a boolean");
            o.loop = lua_toboolean(L, -1);
        }
        lua_pop(L, 1);
        if (opt_int(L, 2, "loop_start", 0, LUA_MAXINTEGER, &v)) { o.has_loop_start = 1; o.loop_start = (uint64_t)v; }
        if (opt_int(L, 2, "loop_end", 0, LUA_MAXINTEGER, &v)) { o.has_loop_end = 1; o.loop_end = (uint64_t)v; }
        lua_getfield(L, 2, "volume");
        if (!lua_isnil(L, -1)) {
            if (lua_type(L, -1) != LUA_TNUMBER) return luaL_error(L, "luacousma: 'volume' must be a number");
            o.volume = (float)lua_tonumber(L, -1);
        }
        lua_pop(L, 1);
    }
    char err[LCM_ERRSZ], warn[LCM_ERRSZ];
    if (ensure_open(L, NULL, err, sizeof err) != 0) return push_fail(L, err);
    o.owner = guard(L);
    lcm_handle h;
    if (lcm_play(path, &o, &h, err, sizeof err, warn, sizeof warn) != 0) return push_fail(L, err);
    lcm_sound_ud *u = (lcm_sound_ud *)lua_newuserdatauv(L, sizeof *u, 0);
    u->h = h;
    luaL_setmetatable(L, SOUND_MT);
    if (warn[0]) { lua_pushstring(L, warn); return 2; }
    return 1;
}

static int l_stop_all(lua_State *L) { lcm_stop_owner(guard(L)); return 0; }
static int l_set_volume(lua_State *L) { lcm_set_master_volume((float)luaL_checknumber(L, 1)); return 0; }
static int l_get_volume(lua_State *L) { lua_pushnumber(L, lcm_get_master_volume()); return 1; }

static int l_version(lua_State *L) {
    lua_pushstring(L, "luacousma " LCM_VERSION " (" LUA_RELEASE " " LCM_LUA_KIND ")");
    return 1;
}

/* test hooks (nodevice backend) */
static int l_pump(lua_State *L) {
    lua_Integer n = luaL_checkinteger(L, 1);
    float peak = 0.0f;
    int64_t got = n > 0 ? lcm_engine_pump((uint64_t)n, &peak) : -1;
    if (got < 0) return luaL_error(L, "luacousma: _pump needs an open 'nodevice' engine and a positive frame count");
    lua_pushinteger(L, (lua_Integer)got);
    lua_pushnumber(L, peak);
    return 2;
}
static int l_live(lua_State *L) { lua_pushinteger(L, (lua_Integer)lcm_live_count()); return 1; }

/* ---- sound methods ---- */

static lcm_handle checkh(lua_State *L) { return ((lcm_sound_ud *)luaL_checkudata(L, 1, SOUND_MT))->h; }
static const char *const STATE_NAMES[] = { "stopped", "playing", "paused" };

static int s_stop(lua_State *L) { lcm_stop(checkh(L)); return 0; }
static int s_pause(lua_State *L) { lcm_pause(checkh(L)); return 0; }
static int s_resume(lua_State *L) { lcm_resume(checkh(L)); return 0; }
static int s_state(lua_State *L) { lua_pushstring(L, STATE_NAMES[lcm_get_state(checkh(L))]); return 1; }
static int s_is_playing(lua_State *L) { lua_pushboolean(L, lcm_get_state(checkh(L)) == LCM_PLAYING); return 1; }

static int s_set_volume(lua_State *L) {
    lcm_handle h = checkh(L);
    lcm_set_volume(h, (float)luaL_checknumber(L, 2));
    return 0;
}

static int s_get_volume(lua_State *L) {
    float v;
    if (lcm_get_volume(checkh(L), &v)) lua_pushnumber(L, v); else lua_pushnil(L);
    return 1;
}

static int s_position(lua_State *L) {
    double s;
    if (lcm_get_position(checkh(L), &s)) lua_pushnumber(L, s); else lua_pushnil(L);
    return 1;
}

static int s_length(lua_State *L) {
    double s;
    if (lcm_get_length(checkh(L), &s)) lua_pushnumber(L, s); else lua_pushnil(L);
    return 1;
}

static int s_loop_points(lua_State *L) {
    uint64_t a, b;
    if (lcm_get_loop_points(checkh(L), &a, &b)) {
        lua_pushinteger(L, (lua_Integer)a);
        lua_pushinteger(L, (lua_Integer)b);
    } else {
        lua_pushnil(L);
        lua_pushnil(L);
    }
    return 2;
}

static int s_tostring(lua_State *L) {
    lua_pushfstring(L, "luacousma.sound (%s)", STATE_NAMES[lcm_get_state(checkh(L))]);
    return 1;
}

static const luaL_Reg module_funcs[] = {
    { "open", l_open }, { "close", l_close }, { "play", l_play }, { "stop_all", l_stop_all },
    { "set_volume", l_set_volume }, { "get_volume", l_get_volume }, { "version", l_version },
    { "_pump", l_pump }, { "_live", l_live }, { NULL, NULL }
};

static const luaL_Reg sound_methods[] = {
    { "stop", s_stop }, { "pause", s_pause }, { "resume", s_resume }, { "state", s_state },
    { "is_playing", s_is_playing }, { "set_volume", s_set_volume }, { "get_volume", s_get_volume },
    { "position", s_position }, { "length", s_length }, { "loop_points", s_loop_points }, { NULL, NULL }
};

LCM_EXPORT int luaopen_luacousma(lua_State *L) {
    lua_getglobal(L, "_VERSION");
    const char *v = lua_tostring(L, -1);
    if (!v || strcmp(v, "Lua 5.4") != 0)
        return luaL_error(L, "luacousma (%s build) requires Lua 5.4, found %s; see README \"Rebuilding\"",
                          LCM_VARIANT, v ? v : "unknown");
    lua_pop(L, 1);

    lua_getfield(L, LUA_REGISTRYINDEX, GUARD_KEY);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lcm_guard *g = (lcm_guard *)lua_newuserdatauv(L, sizeof *g, 0);
        g->acquired = 0;
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, guard_gc);
        lua_setfield(L, -2, "__gc");
        lua_setmetatable(L, -2);
        lua_setfield(L, LUA_REGISTRYINDEX, GUARD_KEY);
    } else {
        lua_pop(L, 1);
    }

    if (luaL_newmetatable(L, SOUND_MT)) {
        luaL_newlib(L, sound_methods);
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, s_tostring);
        lua_setfield(L, -2, "__tostring");
    }
    lua_pop(L, 1);

    luaL_newlib(L, module_funcs);
    return 1;
}
