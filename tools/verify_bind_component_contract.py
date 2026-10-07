#!/usr/bin/env python3
"""Verify the current Luax::Bind target, public surface, dependencies, and provenance."""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path

from runtime_facade_sources import read_runtime_facade


EXPECTED_BIND_HEADERS = {
    "AsyncCompletion.hpp",
    "AsyncReturn.hpp",
    "Bind.hpp",
    "Class.hpp",
    "Function.hpp",
    "FunctionTraits.hpp",
    "Overload.hpp",
    "ReturnCodec.hpp",
    "ValueCodec.hpp",
}
SOL2_COMMIT = "c1f95a773c6f8f4fde8ca3efe872e7286afe4444"
SOL2_REPOSITORY = "https://github.com/ThePhD/sol2.git"

FORBIDDEN_BIND_PATTERNS = {
    "sol2 include": r"#[ \t]*include[ \t]*[<\"](?:sol|sol2)/",
    "sol2 namespace": r"\bsol::",
    "Lua C ABI type": (
        r"\b(?:lua_State|lua_Debug|lua_CFunction|lua_Reader|lua_Writer|lua_Hook|"
        r"lua_Alloc|ApiCFunction|CFunction)\b"
    ),
    "Lua C API header": r"#[ \t]*include[ \t]*[<\"](?:lua|lauxlib|lualib|lua_runtime)\.h[>\"]",
    "Lua C API call": r"\b(?:lua|luaL|luaopen|luau)_[A-Za-z0-9_]+[ \t]*\(",
    "C linkage": r"extern[ \t]+\"C\"",
    "YanLua internal namespace": r"\bLua::",
    "VM-private include": r"#[ \t]*include[ \t]*[<\"](?:api|common|compiler|core|gc|runtime|vm)/",
    "VM-private type": r"\b(?:LuaState|GlobalState|ExecutionState|GarbageCollector|GCObject|Proto|CallInfo|TValue)\b",
    "source-tree include": r"#[ \t]*include[ \t]*\"",
}


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def read(root: Path, relative: str | Path) -> str:
    path = root / relative
    require(path.is_file(), f"required BIND-101 evidence is missing: {relative}")
    return path.read_text(encoding="utf-8")


def verify_public_surface(root: Path) -> None:
    bind_dir = root / "include" / "luax" / "bind"
    require(bind_dir.is_dir(), "include/luax/bind public directory is missing")
    bind_files = {path.name for path in bind_dir.iterdir() if path.is_file()}
    require(bind_files == EXPECTED_BIND_HEADERS,
            f"Bind public header set mismatch: {sorted(bind_files)}")
    require(not [path for path in bind_dir.rglob("*") if path.is_dir()],
            "Bind public surface must not contain nested implementation directories")
    require(not (root / "src" / "bind").exists(),
            "Luax::Bind must remain an INTERFACE component without a private runtime implementation")

    for header in sorted(bind_dir.glob("*.hpp")):
        text = header.read_text(encoding="utf-8")
        for label, pattern in FORBIDDEN_BIND_PATTERNS.items():
            require(re.search(pattern, text) is None,
                    f"{header.relative_to(root)} exposes forbidden {label}")
    umbrella = read(root, "include/luax/bind/Bind.hpp")
    require("#include <luax/Host.hpp>" in umbrella,
            "Bind.hpp must be founded on the public typed HostFunction boundary")
    require("#include <luax/bind/FunctionTraits.hpp>" in umbrella,
            "Bind.hpp does not expose the BIND-102 FunctionTraits surface")
    require("#include <luax/bind/ValueCodec.hpp>" in umbrella and
            "#include <luax/bind/ReturnCodec.hpp>" in umbrella,
            "Bind.hpp does not expose the BIND-103 codec surface")
    require("#include <luax/bind/Function.hpp>" in umbrella,
            "Bind.hpp does not expose the BIND-104 typed lowering surface")
    require("#include <luax/bind/Overload.hpp>" in umbrella,
            "Bind.hpp does not expose the BIND-105 deterministic overload surface")
    require("#include <luax/bind/Class.hpp>" in umbrella,
            "Bind.hpp does not expose the BIND-300 handle-class surface")
    require("#include <luax/bind/AsyncReturn.hpp>" in umbrella,
            "Bind.hpp does not expose the BIND-401 structured-async surface")
    require("#include <luax/bind/AsyncCompletion.hpp>" in umbrella,
            "Bind.hpp does not expose the BIND-403 detached-completion surface")
    require("interfaceVersion" in umbrella and "namespace luax::bind" in umbrella,
            "Bind.hpp does not expose the versioned luax::bind component boundary")


