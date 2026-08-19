---
status: current
verified_against: include/luax/bind/FunctionTraits.hpp; include/luax/bind/Bind.hpp; tests/contract/luax_bind_function_traits_contract.cpp; tests/contract/compile_fail/bind_generic_lambda_requires_signature.cpp; tests/contract/compile_fail/bind_overloaded_callable_requires_signature.cpp; tests/packaging/consumer/bind_main.cpp; tools/verify_bind_component_contract.py
last_checked: 2026-08-19
owner: BIND-102
---

# BIND-102: callable traits and explicit signatures

## Result

`luax::bind::FunctionTraits` now describes ordinary function types, function pointers/references, uniquely callable
lambdas and function objects, and member function pointers. It is a public compile-time contract in
`<luax/bind/FunctionTraits.hpp>` and is also included by `<luax/bind/Bind.hpp>`.

Every supported trait exposes:

- `return_type`, `argument_types`/`args_list`, `argument_type<I>`, `arity`, and `signature_type`;
- `is_noexcept`, `is_const`, `is_volatile`, `ref_qualifier`, `is_member_function`, and `is_function_object`;
- for callable objects and member functions, `class_type`, cv-qualified `object_type`, and the canonical
  `object_reference` implied by the ref qualifier.

Member function coverage is the full cross-product of no/`const`/`volatile`/`const volatile`, no/`&`/`&&` ref
qualification, and throwing/`noexcept`. The public contract test instantiates all 24 combinations and directly checks
representative object/argument/signature types.

## Inference and explicit form

The inferred form is:

```cpp
using Traits = luax::bind::FunctionTraits<decltype(callable)>;
```

It is available only when the signature is structurally unique. Generic lambdas and types with overloaded
`operator()` deliberately leave the primary trait incomplete. They must state the intended signature:

```cpp
using Traits = luax::bind::FunctionTraits<
    decltype(genericLambda),
    Result(ArgumentA, ArgumentB) noexcept>;
```

An explicit signature is accepted only when invocation with the exact argument types is valid and its actual result
type is exactly the declared result. It does not accept merely convertible result types. A declared `noexcept`
signature additionally requires nothrow invocation. `FunctionTraitsAvailable<Callable, Signature>` provides a
SFINAE-safe probe; two configure-time compile-fail fixtures prove that direct inference of generic and overloaded
callables remains unavailable.

An overloaded free-function name still needs C++ contextual selection (for example an explicit function-pointer
signature). BIND-104 supplies that context in `function<Signature>(...)`, and BIND-105 supplies a parallel exact
signature list for `overload<Signatures...>(...)`; BIND-102 itself does not introduce an invocation or registration API.

## Boundary

This slice performs no argument decoding, return encoding, allocation, invocation, exception translation, overload
ranking, or `HostFunction` construction. Those responsibilities are supplied by BIND-103 through BIND-105. The
implementation is Luax-original and includes no sol2 header, source, namespace, target, or runtime dependency.
