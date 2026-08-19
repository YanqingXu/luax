---
status: current
verified_against: include/luax/Host.hpp; include/luax/bind/Function.hpp; include/luax/bind/FunctionTraits.hpp; include/luax/bind/ValueCodec.hpp; include/luax/bind/ReturnCodec.hpp; src/luax/host_internal.hpp; src/luax/runtime.cpp; tests/contract/luax_bind_function_contract.cpp; tests/contract/compile_fail/bind_member_function_requires_handle.cpp; tests/contract/compile_fail/bind_call_as_borrowed_result.cpp; tests/packaging/consumer/; tools/verify_bind_component_contract.py
last_checked: 2026-08-20
owner: BIND-104
---

# BIND-104: typed HostFunction lowering and protected calls

## Result

`<luax/bind/Function.hpp>` supplies the two synchronous BIND-104 workflows:

```cpp
auto host = luax::bind::function(
    [](PlayerId player, std::int64_t amount) -> luax::Result<std::int64_t> {
        return awardExperience(player, amount);
    });

auto result = luax::bind::callAs<std::int64_t>(
    isolate, functionHandle, playerId, amount);
```

`function` returns the existing move-only `HostFunction`; it does not add a callback ABI, VM stack, registry, or
implicit runtime state. `callAs` delegates to the existing protected `Isolate::call` overloads and always returns
`Result`. A caller using only lowering can continue to link `Luax::Bind`; a caller executing `callAs` links the public
`Luax::Runtime` target as well. `Luax::Bind` itself remains a header-only target with a Host-only link dependency.

For a product-owned canonical registry, the overload
`bind::function(FunctionOptions, callable)` joins immutable `name`, `capability`, and non-zero `baseNativeWork`
policy to the same callable-derived descriptor. The options do not accept argument/result shapes or result mode:
traits and codecs remain their sole source. `Isolate::registerHostFunction` rejects a non-empty canonical name that
does not equal the publication name, and rejects zero base native work, before it creates a function slot or table
entry. The no-options overload keeps its prior empty-name, zero-capability, one-work-unit behavior.

## Callable lowering

The inferred factory accepts ordinary functions, function pointers, uniquely callable objects, and move-only
callables described by `FunctionTraits`. The explicit `function<Signature>(callable)` form supports generic function
objects, and its function-pointer overload gives an overloaded free-function name an exact contextual signature.
The declared return type must be encodable, every declared argument must be decodable, and the stored callable must
be invocable as an lvalue with exactly that signature.

Each invocation performs these steps in order:

1. validate the configured maximum and exact C++ arity;
2. decode arguments left-to-right into call-owned storage using `ValueCodec<T>`;
3. invoke the callable once;
4. encode `T`, tuple, `Result<T>`, `Status`, or `void` through a transactional `ReturnSink`;
5. move the detached values into `HostStep::completed`.

`HostCallContext` now exposes the limits and TaggedScalar validator already attached by
`Isolate::registerHostFunction`. Fresh `DecodeContext` and `EncodeContext` instances borrow that per-invocation
policy. Bind therefore neither captures a stale `RuntimeConfig` nor creates a second tag registry. Full-width strong
IDs and all numeric rejection rules remain those of BIND-103 and the handwritten Host boundary.

Codec and callable failures remain structured. Existing `Result`/`Status` errors pass through with their code, phase,
stop reason, cause, and budget. `bad_alloc` becomes `resource_limit` plus `memory_limit`; standard and non-standard
exceptions become bounded `internal_error` plus `runtime_fault`. No exception is allowed to escape the generated
Host callback.

Direct member-function pointers remain rejected. Attaching an object would otherwise require a raw address or
unbounded shared lifetime; BIND-300 owns generation-, owner-, epoch-, and capability-checked class handles.

## Protected `callAs`

Arguments are encoded into temporary owned values, and each C++ argument codec must produce exactly one Luax value.
The temporary values are immediately passed to `Isolate::call`, which remains authoritative for argument count,
aggregate bytes, owner thread, handles, execution limits, and TaggedScalar registration. An overload accepts the
existing move-only `ExecutionOptions` policy.

Return typing is fixed:

| Template result list | Return type |
|---|---|
| `callAs<>` | `Status` |
| `callAs<R>` | `Result<R>` |
| `callAs<R0, R1, ...>` | `Result<std::tuple<R0, R1, ...>>` |

Result arity must match exactly and values decode left-to-right through the same strict codecs. `std::string_view`,
`ValueView`, and recursively borrowed optional results are rejected at compile time because `CallResult` storage dies
when `callAs` returns. A custom borrowed codec must publish `static constexpr bool borrows_value = true`; owning
results such as `std::string`, `OwnedValue`, and strong IDs are supported.

## Evidence and deferred boundary

The direct contract compares handwritten and generated Host functions for success, arity/type failures, exact
integer and 64-bit TaggedScalar behavior. It also covers generic and overloaded selection, move-only callables,
tuple/Result/Status/void, bounded exception translation, zero/one/multiple-result calls, execution options, Runtime
tag validation, result ownership, canonical descriptor options, mismatched-name non-publication, and zero-work
rejection. Configure-time negative fixtures prevent member pointers and borrowed call
results from compiling. Installed consumers instantiate both lowering and Runtime-backed `callAs` using public Luax
targets only.

`Function.hpp` adds two default `std::vector` Host-boundary sites for temporary call arguments/views. They are recorded
under BIND-200/LUX-406; this slice does not claim invocation byte/work charging. BIND-105 now supplies deterministic
overload ranking on top of this lowering path. Class handles are supplied by BIND-300; `BIND-401/402` extend this same
lowering path with explicit structured asynchronous returns, and `BIND-403` adds bounded detached completion encoding.
See [Bind structured asynchronous returns](bind-structured-async-returns.md) and
[Bind detached asynchronous completions](bind-detached-async-completions.md). The
implementation is Luax-original and includes no sol2 or Lua C API source.