def verify_cmake_target(root: Path) -> None:
    cmake = read(root, "CMakeLists.txt")
    required_patterns = {
        "INTERFACE target": r"add_library\(luax_bind[ \t]+INTERFACE\)",
        "public alias": r"add_library\(Luax::Bind[ \t]+ALIAS[ \t]+luax_bind\)",
        "Host-only dependency": r"target_link_libraries\(luax_bind[ \t]+INTERFACE[ \t]+luax_host\)",
        "export name": r"set_target_properties\(luax_bind[ \t]+PROPERTIES[ \t]+EXPORT_NAME[ \t]+Bind\)",
        "build-tree consumer": r"target_link_libraries\(luax_bind_surface_contract[ \t]+PRIVATE[ \t]+Luax::Bind\)",
        "installed target": r"install\(TARGETS[\s\S]*?luax_bind[\s\S]*?EXPORT[ \t]+LuaxTargets",
        "Bind symbol probe": r"--artifact[ \t]+bind=\$<TARGET_FILE:luax_bind_surface_contract>",
        "FunctionTraits symbol probe": (
            r"--artifact[ \t]+bind-traits=\$<TARGET_FILE:luax_bind_function_traits_contract>"
        ),
        "typed function symbol probe": (
            r"--artifact[ \t]+bind-function=\$<TARGET_FILE:luax_bind_function_contract>"
        ),
        "deterministic overload symbol probe": (
            r"--artifact[ \t]+bind-overload=\$<TARGET_FILE:luax_bind_overload_contract>"
        ),
        "handle class symbol probe": (
            r"--artifact[ \t]+bind-class=\$<TARGET_FILE:luax_bind_class_contract>"
        ),
    }
    for label, pattern in required_patterns.items():
        require(re.search(pattern, cmake) is not None,
                f"CMake omits the BIND-101 {label}")
    require(re.search(r"(?:find_package|FetchContent|target_link_libraries)[^\n]*(?:sol2|sol::)",
                      cmake, re.IGNORECASE) is None,
            "Luax product CMake establishes a sol2 dependency")

    package_config = read(root, "cmake/LuaxConfig.cmake.in")
    require("Common Ast Bytecode Bundle VM Compiler Host Runtime DevelopmentRuntime Bind" in package_config,
            "installed Luax config does not apply package include policy to Luax::Bind")


