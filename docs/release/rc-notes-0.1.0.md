---
status: current
verified_against: CMakeLists.txt; include/luax/Version.hpp; include/luax/; .github/workflows/ci.yml; .github/workflows/nightly.yml; .github/workflows/release.yml; tools/verify_release_evidence.py; tools/validate_release_artifacts.py; tools/verify_release_package_consumer.py
last_checked: 2026-08-19
applies_to: 0.1.x core preview candidates
---

# Luax 0.1.0 Core Preview

## Highlights

This preview establishes the C++23-only Luax product boundary. The installed SDK exposes typed
`Runtime`, `Isolate`, value, Host-call, byte-I/O, execution-control, and memory-resource contracts
through `Luax::*` static CMake targets. Exact integers, tagged scalars, strict typed standard
libraries, private verified bytecode, owner-thread enforcement, cancellation, and bounded Isolate
memory are covered by executable contracts.

## Compatibility

The SDK version is 0.1.0. Luax intentionally publishes no Lua C ABI, `lua_State` API, shared C
library, dynamic native-module loader, or `LuaCpp::*` compatibility target. Consumers build as
C++23, use `find_package(Luax CONFIG REQUIRED)`, and link the static component graph with a fixed,
compatible toolchain. Lua 5.1 language behavior is retained through the Luax language-semantics
corpus rather than through C API consumers or differential probes.

## Known limitations

This is a core preview, not the production-ready server runtime. Coroutine/continuation ownership,
capability-gated package and I/O behavior, signed production Bundles, whole-process memory
accounting, typed performance baselines, long runtime soak, YanGameServer integration, hot reload,
Effect/Replay, and game-net end-to-end validation remain roadmap work. The compiler is still linked
into the development Runtime and the C++ source API is not yet a stable cross-toolchain binary ABI.

## Verification

CI and scheduled nightly evidence are bound to one immutable candidate commit by the release
evidence manifest. Component coverage is stored in `component-coverage`; sanitizer fuzz logs and
corpus for the four surviving pure-C++ boundaries are stored in `long-fuzz-evidence`. Packaging
revalidates every installed Luax header, component archive, CMake config, CLI, SBOM, and absence of
deleted C ABI artifacts. Platform package names, SBOM filenames, and actual package SHA-256 values
are generated after packaging and appended to the release body without changing this narrative.
