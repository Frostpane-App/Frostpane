#pragma once
// Minimal declarations of the Lua 5.5 C API used by Frostpane (linked against lua55.dll).
#include <cstddef>
extern "C" {
struct lua_State;
struct lua_Debug;
using lua_CFunction = int (*)(lua_State*);
using lua_Hook = void (*)(lua_State*, lua_Debug*);
using lua_Alloc = void* (*)(void*, void*, size_t, size_t);
lua_State* lua_newstate(lua_Alloc, void*, unsigned seed);
void lua_close(lua_State*);
void lua_settop(lua_State*, int);
int lua_type(lua_State*, int);
int lua_next(lua_State*, int);
int lua_getfield(lua_State*, int, const char*);
int lua_setmetatable(lua_State*, int);
int luaL_getmetafield(lua_State*, int, const char*);
void luaL_checktype(lua_State*, int, int);
int lua_getglobal(lua_State*, const char*);
void lua_setglobal(lua_State*, const char*);
void lua_setfield(lua_State*, int, const char*);
void lua_createtable(lua_State*, int, int);
void lua_pushnil(lua_State*);
void lua_pushnumber(lua_State*, double);
void lua_pushboolean(lua_State*, int);
const char* lua_pushstring(lua_State*, const char*);
void lua_pushinteger(lua_State*, long long);
void lua_pushcclosure(lua_State*, lua_CFunction, int);
const char* lua_tolstring(lua_State*, int, size_t*);
void lua_callk(lua_State*, int nargs, int nresults, ptrdiff_t ctx, void* k);
int lua_toboolean(lua_State*, int);
void lua_seti(lua_State*, int, long long);
int lua_pcallk(lua_State*, int nargs, int nresults, int msgh, ptrdiff_t ctx, void* k);
void lua_sethook(lua_State*, lua_Hook, int mask, int count);
int luaL_loadbufferx(lua_State*, const char*, size_t, const char* name, const char* mode);
void luaL_requiref(lua_State*, const char*, lua_CFunction, int global);
const char* luaL_checklstring(lua_State*, int, size_t*);
double luaL_checknumber(lua_State*, int);
long long luaL_checkinteger(lua_State*, int);
const char* luaL_tolstring(lua_State*, int, size_t*);
int luaL_error(lua_State*, const char*, ...);
int luaopen_base(lua_State*);
int luaopen_table(lua_State*);
int luaopen_string(lua_State*);
int luaopen_math(lua_State*);
int luaopen_utf8(lua_State*);
}