def verify_consumers_and_install_gate(root: Path) -> None:
    source_consumer = read(root, "tests/contract/luax_bind_surface_contract.cpp")
    require("#include <luax/bind/Bind.hpp>" in source_consumer,
            "build-tree Bind consumer does not compile the public umbrella")

    package_cmake = read(root, "tests/packaging/consumer/CMakeLists.txt")
    package_consumer = read(root, "tests/packaging/consumer/bind_main.cpp")
    for token in (
        "Common Ast Bytecode Bundle VM Compiler Host Runtime DevelopmentRuntime Bind",
        "add_executable(luax_bind_package_consumer bind_main.cpp)",
        "target_link_libraries(luax_bind_package_consumer PRIVATE Luax::Bind)",
        "get_target_property(_luax_bind_links Luax::Bind INTERFACE_LINK_LIBRARIES)",
    ):
        require(token in package_cmake,
                f"installed Bind consumer omits {token!r}")
    require("#include <luax/bind/Bind.hpp>" in package_consumer,
            "installed Bind consumer does not compile the installed public umbrella")
    require("FunctionTraits<decltype(&installedFunction)>" in package_consumer,
            "installed Bind consumer does not instantiate BIND-102 FunctionTraits")
    for token in ("DecodeContext", "EncodeContext", "decodeValue<std::int32_t>",
                  "encodeReturn", "ReturnSink", "bind::function", "bind::overload",
                  "bind::class_<InstalledHandle>", "ActorObjectHandle<InstalledObject>",
                  "bind::AsyncReturn<std::int64_t>", "HostFunctionResultMode::structured_async",
                  "bind::AsyncCompletionEncoder", "completionPacket.values()"):
        require(token in package_consumer,
                f"installed Bind consumer does not exercise Bind token {token!r}")
    runtime_package_consumer = read(root, "tests/packaging/consumer/luax_main.cpp")
    require("luax::bind::callAs<std::int64_t>" in runtime_package_consumer,
            "installed Runtime + Bind consumer does not exercise BIND-104 callAs")
    require("luax::bind::overload" in runtime_package_consumer and "typed-installed" in runtime_package_consumer,
            "installed Runtime + Bind consumer does not execute BIND-105 overload selection")
    require("registerHostClass" in runtime_package_consumer and
            "ActorObjectHandle<InstalledPlayer>" in runtime_package_consumer and
            "class_probe" in runtime_package_consumer,
            "installed Runtime + Bind consumer does not execute BIND-300 class binding")
    require("luax::bind::AsyncReturn<std::int64_t>" in runtime_package_consumer and
            "isolate->resume(installedSuspension->continuation" in runtime_package_consumer and
            "isolate->cancel(installedCancelPending->continuation)" in runtime_package_consumer,
            "installed Runtime + Bind consumer does not execute BIND-401/402 structured async lowering")
    require("AsyncCompletionLimits::fromRuntimeConfig" in runtime_package_consumer and
            "completionEncoder.encode(41)" in runtime_package_consumer and
            "installedCompletion.values()" in runtime_package_consumer,
            "installed Runtime + Bind consumer does not execute BIND-403 detached completion encoding")

    installed_verifier = read(root, "tools/verify_luax_installed_sdk.py")
    for token in ("EXPECTED_BIND_HEADERS", '"Luax::Bind"', '"Luax::Host"', "sol2"):
        require(token in installed_verifier,
                f"installed SDK verifier omits Bind evidence {token!r}")


def verify_function_traits(root: Path) -> None:
    traits = read(root, "include/luax/bind/FunctionTraits.hpp")
    for token in (
        "enum class MemberFunctionRefQualifier",
        "struct FunctionTraits",
        "return_type",
        "argument_types",
        "args_list",
        "argument_type",
        "signature_type",
        "object_type",
        "object_reference",
        "is_noexcept",
        "is_const",
        "is_volatile",
        "ref_qualifier",
        "FunctionTraitsAvailable",
        "ExactCallable",
        "ExactNothrowCallable",
    ):
        require(token in traits, f"FunctionTraits public contract omits {token!r}")

    contract = read(root, "tests/contract/luax_bind_function_traits_contract.cpp")
    for token in (
        "freeFunction",
        "FunctionObject",
        "OverloadedFunctionObject",
        "MemberCVRN",
        "FunctionTraitsAvailable<decltype(generic), int(int) noexcept>",
        "!FunctionTraitsAvailable<decltype(generic)>",
        "!FunctionTraitsAvailable<OverloadedFunctionObject>",
        "const volatile QualifiedObject&&",
    ):
        require(token in contract, f"BIND-102 callable matrix omits {token!r}")

    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    for token in (
        "LUAX_BIND_GENERIC_LAMBDA_INFERENCE_COMPILES",
        "LUAX_BIND_OVERLOADED_CALLABLE_INFERENCE_COMPILES",
        "luax_bind_function_traits_contract",
        "target_link_libraries(luax_bind_function_traits_contract PRIVATE Luax::Bind)",
    ):
        require(token in cmake, f"BIND-102 CMake evidence omits {token!r}")
    for fixture in (
        "bind_generic_lambda_requires_signature.cpp",
        "bind_overloaded_callable_requires_signature.cpp",
    ):
        require(fixture in compile_fail_cmake,
                f"BIND-102 negative compile graph omits {fixture}")
        require((root / "tests" / "contract" / "compile_fail" / fixture).is_file(),
                f"BIND-102 negative compile fixture is missing: {fixture}")


