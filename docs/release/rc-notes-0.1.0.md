---
status: current
verified_against: CMakeLists.txt; include/luax/Version.hpp; include/luax/; .github/workflows/ci.yml; .github/workflows/nightly.yml; .github/workflows/release.yml; .github/workflows/rc-observation.yml; tools/verify_release_evidence.py; tools/verify_yangame_integration_evidence.py; tools/verify_yangame_performance_evidence.py; tools/verify_yangame_endurance_evidence.py; tools/verify_rc_observation_evidence.py; tools/validate_release_artifacts.py; tools/verify_release_package_consumer.py
last_checked: 2026-08-23
applies_to: 0.1.x core preview candidates
---

# Luax 0.1.0 — v0.1.0-rc.1 Integration RC / Core Preview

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

This is a core preview and integration release candidate, not the production-ready server runtime.
The verified YanGameServer `c58d176` candidate exercises signed Bundle load, owner-confined Await/resume,
generation reload, Effect/Replay and real game-net TCP; its exact-SHA artifact is green, but the
final Luax RC pin, full fault/TLS/multiprocess matrices and 24/72-hour endurance gates remain open.
The compiler is still linked into the development Runtime and the
C++ source API is not yet a stable cross-toolchain binary ABI.

## Verification

CI, manual endurance, and scheduled endurance evidence are bound to one immutable candidate commit
by the release evidence manifest. Component coverage is stored in `component-coverage`; sanitizer
fuzz logs and corpus for all six pure-C++ boundaries are stored in `long-fuzz-evidence`; the
exact-SHA 24-hour Runtime/Isolate lifecycle result is stored in `runtime-soak-evidence`. Packaging
revalidates every installed Luax header, component archive, CMake config, CLI, SBOM, and absence of
deleted C ABI artifacts. Publication additionally re-downloads the configured remote-main
YanGameServer artifact, requires its same-SHA required-equivalent aggregate, and independently
verifies its exact Luax/YanGame SHA, JUnit matrix,
compiler-free service scan and nested tar file digests. Release-eligible evidence additionally
requires a protected-environment authorization bound to the exact public key, signed Bundle and
capability bytes in that tar; the repository's deterministic Integration fixture fingerprints are
explicitly rejected. The normalized
`yangame-integration-evidence.json` is paired with independently recomputed same-runner
`yangame-performance-evidence.json`; the latter retains five alternating base/head pairs and
enforces 10% language-throughput, 15% Host-p99 and 10% TCP-to-script-to-reply-p99 limits plus a
finite heap hard limit. Those manifests, platform package names, SBOM filenames, and actual
package SHA-256 values are generated after verification and appended to the release without
changing this narrative.
The separate `yangame-endurance-evidence.json` binds the YanGameServer, Luax, and game-net-core
SHAs to a remote-main 72-hour real TCP/Profile run, ten-minute resource checkpoints, zero-state
shutdown, and passing pre/post generation, Effect/Replay, TCP, and multi-process matrices. No
short local smoke can produce that release asset.
The verified compiler-free service bytes are published separately as
`yangame-game-service.tar.gz`; its size and digest are bound to
`yangame-integration-evidence.json`, the global checksum index, and the post-publication byte-for-byte
re-download check.
The v3 core `release-evidence.json` is the canonical index for the same three source SHAs, three
YanGameServer workflow run IDs, and all four cross-repository file descriptors; publication fails
if that index, the actual assets, and `SHA256SUMS` differ.

After publication, a separate protected workflow can close the minimum three-day observation gate.
It re-downloads the immutable Release, requires a new 72-hour YanGameServer run, a new relative
performance run and at least three candidate nightlies with bounded gaps, and normalizes a
two-person attestation for zero P0/P1 defects and a completed rollback drill. That observation
artifact is evidence for later v1.0 SLO review; it neither mutates the RC tag nor authorizes v1.0.
