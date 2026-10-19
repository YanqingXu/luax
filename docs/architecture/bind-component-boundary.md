---
status: current
verified_against: CMakeLists.txt; cmake/LuaxConfig.cmake.in; include/luax/bind/Bind.hpp; include/luax/bind/AsyncReturn.hpp; include/luax/bind/AsyncCompletion.hpp; include/luax/bind/Class.hpp; include/luax/bind/Function.hpp; include/luax/bind/FunctionTraits.hpp; include/luax/bind/Overload.hpp; include/luax/bind/ValueCodec.hpp; include/luax/bind/ReturnCodec.hpp; tools/verify_bind_component_contract.py; tools/verify_bind_async_return.py; tools/verify_bind_async_completion.py; tools/verify_luax_installed_sdk.py; tests/contract/luax_bind_surface_contract.cpp; tests/contract/luax_bind_function_traits_contract.cpp; tests/contract/luax_bind_value_codec_contract.cpp; tests/contract/luax_bind_function_contract.cpp; tests/contract/luax_bind_overload_contract.cpp; tests/contract/luax_bind_class_contract.cpp; tests/contract/luax_bind_async_return_contract.cpp; tests/contract/luax_bind_async_completion_contract.cpp; tests/packaging/consumer/
last_checked: 2026-10-19
owner: BIND-101
---

# BIND-101: Luax::Bind component boundary

## Result

`Luax::Bind` is an optional C++23 `INTERFACE` target exported by both the source tree and the installed SDK. It is a
header-only layer over the public `Luax::Host` contract; it does not own a translation unit, link a VM/compiler target,
or create a second callback/runtime boundary. The public umbrella is `<luax/bind/Bind.hpp>`; BIND-102 adds the
standalone `<luax/bind/FunctionTraits.hpp>` compile-time signature surface, BIND-103 adds strict
`<luax/bind/ValueCodec.hpp>` and `<luax/bind/ReturnCodec.hpp>` conversion surfaces, and BIND-104 adds
`<luax/bind/Function.hpp>` typed lowering and protected-call templates; BIND-105 adds deterministic
`<luax/bind/Overload.hpp>` selection, and BIND-300 adds the value-only handle-class DSL in
`<luax/bind/Class.hpp>`.

BIND-101 established the component boundary only. BIND-102 supplies callable traits and strict explicit signatures;
BIND-103 supplies value/return codecs with RuntimeConfig-derived limits and transactional results; BIND-104 lowers
them to the existing `HostFunction` and provides typed `callAs`; BIND-105 supplies order-independent,
fail-closed overload resolution; BIND-200 supplies the shared meter; and BIND-300 supplies handle classes.
`BIND-401/402` add the explicit `AsyncReturnCodec<T>` approval point and lower only to the existing structured Host
suspension path; `BIND-403` adds bounded detached completion encoding without owning the application queue or handle
registry. See [Bind structured asynchronous returns](bind-structured-async-returns.md) and
[Bind detached asynchronous completions](bind-detached-async-completions.md).

## Dependency and install contract

```text
Luax::Bind (INTERFACE) ──public──> Luax::Host ──public──> Luax::Common
```

- Bind headers may include standard C++ headers and public `<luax/*.hpp>` contracts only.
- `sol2`, Lua/Luau C API headers and symbols, `luax::core::` internals, VM/GC/compiler private headers and private state types
  are rejected by the BIND-101 scanner.
- `Luax::Bind` is present in `LuaxTargets.cmake`, preserves the normal non-system include policy, and is consumed by a
  dedicated installed program that links only `Luax::Bind`.
- `callAs` is a template over public `Isolate`; consumers that execute it link both `Luax::Bind` and `Luax::Runtime`,
  while the Bind target itself retains its Host-only graph.
- Build-tree surface, FunctionTraits, ValueCodec, typed-function, deterministic-overload and handle-class consumers are included in the cross-platform
  product symbol scan, so header-instantiated Bind code cannot reintroduce a Lua-shaped C ABI token.

## Provenance rule

sol2 commit `c1f95a773c6f8f4fde8ca3efe872e7286afe4444` is recorded only as a read-only binding-design reference. No sol2
source was copied and no target, package, submodule, or runtime dependency is present. Future inspiration/adaptation
must follow `upstream/porting-ledger.md`: copied or adapted implementation requires a per-file row, explicit semantic
differences, license handling, and Luax-owned verification in the same change.