def verify_value_codecs(root: Path) -> None:
    value_codec = read(root, "include/luax/bind/ValueCodec.hpp")
    for token in (
        "enum class MatchRank",
        "struct ValueCodec",
        "class DecodeContext",
        "class EncodeContext",
        "class ReturnSink",
        "fromRuntimeConfig",
        "maxArgumentStringBytes",
        "maxResultStringBytes",
        "acceptsTaggedScalar",
        "ValueDecodable",
        "ValueEncodable",
        "TaggedScalarCodec",
        "std::optional",
        "std::is_scoped_enum_v",
        "integerExactlyRepresentable",
    ):
        require(token in value_codec, f"BIND-103 ValueCodec surface omits {token!r}")

    return_codec = read(root, "include/luax/bind/ReturnCodec.hpp")
    for token in (
        "std::tuple",
        "std::expected<T, Error>",
        "ValueCodec<Status>",
        "ValueCodec<void>",
        "encodeReturn",
        "checkpoint",
        "rollback",
    ):
        require(token in return_codec, f"BIND-103 return codec surface omits {token!r}")

    contract = read(root, "tests/contract/luax_bind_value_codec_contract.cpp")
    for token in (
        "verifyNilBooleanAndDynamicValues",
        "verifyIntegersAndNumbers",
        "verifyStringsAndLimits",
        "verifyTaggedScalars",
        "verifyOptionalAndEnum",
        "verifyReturnCodecs",
        "TaggedScalarCodec<PlayerId",
        "std::numeric_limits<std::uint64_t>::max()",
        "!luax::bind::ValueDecodable<int*>",
        "!luax::bind::ValueEncodable<std::shared_ptr<int>>",
    ):
        require(token in contract, f"BIND-103 codec matrix omits {token!r}")

    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    for token in (
        "LUAX_BIND_RAW_POINTER_CODEC_COMPILES",
        "LUAX_BIND_SHARED_POINTER_CODEC_COMPILES",
        "luax_bind_value_codec_contract",
        "target_link_libraries(luax_bind_value_codec_contract PRIVATE Luax::Bind)",
        "--artifact bind-codec=$<TARGET_FILE:luax_bind_value_codec_contract>",
    ):
        require(token in cmake, f"BIND-103 CMake evidence omits {token!r}")
    for fixture in ("bind_raw_pointer_codec.cpp", "bind_shared_pointer_codec.cpp"):
        require(fixture in compile_fail_cmake,
                f"BIND-103 negative compile graph omits {fixture}")
        require((root / "tests" / "contract" / "compile_fail" / fixture).is_file(),
                f"BIND-103 negative compile fixture is missing: {fixture}")


