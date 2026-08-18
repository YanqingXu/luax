# ADR-0001: No Lua/Luau C embedding ABI

Status: Accepted
Date: 2026-08-18

## Context

YanLua currently publishes the Lua 5.1 stack API and 143 DLL exports. Luau also exposes a Lua-shaped C interface. Both contracts encode untyped stack indices, raw state pointers, integer result counts, callbacks with C linkage and lifetimes that are too weak for YanGameServer's typed Actor and budget model.

## Decision

Luax exposes only a C++23 source API under namespace `luax`. Public and installed headers must not expose `lua_State`, `lua_CFunction`, `lua_Reader`, `lua_Writer`, `lua_Hook`, `LUA_API`, stack indices or `lua_*`/`luaL_*` entry points. Host calls use typed argument/result objects and explicit ownership.

Lua C modules, `luaopen_*`, LuaRocks native modules and ABI compatibility with Lua or Luau are out of scope. “No C ABI” applies to the scripting embedding boundary; it does not forbid private calls to operating-system or standard-library C interfaces.

Through M1/M2, the imported YanLua API may remain in test-only or explicitly transitional targets as a differential oracle. New product code may not depend on it. M3 deletes the headers, implementations, consumers, module loader and export target.

## Consequences

- Embedders rebuild against compatible Luax headers; pre-v1 binary ABI stability is not promised.
- Existing YanLua integrations migrate through a C++ adapter, not a compatibility shim.
- Standard libraries and callbacks must move to typed call frames before the old API can be deleted.

## Verification

M3 scans installed headers, product sources, CMake targets and final symbols. The gate is zero public Lua ABI types, zero product `extern "C"` Lua embedding entries, zero `lua_*`/`luaL_*`/`luau_*` exports and zero product C sources.