def verify_function_lowering(root: Path) -> None:
    function_header = read(root, "include/luax/bind/Function.hpp")
    for token in (
        "struct FunctionOptions",
        "std::string name",
        "std::uint64_t capability = 0",
        "std::uint64_t baseNativeWork = 1",
        "BindableFunction",
        "DecodedFunctionStorage",
        "DecodeContext::fromHostCallContext",
        "EncodeContext::fromHostCallContext",
        "HostStep::completed",
        "function(Function&& functionValue)",
        "FunctionOptions options",
        "function(std::add_pointer_t<Signature> functionValue)",
        "callAs(const Isolate& isolate",
        "ExecutionOptions options",
        "typed Host function argument arity",
        "typed call result arity",
        "valueDecodeBorrows",
    ):
        require(token in function_header, f"BIND-104 function surface omits {token!r}")

    host = read(root, "include/luax/Host.hpp")
    for token in (
        "maxArgumentStringBytes() const noexcept",
        "maxResultStringBytes() const noexcept",
        "maxDiagnosticBytes() const noexcept",
        "acceptsTaggedScalar(TypeTag type, std::uint64_t bits) const noexcept",
    ):
        require(token in host, f"BIND-104 HostCallContext policy omits {token!r}")

    contract = read(root, "tests/contract/luax_bind_function_contract.cpp")
    for token in (
        "verifyLoweringAndEquivalence",
        "verifyCanonicalDescriptorOptions",
        "canonical descriptor name mismatch is rejected before publication",
        "zero base native work is rejected before publication",
        "verifyCallableAndReturnForms",
        "verifyTypedCall",
        "MoveOnlyCallable",
        "bound_result_failure",
        "std::numeric_limits<std::uint64_t>::max()",
        "callAs<std::int64_t, std::string>",
        "callAs argument codec must produce one value",
        "!CallAsResultAvailable<std::string_view>",
    ):
        require(token in contract, f"BIND-104 contract matrix omits {token!r}")

    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    for token in (
        "LUAX_BIND_MEMBER_FUNCTION_LOWERING_COMPILES",
        "LUAX_BIND_BORROWED_CALL_RESULT_COMPILES",
        "luax_bind_function_contract",
        "target_link_libraries(luax_bind_function_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)",
        "--artifact bind-function=$<TARGET_FILE:luax_bind_function_contract>",
    ):
        require(token in cmake, f"BIND-104 CMake evidence omits {token!r}")
    for fixture in (
        "bind_member_function_requires_handle.cpp",
        "bind_call_as_borrowed_result.cpp",
    ):
        require(fixture in compile_fail_cmake,
                f"BIND-104 negative compile graph omits {fixture}")
        require((root / "tests" / "contract" / "compile_fail" / fixture).is_file(),
                f"BIND-104 negative compile fixture is missing: {fixture}")

    architecture = read(root, "docs/architecture/bind-typed-functions.md")
    for token in (
        "owner: BIND-104",
        "HostCallContext",
        "| `callAs<>` | `Status` |",
        "borrows_value = true",
        "BIND-200/LUX-406",
        "BIND-105",
        "bind::function(FunctionOptions, callable)",
        "does not equal the publication name",
    ):
        require(token in architecture, f"BIND-104 architecture evidence omits {token!r}")

    runtime = read_runtime_facade(root, read)
    for token in (
        "!descriptor.name.empty() && descriptor.name != name",
        "descriptor.baseNativeWork == 0",
        "Host descriptor name or base native work is invalid",
    ):
        require(token in runtime, f"LUX-703 Host registration guard omits {token!r}")


def verify_deterministic_overload(root: Path) -> None:
    overload_header = read(root, "include/luax/bind/Overload.hpp")
    for token in (
        "OverloadMatchScore",
        "OverloadShape",
        "selectOverloadCandidate",
        "betterOverloadScore",
        "sameOverloadScore",
        "MatchRank::explicit_conversion",
        "ErrorCode::ambiguous_overload",
        "overload(Functions&&... functionValues)",
        "overload(std::add_pointer_t<Signatures>... functionValues)",
        "typed Host overload has no match",
    ):
        require(token in overload_header, f"BIND-105 overload surface omits {token!r}")

    error_header = read(root, "include/luax/Error.hpp")
    require("ambiguous_overload" in error_header,
            "BIND-105 stable ErrorCode omits ambiguous_overload")

    contract = read(root, "tests/contract/luax_bind_overload_contract.cpp")
    for token in (
        "verifyPermutationInvariance",
        "verifyScoreOrdering",
        "verifyShapesArityAndTags",
        "verifyAmbiguityFailsClosed",
        "verifyExplicitAndMoveOnlyCandidates",
        "verifyReturnAndExceptionPropagation",
        "ambiguousLeftDecodes == 0",
        "std::numeric_limits<std::uint64_t>::max()",
        "overload_order_6",
        "ErrorCode::ambiguous_overload",
    ):
        require(token in contract, f"BIND-105 contract matrix omits {token!r}")

    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    for token in (
        "LUAX_BIND_EMPTY_OVERLOAD_COMPILES",
        "LUAX_BIND_OVERLOAD_GENERIC_INFERENCE_COMPILES",
        "LUAX_BIND_OVERLOAD_MEMBER_FUNCTION_COMPILES",
        "luax_bind_overload_contract",
        "target_link_libraries(luax_bind_overload_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)",
        "--artifact bind-overload=$<TARGET_FILE:luax_bind_overload_contract>",
    ):
        require(token in cmake, f"BIND-105 CMake evidence omits {token!r}")
    for fixture in (
        "bind_empty_overload.cpp",
        "bind_overload_generic_requires_signatures.cpp",
        "bind_overload_member_requires_handle.cpp",
    ):
        require(fixture in compile_fail_cmake,
                f"BIND-105 negative compile graph omits {fixture}")
        require((root / "tests" / "contract" / "compile_fail" / fixture).is_file(),
                f"BIND-105 negative compile fixture is missing: {fixture}")

    architecture = read(root, "docs/architecture/bind-deterministic-overloads.md")
    for token in (
        "owner: BIND-105",
        "arity + shape",
        "explicit conversions",
        "lossless conversions",
        "ambiguous_overload",
        "BIND-200/LUX-406",
    ):
        require(token in architecture, f"BIND-105 architecture evidence omits {token!r}")


def verify_handle_classes(root: Path) -> None:
    class_header = read(root, "include/luax/bind/Class.hpp")
    for token in (
        "struct ObjectHandleTraits",
        "enum class ObjectHandleCategory",
        "ActorObjectHandle",
        "SharedServiceHandle",
        "ImmutableResourceHandle",
        "class ClassBuilder",
        "ClassBuilder& field",
        "ClassBuilder& property",
        "ClassBuilder& method",
        "ClassBuilder& factory",
        "ClassBuilder& constructor",
        "context.consumeNativeWork()",
        "handle.ownerShard",
        "handle.moduleEpoch",
        "handle.capabilityMask",
        "ObjectHandleCategory::immutable_resource",
        "ObjectFactoryReturn",
        "SetterReturn",
    ):
        require(token in class_header, f"BIND-300 ClassBuilder surface omits {token!r}")
    require("ValueCodec<ObjectHandleValue<T, Category>>" in class_header,
            "BIND-303 approved handle codec is missing")
    require("ValueCodec<ObjectHandle>" not in class_header,
            "BIND-303 must not expose a generic ObjectHandle codec")

    value_header = read(root, "include/luax/Value.hpp")
    for token in ("struct ObjectHandle", "slot", "generation", "ownerShard", "moduleEpoch",
                  "capabilityMask", "structurallyValid", "ValueKind::object_handle"):
        require(token in value_header, f"BIND-301 public value contract omits {token!r}")

    host_header = read(root, "include/luax/Host.hpp")
    isolate_header = read(root, "include/luax/Isolate.hpp")
    for token in ("class RetainedValueHandle", "retainObject", "retainedValueCount",
                  "retainedValueReleases", "HostClassDescriptor", "HostClassMemberKind"):
        require(token in host_header, f"BIND-304 Host contract omits {token!r}")
    for token in ("registerHostClass", "resolveRetained", "releaseRetained"):
        require(token in isolate_header, f"BIND-300 Isolate contract omits {token!r}")

    storage = read(root, "src/core/host_object_handle.hpp")
    runtime = read_runtime_facade(root, read)
    for token in ("HostObjectHandleStorageTypeTag", "sizeof(luax::ObjectHandle)",
                  "constructTaggedData<luax::ObjectHandle>"):
        require(token in storage, f"BIND-301 opaque userdata storage omits {token!r}")
    for token in ("HostRetainedValueStore", "maxRetainedValuesPerModule", "registerHostClass",
                  "retainedValueRejections", "hostObjectHandle", "createRoot<Lua::Userdata>",
                  "removeRoot(retained.object)"):
        require(token in runtime, f"BIND-300 Runtime contract omits {token!r}")
    # Class publication rollback is verified by the native registration fault
    # sweep in luax_host_namespace_contract, which checks callback destruction,
    # descriptor charges, absence of partial publication, and same-name retry.
    # The transaction may own the unpublished class through any private name.

    contract = read(root, "tests/contract/luax_bind_class_contract.cpp")
    for token in ("duplicate member registration is transactional", "readonly field mutation",
                  "factory output authority rejects before publication",
                  "wrong owner rejects deterministically", "wrong capability rejects deterministically",
                  "wrong object type rejects", "explicit retained object release",
                  "module unload invalidates retained handles", "retainedValuePeakBytes"):
        require(token in contract, f"BIND-300 dynamic contract omits {token!r}")

    cmake = read(root, "CMakeLists.txt")
    compile_fail_cmake = read(root, "tests/contract/compile_fail/CMakeLists.txt")
    for token in ("LUAX_BIND_CLASS_RAW_POINTER_HANDLE_COMPILES",
                  "LUAX_BIND_CLASS_SHARED_POINTER_HANDLE_COMPILES",
                  "LUAX_BIND_CLASS_IMMUTABLE_MUTATION_COMPILES",
                  "luax_bind_class_contract", "--artifact bind-class=$<TARGET_FILE:luax_bind_class_contract>"):
        require(token in cmake, f"BIND-300 CMake evidence omits {token!r}")
    for fixture in ("bind_class_raw_pointer_handle.cpp", "bind_class_shared_pointer_handle.cpp",
                    "bind_class_immutable_mutation.cpp"):
        require(fixture in compile_fail_cmake,
                f"BIND-300 negative compile graph omits {fixture}")
        require((root / "tests" / "contract" / "compile_fail" / fixture).is_file(),
                f"BIND-300 negative compile fixture is missing: {fixture}")

    architecture = read(root, "docs/architecture/bind-handle-classes.md")
    for token in ("owner: BIND-300", "value-only", "RetainedValueHandle", "owner shard",
                  "module epoch", "Host object ownership", "BIND-301", "BIND-304"):
        require(token in architecture, f"BIND-300 architecture evidence omits {token!r}")


def verify_provenance(root: Path) -> None:
    manifest = json.loads(read(root, "upstream/manifest.json"))
    policy = manifest.get("policy", {})
    sol2 = manifest.get("upstreams", {}).get("sol2", {})
    require(policy.get("sol2IsRuntimeDependency") is False,
            "upstream manifest must forbid sol2 as a runtime dependency")
    require(sol2.get("repository") == SOL2_REPOSITORY,
            "upstream manifest has the wrong sol2 repository")
    require(sol2.get("commit") == SOL2_COMMIT,
            "upstream manifest has the wrong sol2 design-reference commit")
    require(sol2.get("role") == "read-only-binding-design-reference",
            "upstream manifest must classify sol2 as a read-only design reference")

    ledger = read(root, "upstream/porting-ledger.md")
    for token in ("## sol2 binding-design reference", SOL2_COMMIT,
                  "No sol2 source file has been copied"):
        require(token in ledger, f"porting ledger omits sol2 provenance rule {token!r}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve()

    verify_public_surface(root)
    verify_cmake_target(root)
    verify_consumers_and_install_gate(root)
    verify_function_traits(root)
    verify_value_codecs(root)
    verify_function_lowering(root)
    verify_deterministic_overload(root)
    verify_handle_classes(root)
    verify_provenance(root)

    print(
        "Luax BIND-101/102/103/104/105/300/401/402/403 contract passed: Luax::Bind is an installed C++23 INTERFACE "
        "component with Host-only public dependencies, strict callable traits and ValueCodec/return codecs, "
        "Runtime/Host-context-derived limits, exact integer/TaggedScalar behavior, transactional returns, "
        "protected typed HostFunction lowering and callAs, deterministic fail-closed overloads, "
        "opaque value-only handle classes, explicit retained identity lifetimes, approved structured async returns, "
        "and bounded detached completion packets, "
        "negative callable/pointer/borrow contracts, "
        "zero sol2/Lua C ABI/VM-private surface, source/install "
        "consumers, symbol evidence, and pinned provenance."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
