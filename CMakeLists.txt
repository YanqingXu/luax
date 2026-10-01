cmake_minimum_required(VERSION 3.20)

if(POLICY CMP0184)
    cmake_policy(SET CMP0184 NEW)
endif()

# Luax is a C++23 product. The transitional YanLua C ABI was removed by
# LUX-305; the repository build graph therefore has no C language target.
project(luax VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(LUA_CPP_BUILD_TOOLS "Build the Luax CLI and public embedding example" ON)
option(LUA_CPP_BUILD_TESTS "Build Luax product and package contracts" ON)
option(LUA_CPP_BUILD_FUZZERS "Build libFuzzer security-boundary targets" OFF)
option(LUA_CPP_ENABLE_COVERAGE "Enable Clang source-based coverage instrumentation" OFF)
set(LUA_CPP_SANITIZER "" CACHE STRING "Enable a runtime sanitizer: address, undefined, or thread")
set_property(CACHE LUA_CPP_SANITIZER PROPERTY STRINGS "" address undefined thread)
set(
    LUA_CPP_RELEASE_RID
    ""
    CACHE STRING
    "Enable strict 0.1.x release baseline validation for a canonical package RID"
)
set_property(
    CACHE LUA_CPP_RELEASE_RID
    PROPERTY STRINGS "" windows-x64 linux-x64 macos-arm64
)
set(
    LUA_CPP_RELEASE_RUNNER
    ""
    CACHE STRING
    "Pinned GitHub runner label used to build a canonical release package"
)
set(
    LUA_TEST_BUILD_GIT_SHA
    ""
    CACHE STRING
    "Exact 40-hex Git SHA embedded in lua_test; leave empty to resolve the current source Git HEAD"
)
set(
    LUAX_PACKAGE_SOURCE_REVISION
    ""
    CACHE STRING
    "Exact 40-hex Git SHA exported by LuaxConfig; leave empty to resolve the current source Git HEAD"
)
set(
    LUAX_PACKAGE_RELEASE_TAG
    ""
    CACHE STRING
    "Annotated immutable release tag exported by LuaxConfig; empty denotes a development package"
)
if(WIN32)
    set(_LUA_CPP_REQUIRE_POWERSHELL_CONTRACTS_DEFAULT ON)
else()
    set(_LUA_CPP_REQUIRE_POWERSHELL_CONTRACTS_DEFAULT OFF)
endif()
option(
    LUA_CPP_REQUIRE_POWERSHELL_CONTRACTS
    "Fail test configuration when PowerShell-only contracts cannot be registered"
    ${_LUA_CPP_REQUIRE_POWERSHELL_CONTRACTS_DEFAULT}
)
unset(_LUA_CPP_REQUIRE_POWERSHELL_CONTRACTS_DEFAULT)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/LuaCppPlatformBaseline.cmake")
lua_cpp_apply_platform_baseline(
    POLICY "${CMAKE_CURRENT_SOURCE_DIR}/docs/release/platform-baseline.json"
    EVIDENCE "${CMAKE_CURRENT_BINARY_DIR}/lua-cpp-platform-evidence.json"
    RELEASE_RID "${LUA_CPP_RELEASE_RID}"
    RELEASE_RUNNER "${LUA_CPP_RELEASE_RUNNER}"
)

find_package(Git QUIET)
find_package(Threads REQUIRED)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ResolveTestBuildGitSha.cmake")
lua_resolve_test_build_git_sha(
    LUAX_PACKAGE_SOURCE_REVISION_RESOLVED
    OVERRIDE "${LUAX_PACKAGE_SOURCE_REVISION}"
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    GIT_EXECUTABLE "${GIT_EXECUTABLE}"
)
if(NOT "${LUAX_PACKAGE_RELEASE_TAG}" STREQUAL "")
    if(NOT LUAX_PACKAGE_RELEASE_TAG MATCHES
       "^v${PROJECT_VERSION}(-rc\\.[0-9]+)?$")
        message(FATAL_ERROR
            "LUAX_PACKAGE_RELEASE_TAG must match v${PROJECT_VERSION} or "
            "v${PROJECT_VERSION}-rc.N"
        )
    endif()
    if("${GIT_EXECUTABLE}" STREQUAL "" OR GIT_EXECUTABLE MATCHES "-NOTFOUND$")
        message(FATAL_ERROR
            "An exported Luax release tag requires Git identity verification"
        )
    endif()
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}"
            cat-file -t "refs/tags/${LUAX_PACKAGE_RELEASE_TAG}"
        RESULT_VARIABLE _luax_package_tag_type_result
        OUTPUT_VARIABLE _luax_package_tag_type
        ERROR_VARIABLE _luax_package_tag_type_error
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_STRIP_TRAILING_WHITESPACE
    )
    if(NOT _luax_package_tag_type_result EQUAL 0 OR
       NOT _luax_package_tag_type STREQUAL "tag")
        message(FATAL_ERROR
            "LUAX_PACKAGE_RELEASE_TAG must name an annotated tag: "
            "${LUAX_PACKAGE_RELEASE_TAG} (${_luax_package_tag_type_error})"
        )
    endif()
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${CMAKE_CURRENT_SOURCE_DIR}"
            rev-parse --verify "refs/tags/${LUAX_PACKAGE_RELEASE_TAG}^{}"
        RESULT_VARIABLE _luax_package_tag_sha_result
        OUTPUT_VARIABLE _luax_package_tag_sha
        ERROR_VARIABLE _luax_package_tag_sha_error
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_STRIP_TRAILING_WHITESPACE
    )
    string(TOLOWER "${_luax_package_tag_sha}" _luax_package_tag_sha)
    if(NOT _luax_package_tag_sha_result EQUAL 0 OR
       NOT _luax_package_tag_sha STREQUAL LUAX_PACKAGE_SOURCE_REVISION_RESOLVED)
        message(FATAL_ERROR
            "LUAX_PACKAGE_RELEASE_TAG does not resolve to "
            "LUAX_PACKAGE_SOURCE_REVISION_RESOLVED: ${_luax_package_tag_sha_error}"
        )
    endif()
endif()
unset(_luax_package_tag_sha)
unset(_luax_package_tag_sha_error)
unset(_luax_package_tag_sha_result)
unset(_luax_package_tag_type)
unset(_luax_package_tag_type_error)
unset(_luax_package_tag_type_result)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteBuildProvenance.cmake")
set(
    LUA_CPP_BUILD_PROVENANCE_FILE
    "${CMAKE_CURRENT_BINARY_DIR}/lua-cpp-build-provenance.json"
)
lua_cpp_write_build_provenance(
    OUTPUT "${LUA_CPP_BUILD_PROVENANCE_FILE}"
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
    BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}"
    GIT_EXECUTABLE "${GIT_EXECUTABLE}"
)

# Tests and benchmark evidence must identify the exact source commit. Keep the
# existing cache override name until the YanLua test scaffolding is retired.
set(LUA_TEST_BUILD_GIT_SHA_IS_OVERRIDE OFF)
if(NOT "${LUA_TEST_BUILD_GIT_SHA}" STREQUAL "")
    set(LUA_TEST_BUILD_GIT_SHA_IS_OVERRIDE ON)
endif()
if(LUA_CPP_BUILD_TESTS)
    lua_resolve_test_build_git_sha(
        LUA_TEST_BUILD_GIT_SHA_RESOLVED
        OVERRIDE "${LUA_TEST_BUILD_GIT_SHA}"
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}"
        GIT_EXECUTABLE "${GIT_EXECUTABLE}"
    )
endif()

if(LUA_CPP_SANITIZER)
    if(MSVC)
        message(FATAL_ERROR "LUA_CPP_SANITIZER is supported only by GCC and Clang builds")
    elseif(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "Unsupported compiler for LUA_CPP_SANITIZER: ${CMAKE_CXX_COMPILER_ID}")
    elseif(NOT LUA_CPP_SANITIZER MATCHES "^(address|undefined|thread)$")
        message(FATAL_ERROR "LUA_CPP_SANITIZER must be 'address', 'undefined', or 'thread'")
    endif()

    add_compile_options(-fsanitize=${LUA_CPP_SANITIZER} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${LUA_CPP_SANITIZER} -fno-omit-frame-pointer)
endif()

if(LUA_CPP_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "LUA_CPP_BUILD_FUZZERS requires Clang or AppleClang")
    endif()
    if(LUA_CPP_SANITIZER STREQUAL "thread")
        message(FATAL_ERROR "libFuzzer's address/undefined instrumentation is incompatible with TSan")
    endif()
    # These directory options must be declared before the product targets so
    # libFuzzer observes coverage inside the complete parser/VM/runtime stack.
    add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
endif()

if(LUA_CPP_ENABLE_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "LUA_CPP_ENABLE_COVERAGE requires Clang or AppleClang")
    endif()
    add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
    add_link_options(-fprofile-instr-generate -fcoverage-mapping)
endif()

function(lua_configure_target_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /permissive- /utf-8 /FS)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
    endif()
endfunction()

set(LUAX_COMMON_SOURCES
    src/common/sha256.cpp
    src/io/dynamic_buffer.cpp
    src/io/file_loader.cpp
    src/io/input_stream.cpp
)

set(LUAX_AST_SOURCES
    src/compiler/ast.cpp
)

set(LUAX_BYTECODE_SOURCES
    src/bytecode/opcode.cpp
)

set(LUAX_BUNDLE_SOURCES
    src/bundle/artifact.cpp
    src/bundle/ed25519.cpp
    src/bundle/manifest.cpp
    src/third_party/monocypher/monocypher.cpp
    src/third_party/monocypher/monocypher-ed25519.cpp
)

# The mechanically namespaced Monocypher C source retains an upstream byte-to-bit
# expression that is safe in C but warns under the project's C++ -Wconversion policy.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(src/third_party/monocypher/monocypher.cpp
        PROPERTIES COMPILE_OPTIONS -Wno-conversion)
endif()

set(LUAX_COMPILER_SOURCES
    src/compiler/codegen/codegen.cpp
    src/compiler/codegen/codegen_binding.cpp
    src/compiler/codegen/codegen_stmt.cpp
    src/compiler/codegen/expression_emitter.cpp
    src/compiler/codegen/jump_patcher.cpp
    src/compiler/codegen/name_binder.cpp
    src/compiler/codegen/scope_manager.cpp
    src/compiler/codegen/statement_emitter.cpp
    src/compiler/lexer/lexer.cpp
    src/compiler/lexer/lexer_cursor.cpp
    src/compiler/parser/parser.cpp
    src/compiler/parser/parser_expr.cpp
    src/compiler/parser/parser_func.cpp
    src/compiler/parser/parser_primary.cpp
    src/compiler/parser/parser_stmt.cpp
    src/compiler/parser/parser_table.cpp
    src/compiler/codegen/function_compiler.cpp
)

set(LUAX_VM_SOURCES
    src/core/function.cpp
    src/core/gc_object.cpp
    src/core/gc_string.cpp
    src/core/metatable.cpp
    src/core/string_pool.cpp
    src/core/table.cpp
    src/core/upvalue.cpp
    src/core/userdata.cpp
    src/core/value.cpp
    src/core/thread.cpp
    src/gc/garbage_collector.cpp
    src/gc/gc_strategy.cpp
    src/gc/gc_mark.cpp
    src/gc/gc_sweep.cpp
    src/gc/gc_finalize.cpp
    src/gc/gc_weak.cpp
    src/vm/state/global_state.cpp
    src/vm/state/execution_state.cpp
    src/vm/state/stack.cpp
    src/vm/vm_arith.cpp
    src/vm/vm_call.cpp
    src/vm/vm_dispatch_strategy.cpp
    src/vm/vm_handlers.cpp
    src/vm/vm_handlers/vm_handlers_arith.cpp
    src/vm/vm_handlers/vm_handlers_branch.cpp
    src/vm/vm_handlers/vm_handlers_call.cpp
    src/vm/vm_handlers/vm_handlers_closure.cpp
    src/vm/vm_handlers/vm_handlers_data.cpp
    src/vm/vm_handlers/vm_handlers_global_upvalue.cpp
    src/vm/vm_handlers/vm_handlers_loop.cpp
    src/vm/vm_handlers/vm_handlers_table.cpp
    src/vm/vm_handlers/vm_handlers_unary.cpp
    src/vm/vm_entry.cpp
    src/vm/vm_frame.cpp
    src/vm/vm_loop.cpp
    src/vm/vm_ops.cpp
    src/vm/runtime_diagnostics.cpp
    src/vm/vm_table.cpp
    src/vm/vm_trace.cpp
    src/vm/vm.cpp
    src/debug/value_serializer.cpp
    src/debug/json_trace_sink.cpp
    src/runtime/binary_chunk.cpp
    src/runtime/bytecode_verifier.cpp
    src/stdlib/base_library.cpp
    src/stdlib/bit32_library.cpp
    src/stdlib/buffer_library.cpp
    src/stdlib/integer_library.cpp
    src/stdlib/math_library.cpp
    src/stdlib/native_call.cpp
    src/stdlib/standard_library.cpp
    src/stdlib/string_library.cpp
    src/stdlib/table_library.cpp
    src/stdlib/debug_library.cpp
    src/stdlib/time_library.cpp
    src/stdlib/log_library.cpp
    src/stdlib/utf8_library.cpp
    src/stdlib/json_library.cpp
    src/stdlib/codec_library.cpp
    src/stdlib/random_library.cpp
)

# The Luax graph owns every built runtime source. LUX-305 removed the
# transitional YanLua monolith and its C API consumers.
function(luax_configure_component target_name export_name)
    target_compile_features(${target_name} PUBLIC cxx_std_23)
    target_include_directories(${target_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(${target_name} PROPERTIES EXPORT_NAME ${export_name})
    lua_configure_target_warnings(${target_name})
endfunction()

add_library(luax_common STATIC ${LUAX_COMMON_SOURCES})
add_library(Luax::Common ALIAS luax_common)
luax_configure_component(luax_common Common)
target_include_directories(luax_common
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

add_library(luax_ast STATIC ${LUAX_AST_SOURCES})
add_library(Luax::Ast ALIAS luax_ast)
luax_configure_component(luax_ast Ast)
target_link_libraries(luax_ast PRIVATE luax_common)

add_library(luax_bytecode STATIC ${LUAX_BYTECODE_SOURCES})
add_library(Luax::Bytecode ALIAS luax_bytecode)
luax_configure_component(luax_bytecode Bytecode)
target_link_libraries(luax_bytecode PRIVATE luax_common)

add_library(luax_bundle STATIC ${LUAX_BUNDLE_SOURCES})
add_library(Luax::Bundle ALIAS luax_bundle)
luax_configure_component(luax_bundle Bundle)
target_include_directories(luax_bundle
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(luax_bundle PRIVATE luax_common)

add_library(luax_vm STATIC ${LUAX_VM_SOURCES})
add_library(Luax::VM ALIAS luax_vm)
luax_configure_component(luax_vm VM)
target_link_libraries(luax_vm PRIVATE luax_common luax_bytecode)

add_library(luax_compiler STATIC ${LUAX_COMPILER_SOURCES})
add_library(Luax::Compiler ALIAS luax_compiler)
luax_configure_component(luax_compiler Compiler)
target_link_libraries(luax_compiler PRIVATE luax_common luax_ast luax_bytecode luax_vm)

add_library(luax_host STATIC src/luax/host.cpp src/luax/transfer_codec.cpp src/luax/host_api_catalog.cpp)
add_library(Luax::Host ALIAS luax_host)
luax_configure_component(luax_host Host)
target_include_directories(luax_host
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(luax_host PUBLIC luax_common)
target_link_libraries(luax_vm PRIVATE luax_host)

# Bind is an optional header-only workflow over the typed HostFunction boundary.
# Later BIND slices add templates without creating a second runtime component.
add_library(luax_bind INTERFACE)
add_library(Luax::Bind ALIAS luax_bind)
target_compile_features(luax_bind INTERFACE cxx_std_23)
target_include_directories(luax_bind
    INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(luax_bind INTERFACE luax_host)
set_target_properties(luax_bind PROPERTIES EXPORT_NAME Bind)

# Runtime is the compiler-free production façade. DevelopmentRuntime is the
# explicit trusted-source variant; the two archives are mutually exclusive.
set(LUAX_RUNTIME_SOURCES
    src/luax/hierarchical_memory_resource.cpp
    src/luax/memory_budget_group.cpp
    src/luax/runtime.cpp
)

add_library(luax_runtime STATIC ${LUAX_RUNTIME_SOURCES})
add_library(Luax::Runtime ALIAS luax_runtime)
target_link_libraries(luax_runtime PUBLIC luax_host luax_bundle PRIVATE luax_vm)
target_compile_definitions(luax_runtime PRIVATE LUAX_PRODUCTION_RUNTIME=1)
target_compile_features(luax_runtime PUBLIC cxx_std_23)
target_include_directories(luax_runtime
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)
set_target_properties(luax_runtime PROPERTIES EXPORT_NAME Runtime)
lua_configure_target_warnings(luax_runtime)

add_library(luax_development_runtime STATIC ${LUAX_RUNTIME_SOURCES} src/luax/development_services.cpp)
add_library(Luax::DevelopmentRuntime ALIAS luax_development_runtime)
target_link_libraries(luax_development_runtime PUBLIC luax_host luax_bundle PRIVATE luax_compiler)
target_link_libraries(luax_development_runtime PRIVATE Threads::Threads)
target_compile_definitions(luax_development_runtime PUBLIC LUAX_DEVELOPMENT_RUNTIME=1)
target_compile_features(luax_development_runtime PUBLIC cxx_std_23)
target_include_directories(luax_development_runtime
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)
set_target_properties(luax_development_runtime PROPERTIES EXPORT_NAME DevelopmentRuntime)
lua_configure_target_warnings(luax_development_runtime)

install(TARGETS
    luax_common
    luax_ast
    luax_bytecode
    luax_bundle
    luax_vm
    luax_compiler
    luax_host
    luax_bind
    luax_runtime
    luax_development_runtime
    EXPORT LuaxTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY include/luax DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DATADIR}/luax)
configure_package_config_file(
    cmake/LuaxConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/LuaxConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Luax
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/LuaxConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
)
install(EXPORT LuaxTargets
    FILE LuaxTargets.cmake
    NAMESPACE Luax::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Luax
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/LuaxConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/LuaxConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Luax
)

if(LUA_CPP_BUILD_FUZZERS)
    set(LUA_FUZZ_TARGETS undump bytecode_verifier parser stdlib_numeric_arguments gc_lifecycle bundle_loader)
    foreach(fuzzer_name IN LISTS LUA_FUZZ_TARGETS)
        add_executable(fuzz_${fuzzer_name} tests/fuzz/fuzz_${fuzzer_name}.cpp)
        if(fuzzer_name STREQUAL "bundle_loader")
            target_link_libraries(fuzz_${fuzzer_name}
                PRIVATE Luax::Runtime Luax::VM Luax::Host Luax::Bundle
            )
        else()
            target_link_libraries(fuzz_${fuzzer_name} PRIVATE Luax::DevelopmentRuntime)
        endif()
        target_include_directories(fuzz_${fuzzer_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_options(fuzz_${fuzzer_name} PRIVATE -fsanitize=fuzzer,address,undefined)
        lua_configure_target_warnings(fuzz_${fuzzer_name})
    endforeach()
endif()

function(lua_configure_runtime_stack target_name)
    if(MSVC)
        # Debug builds keep larger VM dispatch frames; Lua callbacks from C
        # library functions can recurse through the VM before Lua's own stack
        # guard is reached.
        target_link_options(${target_name} PRIVATE "/STACK:16777216")
    endif()
endfunction()

if(LUA_CPP_BUILD_TOOLS)
    add_library(luax_tool_support STATIC src/tools/tool_support.cpp src/tools/catalog_schema.cpp)
    luax_configure_component(luax_tool_support ToolSupport)
    target_link_libraries(luax_tool_support PUBLIC Luax::Host)

    add_executable(luax_cli src/luax/cli_main.cpp)
    add_executable(Luax::CLI ALIAS luax_cli)
    target_link_libraries(luax_cli PRIVATE Luax::DevelopmentRuntime)
    set_target_properties(luax_cli PROPERTIES OUTPUT_NAME luax)

    add_executable(luax_compiler_tool src/tools/luaxc_main.cpp)
    target_link_libraries(luax_compiler_tool PRIVATE luax_tool_support Luax::DevelopmentRuntime)
    target_include_directories(luax_compiler_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(luax_compiler_tool PROPERTIES OUTPUT_NAME luaxc)

    add_executable(luax_bytecode_tool src/tools/luax_bytecode_main.cpp)
    target_link_libraries(luax_bytecode_tool PRIVATE luax_tool_support Luax::VM)
    target_include_directories(luax_bytecode_tool PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    set_target_properties(luax_bytecode_tool PROPERTIES OUTPUT_NAME luax-bytecode)

    add_executable(luax_bundle_tool src/tools/luax_bundle_main.cpp)
    target_link_libraries(luax_bundle_tool PRIVATE luax_tool_support Luax::Bundle Luax::VM)
    target_include_directories(luax_bundle_tool PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    set_target_properties(luax_bundle_tool PROPERTIES OUTPUT_NAME luax-bundle)

    add_executable(luax_api_gen_tool src/tools/luax_api_gen_main.cpp)
    target_link_libraries(luax_api_gen_tool PRIVATE luax_tool_support)
    target_include_directories(luax_api_gen_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(luax_api_gen_tool PROPERTIES OUTPUT_NAME luax-api-gen)

    add_executable(luax_lint_tool src/tools/luax_lint_main.cpp src/tools/ast_lint.cpp)
    target_link_libraries(luax_lint_tool PRIVATE luax_tool_support Luax::DevelopmentRuntime)
    target_include_directories(luax_lint_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(luax_lint_tool PROPERTIES OUTPUT_NAME luax-lint)

    add_executable(luax_cpp_embedding_example examples/luax_embedding.cpp)
    target_link_libraries(luax_cpp_embedding_example PRIVATE Luax::DevelopmentRuntime)

    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_cost_model_identity.py
        --root ${CMAKE_CURRENT_SOURCE_DIR} --print-json
        OUTPUT_VARIABLE reference_identity_json RESULT_VARIABLE reference_identity_status)
    if(NOT reference_identity_status EQUAL 0)
        message(FATAL_ERROR "Cannot read current Runtime identity for reference assets")
    endif()
    string(JSON reference_runtime_hash GET "${reference_identity_json}" runtime_sha256)
    add_executable(luax_reference_assets examples/game_reference/build_assets.cpp)
    target_link_libraries(luax_reference_assets PRIVATE Luax::DevelopmentRuntime)
    target_include_directories(luax_reference_assets PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(luax_reference_assets PRIVATE LUAX_REFERENCE_RUNTIME_HASH="${reference_runtime_hash}")
    lua_configure_target_warnings(luax_reference_assets)
    add_library(luax_reference_host_support STATIC examples/game_reference/concurrent.cpp)
    target_link_libraries(luax_reference_host_support PUBLIC Luax::Runtime Luax::Bind Threads::Threads)
    target_include_directories(luax_reference_host_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/examples/game_reference)
    target_compile_definitions(luax_reference_host_support PUBLIC LUAX_REFERENCE_RUNTIME_HASH="${reference_runtime_hash}")
    lua_configure_target_warnings(luax_reference_host_support)
    add_executable(luax_game_reference examples/game_reference/main.cpp examples/game_reference/concurrent_cli.cpp)
    set_target_properties(luax_game_reference PROPERTIES OUTPUT_NAME luax-game-reference)
    target_link_libraries(luax_game_reference PRIVATE luax_reference_host_support)
    lua_configure_target_warnings(luax_game_reference)
    lua_configure_runtime_stack(luax_game_reference)
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/reward_v1.luxb
        ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/reward_v2.luxb ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/reference.pub
        ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/host-api.luaxapi
        COMMAND luax_reference_assets ${CMAKE_CURRENT_SOURCE_DIR}/examples/game_reference ${CMAKE_CURRENT_BINARY_DIR}/reference-assets
        DEPENDS luax_reference_assets examples/game_reference/reward_v1.lua examples/game_reference/reward_v2.lua
        VERBATIM)
    set(reference_catalog_outputs)
    foreach(format IN ITEMS declarations completions markdown mock identity)
        set(reference_output "${CMAKE_CURRENT_BINARY_DIR}/reference-assets/host-api.${format}")
        add_custom_command(OUTPUT ${reference_output}
            COMMAND ${CMAKE_COMMAND} -E rm -f ${reference_output}
            COMMAND luax_api_gen_tool --format ${format} -o ${reference_output}
                ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/host-api.luaxapi
            DEPENDS luax_api_gen_tool ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/host-api.luaxapi
            VERBATIM)
        list(APPEND reference_catalog_outputs ${reference_output})
    endforeach()
    add_custom_target(luax_reference_demo DEPENDS luax_game_reference luax_lint_tool
        ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/reward_v1.luxb ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/reward_v2.luxb
        ${reference_catalog_outputs})
    if(BUILD_TESTING AND LUA_CPP_BUILD_TESTS)
        add_executable(luax_reference_multiawait_contract tests/contract/luax_reference_multiawait_contract.cpp)
        target_link_libraries(luax_reference_multiawait_contract PRIVATE luax_reference_host_support Luax::DevelopmentRuntime)
        add_dependencies(luax_reference_multiawait_contract luax_reference_demo)
        lua_configure_target_warnings(luax_reference_multiawait_contract)
        lua_configure_runtime_stack(luax_reference_multiawait_contract)
        add_test(NAME luax_reference_multiawait_contract
            COMMAND luax_reference_multiawait_contract ${CMAKE_CURRENT_BINARY_DIR}/reference-assets)
        set_tests_properties(luax_reference_multiawait_contract PROPERTIES LABELS "luax;reference;p7;continuation" TIMEOUT 30)
        foreach(reference_version IN ITEMS v1 v2)
            add_test(NAME luax_reference_${reference_version}_lint_contract
                COMMAND luax_lint_tool --api ${CMAKE_CURRENT_BINARY_DIR}/reference-assets/host-api.luaxapi
                    --capability Repository --capability Effect --capability Timer
                    ${CMAKE_CURRENT_SOURCE_DIR}/examples/game_reference/reward_${reference_version}.lua)
            set_tests_properties(luax_reference_${reference_version}_lint_contract PROPERTIES
                LABELS "luax;reference;p7;lint" TIMEOUT 10)
        endforeach()
    endif()

    lua_configure_target_warnings(luax_cli)
    lua_configure_target_warnings(luax_compiler_tool)
    lua_configure_target_warnings(luax_bytecode_tool)
    lua_configure_target_warnings(luax_bundle_tool)
    lua_configure_target_warnings(luax_api_gen_tool)
    lua_configure_target_warnings(luax_lint_tool)
    lua_configure_target_warnings(luax_cpp_embedding_example)
    lua_configure_runtime_stack(luax_cli)
    lua_configure_runtime_stack(luax_compiler_tool)
    lua_configure_runtime_stack(luax_bytecode_tool)
    lua_configure_runtime_stack(luax_bundle_tool)
    lua_configure_runtime_stack(luax_api_gen_tool)
    lua_configure_runtime_stack(luax_lint_tool)
    lua_configure_runtime_stack(luax_cpp_embedding_example)

    install(TARGETS luax_cli luax_compiler_tool luax_bytecode_tool luax_bundle_tool
        luax_api_gen_tool luax_lint_tool
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

include(CTest)

if(BUILD_TESTING AND LUA_CPP_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    add_executable(luax_runtime_benchmark benchmarks/luax_runtime_benchmark.cpp)
    target_link_libraries(luax_runtime_benchmark PRIVATE luax_tool_support Luax::DevelopmentRuntime)
    target_include_directories(luax_runtime_benchmark PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(luax_runtime_benchmark PRIVATE
        LUAX_BENCHMARK_SOURCE_REVISION="${LUAX_PACKAGE_SOURCE_REVISION_RESOLVED}"
    )
    lua_configure_target_warnings(luax_runtime_benchmark)
    lua_configure_runtime_stack(luax_runtime_benchmark)
    add_test(NAME luax_runtime_benchmark_smoke
        COMMAND $<TARGET_FILE:luax_runtime_benchmark> --samples 3 --iterations 100
    )
    set_tests_properties(luax_runtime_benchmark_smoke PROPERTIES
        LABELS "luax;m10;lux-1002;benchmark;performance"
        TIMEOUT 30
    )
    add_test(NAME luax_runtime_benchmark_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/verify_luax_runtime_benchmark.py
            --benchmark $<TARGET_FILE:luax_runtime_benchmark>
    )
    set_tests_properties(luax_runtime_benchmark_contract PROPERTIES
        DEPENDS luax_runtime_benchmark_smoke
        LABELS "luax;m10;lux-1002;benchmark;performance;api-contract"
        TIMEOUT 30
    )

    add_executable(luax_runtime_soak tests/soak/luax_runtime_soak.cpp)
    target_link_libraries(luax_runtime_soak PRIVATE luax_tool_support Luax::DevelopmentRuntime)
    target_include_directories(luax_runtime_soak PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(luax_runtime_soak PRIVATE
        LUAX_SOAK_SOURCE_REVISION="${LUAX_PACKAGE_SOURCE_REVISION_RESOLVED}"
    )
    lua_configure_target_warnings(luax_runtime_soak)
    lua_configure_runtime_stack(luax_runtime_soak)
    add_test(NAME luax_runtime_soak_runner_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/verify_luax_runtime_soak.py
            --soak $<TARGET_FILE:luax_runtime_soak>
    )
    set_tests_properties(luax_runtime_soak_runner_contract PROPERTIES
        LABELS "luax;m10;lux-1004;soak;fault-injection;race;sanitizer-contract"
        TIMEOUT 15
    )

    if(MSVC)
        get_filename_component(_luax_linker_directory "${CMAKE_LINKER}" DIRECTORY)
        set(_luax_symbol_tool "${_luax_linker_directory}/dumpbin.exe")
        set(_luax_symbol_format dumpbin)
    else()
        find_program(
            _luax_llvm_nm
            NAMES llvm-nm llvm-nm-21 llvm-nm-20 llvm-nm-19 llvm-nm-18 llvm-nm-17
        )
        if(_luax_llvm_nm)
            set(_luax_symbol_tool "${_luax_llvm_nm}")
            set(_luax_symbol_format nm)
        elseif(CMAKE_NM)
            set(_luax_symbol_tool "${CMAKE_NM}")
            set(_luax_symbol_format nm)
        endif()
    endif()
    if(NOT _luax_symbol_tool OR NOT EXISTS "${_luax_symbol_tool}")
        message(FATAL_ERROR "A symbol inspection tool is required for the Luax product contract")
    endif()

    try_compile(
        LUAX_UNSAFE_HANDLE_CONSTRUCTION_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_unsafe_handle
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_UNSAFE_HANDLE_COMPILE_OUTPUT
    )
    if(LUAX_UNSAFE_HANDLE_CONSTRUCTION_COMPILES)
        message(FATAL_ERROR
            "ModuleHandle raw identity construction unexpectedly compiled:\n"
            "${LUAX_UNSAFE_HANDLE_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_UNSAFE_HANDLE_COMPILE_OUTPUT)

    try_compile(
        LUAX_UNSAFE_FUNCTION_HANDLE_CONSTRUCTION_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-function-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_unsafe_function_handle
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_UNSAFE_FUNCTION_HANDLE_COMPILE_OUTPUT
    )
    if(LUAX_UNSAFE_FUNCTION_HANDLE_CONSTRUCTION_COMPILES)
        message(FATAL_ERROR
            "FunctionHandle raw identity construction unexpectedly compiled:\n"
            "${LUAX_UNSAFE_FUNCTION_HANDLE_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_UNSAFE_FUNCTION_HANDLE_COMPILE_OUTPUT)

    try_compile(
        LUAX_UNSAFE_HOST_CALLBACK_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-host-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_unsafe_host_callback
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_UNSAFE_HOST_CALLBACK_COMPILE_OUTPUT
    )
    if(LUAX_UNSAFE_HOST_CALLBACK_COMPILES)
        message(FATAL_ERROR
            "A raw-pointer Host callback unexpectedly compiled:\n"
            "${LUAX_UNSAFE_HOST_CALLBACK_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_UNSAFE_HOST_CALLBACK_COMPILE_OUTPUT)

    try_compile(
        LUAX_UNSAFE_BYTE_IO_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-byte-io-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_unsafe_byte_io
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_UNSAFE_BYTE_IO_COMPILE_OUTPUT
    )
    if(LUAX_UNSAFE_BYTE_IO_COMPILES)
        message(FATAL_ERROR
            "A raw-pointer byte-I/O callback unexpectedly compiled:\n"
            "${LUAX_UNSAFE_BYTE_IO_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_UNSAFE_BYTE_IO_COMPILE_OUTPUT)

    try_compile(
        LUAX_UNSAFE_BINARY_SINK_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-binary-sink-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_unsafe_binary_sink
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_UNSAFE_BINARY_SINK_COMPILE_OUTPUT
    )
    if(LUAX_UNSAFE_BINARY_SINK_COMPILES)
        message(FATAL_ERROR
            "A raw-pointer binary sink unexpectedly compiled:\n"
            "${LUAX_UNSAFE_BINARY_SINK_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_UNSAFE_BINARY_SINK_COMPILE_OUTPUT)

    try_compile(
        LUAX_UNSAFE_EXECUTION_OBSERVER_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-execution-observer-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_unsafe_execution_observer
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_UNSAFE_EXECUTION_OBSERVER_COMPILE_OUTPUT
    )
    if(LUAX_UNSAFE_EXECUTION_OBSERVER_COMPILES)
        message(FATAL_ERROR
            "A raw-pointer execution observer unexpectedly compiled:\n"
            "${LUAX_UNSAFE_EXECUTION_OBSERVER_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_UNSAFE_EXECUTION_OBSERVER_COMPILE_OUTPUT)

    try_compile(
        LUAX_UNSAFE_MEMORY_RESOURCE_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-memory-resource-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_unsafe_memory_resource
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_UNSAFE_MEMORY_RESOURCE_COMPILE_OUTPUT
    )
    if(LUAX_UNSAFE_MEMORY_RESOURCE_COMPILES)
        message(FATAL_ERROR
            "A lua_Alloc-style memory callback unexpectedly compiled:\n"
            "${LUAX_UNSAFE_MEMORY_RESOURCE_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_UNSAFE_MEMORY_RESOURCE_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_GENERIC_LAMBDA_INFERENCE_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-generic-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_generic_lambda_requires_signature
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_GENERIC_LAMBDA_COMPILE_OUTPUT
    )
    if(LUAX_BIND_GENERIC_LAMBDA_INFERENCE_COMPILES)
        message(FATAL_ERROR
            "A generic lambda unexpectedly received inferred FunctionTraits:\n"
            "${LUAX_BIND_GENERIC_LAMBDA_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_GENERIC_LAMBDA_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_OVERLOADED_CALLABLE_INFERENCE_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-overloaded-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_overloaded_callable_requires_signature
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_OVERLOADED_CALLABLE_COMPILE_OUTPUT
    )
    if(LUAX_BIND_OVERLOADED_CALLABLE_INFERENCE_COMPILES)
        message(FATAL_ERROR
            "An overloaded function object unexpectedly received inferred FunctionTraits:\n"
            "${LUAX_BIND_OVERLOADED_CALLABLE_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_OVERLOADED_CALLABLE_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_RAW_POINTER_CODEC_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-raw-pointer-codec-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_raw_pointer_codec
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_RAW_POINTER_CODEC_COMPILE_OUTPUT
    )
    if(LUAX_BIND_RAW_POINTER_CODEC_COMPILES)
        message(FATAL_ERROR
            "A raw pointer unexpectedly received a public ValueCodec:\n"
            "${LUAX_BIND_RAW_POINTER_CODEC_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_RAW_POINTER_CODEC_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_SHARED_POINTER_CODEC_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-shared-pointer-codec-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_shared_pointer_codec
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_SHARED_POINTER_CODEC_COMPILE_OUTPUT
    )
    if(LUAX_BIND_SHARED_POINTER_CODEC_COMPILES)
        message(FATAL_ERROR
            "A shared_ptr unexpectedly received a public ValueCodec:\n"
            "${LUAX_BIND_SHARED_POINTER_CODEC_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_SHARED_POINTER_CODEC_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_CLASS_RAW_POINTER_HANDLE_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-class-raw-pointer-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_class_raw_pointer_handle
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_CLASS_RAW_POINTER_HANDLE_COMPILE_OUTPUT
    )
    if(LUAX_BIND_CLASS_RAW_POINTER_HANDLE_COMPILES)
        message(FATAL_ERROR
            "A raw pointer unexpectedly received a ClassBuilder handle contract:\n"
            "${LUAX_BIND_CLASS_RAW_POINTER_HANDLE_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_CLASS_RAW_POINTER_HANDLE_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_CLASS_SHARED_POINTER_HANDLE_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-class-shared-pointer-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_class_shared_pointer_handle
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_CLASS_SHARED_POINTER_HANDLE_COMPILE_OUTPUT
    )
    if(LUAX_BIND_CLASS_SHARED_POINTER_HANDLE_COMPILES)
        message(FATAL_ERROR
            "A shared_ptr unexpectedly received a ClassBuilder handle contract:\n"
            "${LUAX_BIND_CLASS_SHARED_POINTER_HANDLE_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_CLASS_SHARED_POINTER_HANDLE_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_CLASS_IMMUTABLE_MUTATION_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-class-immutable-mutation-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_class_immutable_mutation
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_CLASS_IMMUTABLE_MUTATION_COMPILE_OUTPUT
    )
    if(LUAX_BIND_CLASS_IMMUTABLE_MUTATION_COMPILES)
        message(FATAL_ERROR
            "An ImmutableResourceHandle unexpectedly bound a mutating member:\n"
            "${LUAX_BIND_CLASS_IMMUTABLE_MUTATION_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_CLASS_IMMUTABLE_MUTATION_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_MEMBER_FUNCTION_LOWERING_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-member-function-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_member_function_requires_handle
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_MEMBER_FUNCTION_COMPILE_OUTPUT
    )
    if(LUAX_BIND_MEMBER_FUNCTION_LOWERING_COMPILES)
        message(FATAL_ERROR
            "A member function pointer unexpectedly bypassed handle-based class binding:\n"
            "${LUAX_BIND_MEMBER_FUNCTION_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_MEMBER_FUNCTION_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_BORROWED_CALL_RESULT_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-borrowed-result-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_call_as_borrowed_result
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_BORROWED_RESULT_COMPILE_OUTPUT
    )
    if(LUAX_BIND_BORROWED_CALL_RESULT_COMPILES)
        message(FATAL_ERROR
            "callAs unexpectedly allowed a borrowed result to escape CallResult storage:\n"
            "${LUAX_BIND_BORROWED_RESULT_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_BORROWED_RESULT_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_EMPTY_OVERLOAD_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-empty-overload-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_empty_overload
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_EMPTY_OVERLOAD_COMPILE_OUTPUT
    )
    if(LUAX_BIND_EMPTY_OVERLOAD_COMPILES)
        message(FATAL_ERROR
            "An empty deterministic overload set unexpectedly compiled:\n"
            "${LUAX_BIND_EMPTY_OVERLOAD_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_EMPTY_OVERLOAD_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_OVERLOAD_GENERIC_INFERENCE_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-overload-generic-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_overload_generic_requires_signatures
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_OVERLOAD_GENERIC_COMPILE_OUTPUT
    )
    if(LUAX_BIND_OVERLOAD_GENERIC_INFERENCE_COMPILES)
        message(FATAL_ERROR
            "A generic overload candidate unexpectedly compiled without an explicit signature:\n"
            "${LUAX_BIND_OVERLOAD_GENERIC_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_OVERLOAD_GENERIC_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_OVERLOAD_MEMBER_FUNCTION_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-overload-member-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_overload_member_requires_handle
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_OVERLOAD_MEMBER_COMPILE_OUTPUT
    )
    if(LUAX_BIND_OVERLOAD_MEMBER_FUNCTION_COMPILES)
        message(FATAL_ERROR
            "An overload member-function candidate unexpectedly bypassed handle-based class binding:\n"
            "${LUAX_BIND_OVERLOAD_MEMBER_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_OVERLOAD_MEMBER_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_ASYNC_RAW_HOST_SUSPEND_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-async-raw-suspend-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_async_raw_host_suspend
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_ASYNC_RAW_HOST_SUSPEND_COMPILE_OUTPUT
    )
    if(LUAX_BIND_ASYNC_RAW_HOST_SUSPEND_COMPILES)
        message(FATAL_ERROR
            "A synchronous Bind return unexpectedly forged HostSuspend without AsyncReturnCodec approval:\n"
            "${LUAX_BIND_ASYNC_RAW_HOST_SUSPEND_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_ASYNC_RAW_HOST_SUSPEND_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_ASYNC_UNAPPROVED_TASK_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-async-unapproved-task-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_async_unapproved_task
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_ASYNC_UNAPPROVED_TASK_COMPILE_OUTPUT
    )
    if(LUAX_BIND_ASYNC_UNAPPROVED_TASK_COMPILES)
        message(FATAL_ERROR
            "An unapproved Task unexpectedly received structured-async Bind lowering:\n"
            "${LUAX_BIND_ASYNC_UNAPPROVED_TASK_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_ASYNC_UNAPPROVED_TASK_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_ASYNC_BORROWED_COMPLETION_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-async-borrowed-completion-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_async_borrowed_completion
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_ASYNC_BORROWED_COMPLETION_COMPILE_OUTPUT
    )
    if(LUAX_BIND_ASYNC_BORROWED_COMPLETION_COMPILES)
        message(FATAL_ERROR
            "An async Task unexpectedly published a borrowed completion type:\n"
            "${LUAX_BIND_ASYNC_BORROWED_COMPLETION_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_ASYNC_BORROWED_COMPLETION_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_ASYNC_COMPLETION_OBJECT_HANDLE_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-async-completion-object-handle-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_async_completion_object_handle
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_ASYNC_COMPLETION_OBJECT_HANDLE_COMPILE_OUTPUT
    )
    if(LUAX_BIND_ASYNC_COMPLETION_OBJECT_HANDLE_COMPILES)
        message(FATAL_ERROR
            "A bound object handle unexpectedly crossed the detached async completion boundary:\n"
            "${LUAX_BIND_ASYNC_COMPLETION_OBJECT_HANDLE_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_ASYNC_COMPLETION_OBJECT_HANDLE_COMPILE_OUTPUT)

    try_compile(
        LUAX_BIND_ASYNC_COMPLETION_DIRECT_PACKET_COMPILES
        ${CMAKE_CURRENT_BINARY_DIR}/luax-bind-async-completion-direct-packet-compile-fail
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail
        luax_unsafe_handle
        luax_bind_async_completion_direct_packet
        CMAKE_FLAGS
            -DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE LUAX_BIND_ASYNC_COMPLETION_DIRECT_PACKET_COMPILE_OUTPUT
    )
    if(LUAX_BIND_ASYNC_COMPLETION_DIRECT_PACKET_COMPILES)
        message(FATAL_ERROR
            "An unvalidated detached async completion packet was directly constructible:\n"
            "${LUAX_BIND_ASYNC_COMPLETION_DIRECT_PACKET_COMPILE_OUTPUT}"
        )
    endif()
    unset(LUAX_BIND_ASYNC_COMPLETION_DIRECT_PACKET_COMPILE_OUTPUT)

    add_test(
        NAME luax_m0_product_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m0_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m0_product_contract PROPERTIES
        LABELS "luax;m0;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m1_facade_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m1_facade_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m1_facade_contract PROPERTIES
        LABELS "luax;m1;api-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_product_symbol_scanner_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/test_luax_product_symbols.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_product_symbol_scanner_contract PROPERTIES
        LABELS "luax;m3;api-contract;product-link;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m3_host_function_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m3_host_function_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m3_host_function_contract PROPERTIES
        LABELS "luax;m3;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m6_structured_continuation_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m6_structured_continuation.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m6_structured_continuation_contract PROPERTIES
        LABELS "luax;m6;lux-600;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m6_continuation_epoch_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m6_continuation_epoch.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m6_continuation_epoch_contract PROPERTIES
        LABELS "luax;m6;lux-601;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m6_async_transfer_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m6_async_transfer.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m6_async_transfer_contract PROPERTIES
        LABELS "luax;m6;lux-602;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m6_continuation_terminal_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m6_continuation_terminal.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m6_continuation_terminal_contract PROPERTIES
        LABELS "luax;m6;lux-603;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m6_continuation_budget_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m6_continuation_budget.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m6_continuation_budget_contract PROPERTIES
        LABELS "luax;m6;lux-604;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m6_continuation_race_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m6_continuation_race.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m6_continuation_race_contract PROPERTIES
        LABELS "luax;m6;lux-605;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m3_internal_trampoline_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m3_internal_trampoline_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m3_internal_trampoline_contract PROPERTIES
        LABELS "luax;m3;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m3_typed_stdlib_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m3_typed_stdlib_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m3_typed_stdlib_contract PROPERTIES
        LABELS "luax;m3;stdlib;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m3_no_c_abi_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m3_no_c_abi_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m3_no_c_abi_contract PROPERTIES
        LABELS "luax;m3;api-contract;product-link;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_bind_component_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_bind_component_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_bind_component_architecture_contract PROPERTIES
        LABELS "luax;bind;bind-101;bind-102;bind-103;bind-104;bind-105;bind-300;bind-401;bind-402;bind-403;api-contract;product-link;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_bind_async_return_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_bind_async_return.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_bind_async_return_architecture_contract PROPERTIES
        LABELS "luax;bind;bind-401;bind-402;m6;host;continuation;api-contract;product-link;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_bind_async_completion_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_bind_async_completion.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_bind_async_completion_architecture_contract PROPERTIES
        LABELS "luax;bind;bind-403;m6;host;continuation;api-contract;product-link;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m7_adapter_authorization_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m7_adapter_authorization.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m7_adapter_authorization_contract PROPERTIES
        LABELS "luax;m7;lux-700;integration;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m7_generic_script_port_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m7_generic_script_port.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m7_generic_script_port_contract PROPERTIES
        LABELS "luax;m7;lux-701;integration;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m7_private_adapter_target_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m7_private_adapter_target.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m7_private_adapter_target_contract PROPERTIES
        LABELS "luax;m7;lux-702;integration;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m7_binding_registry_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m7_binding_registry.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m7_binding_registry_contract PROPERTIES
        LABELS "luax;m7;lux-703;integration;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m7_policy_mapping_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m7_policy_mapping.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m7_policy_mapping_contract PROPERTIES
        LABELS "luax;m7;lux-704;integration;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m7_vertical_script_slices_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m7_vertical_script_slices.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m7_vertical_script_slices_contract PROPERTIES
        LABELS "luax;m7;lux-705;integration;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m3_typed_byte_io_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m3_typed_byte_io_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m3_typed_byte_io_contract PROPERTIES
        LABELS "luax;m3;byte-io;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m3_execution_control_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m3_execution_control_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m3_execution_control_contract PROPERTIES
        LABELS "luax;m3;execution;observer;cancellation;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m3_memory_resource_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m3_memory_resource_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m3_memory_resource_contract PROPERTIES
        LABELS "luax;m3;memory;allocator;api-contract;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m4_allocation_domain_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m4_allocation_domains.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m4_allocation_domain_contract PROPERTIES
        LABELS "luax;m4;memory;allocator;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m4_host_boundary_meter_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_host_boundary_meter_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m4_host_boundary_meter_contract PROPERTIES
        LABELS "luax;m4;lux-406;bind;bind-200;host;memory;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m4_hierarchical_memory_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m4_hierarchical_memory_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m4_hierarchical_memory_contract PROPERTIES
        LABELS "luax;m4;memory;allocator;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m4_resource_metrics_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m4_resource_metrics_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m4_resource_metrics_contract PROPERTIES
        LABELS "luax;m4;lux-403;memory;gc;metrics;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m4_unified_safepoint_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m4_unified_safepoint_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m4_unified_safepoint_contract PROPERTIES
        LABELS "luax;m4;lux-404;execution;safepoint;gc;debug;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m4_sandbox_buffer_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m4_sandbox_buffer_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m4_sandbox_buffer_contract PROPERTIES
        LABELS "luax;m4;lux-405;sandbox;buffer;userdata;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME luax_m4_failure_race_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m4_failure_race_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m4_failure_race_architecture_contract PROPERTIES
        LABELS "luax;m4;lux-407;memory;gc;cancellation;fuzz;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_executable(luax_move_only_function_contract tests/contract/luax_move_only_function_contract.cpp)
    target_link_libraries(luax_move_only_function_contract PRIVATE Luax::Common)
    lua_configure_target_warnings(luax_move_only_function_contract)
    add_test(NAME luax_move_only_function_contract COMMAND $<TARGET_FILE:luax_move_only_function_contract>)
    set_tests_properties(luax_move_only_function_contract PROPERTIES
        LABELS "luax;m3;host;api-contract;portability;sanitizer-contract"
    )

    add_test(
        NAME luax_m5_bytecode_format_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_bytecode_format_contract.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m5_bytecode_format_architecture_contract PROPERTIES
        LABELS "luax;m5;lux-500;bytecode;buffer;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_executable(luax_runtime_facade_contract tests/contract/luax_runtime_facade.cpp)
    target_link_libraries(luax_runtime_facade_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_runtime_facade_contract)
    lua_configure_runtime_stack(luax_runtime_facade_contract)
    add_test(NAME luax_runtime_facade_contract COMMAND $<TARGET_FILE:luax_runtime_facade_contract>)
    set_tests_properties(luax_runtime_facade_contract PROPERTIES LABELS "luax;m1;m2;api-contract")

    add_executable(luax_bind_surface_contract tests/contract/luax_bind_surface_contract.cpp)
    target_link_libraries(luax_bind_surface_contract PRIVATE Luax::Bind)
    lua_configure_target_warnings(luax_bind_surface_contract)
    add_test(NAME luax_bind_surface_contract COMMAND $<TARGET_FILE:luax_bind_surface_contract>)
    set_tests_properties(luax_bind_surface_contract PROPERTIES
        LABELS "luax;bind;bind-101;api-contract;product-link"
    )

    add_executable(luax_bind_function_traits_contract tests/contract/luax_bind_function_traits_contract.cpp)
    target_link_libraries(luax_bind_function_traits_contract PRIVATE Luax::Bind)
    lua_configure_target_warnings(luax_bind_function_traits_contract)
    add_test(NAME luax_bind_function_traits_contract COMMAND $<TARGET_FILE:luax_bind_function_traits_contract>)
    set_tests_properties(luax_bind_function_traits_contract PROPERTIES
        LABELS "luax;bind;bind-102;api-contract;product-link"
    )

    add_executable(luax_bind_value_codec_contract tests/contract/luax_bind_value_codec_contract.cpp)
    target_link_libraries(luax_bind_value_codec_contract PRIVATE Luax::Bind)
    lua_configure_target_warnings(luax_bind_value_codec_contract)
    add_test(NAME luax_bind_value_codec_contract COMMAND $<TARGET_FILE:luax_bind_value_codec_contract>)
    set_tests_properties(luax_bind_value_codec_contract PROPERTIES
        LABELS "luax;bind;bind-103;api-contract;product-link;sanitizer-contract"
    )

    add_executable(luax_bind_function_contract tests/contract/luax_bind_function_contract.cpp)
    target_link_libraries(luax_bind_function_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_bind_function_contract)
    lua_configure_runtime_stack(luax_bind_function_contract)
    add_test(NAME luax_bind_function_contract COMMAND $<TARGET_FILE:luax_bind_function_contract>)
    set_tests_properties(luax_bind_function_contract PROPERTIES
        LABELS "luax;bind;bind-104;api-contract;product-link;sanitizer-contract"
    )

    add_executable(luax_bind_overload_contract tests/contract/luax_bind_overload_contract.cpp)
    target_link_libraries(luax_bind_overload_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_bind_overload_contract)
    lua_configure_runtime_stack(luax_bind_overload_contract)
    add_test(NAME luax_bind_overload_contract COMMAND $<TARGET_FILE:luax_bind_overload_contract>)
    set_tests_properties(luax_bind_overload_contract PROPERTIES
        LABELS "luax;bind;bind-105;api-contract;product-link;sanitizer-contract"
    )

    add_executable(luax_bind_async_return_contract tests/contract/luax_bind_async_return_contract.cpp)
    target_link_libraries(luax_bind_async_return_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_bind_async_return_contract)
    lua_configure_runtime_stack(luax_bind_async_return_contract)
    add_test(NAME luax_bind_async_return_contract COMMAND $<TARGET_FILE:luax_bind_async_return_contract>)
    set_tests_properties(luax_bind_async_return_contract PROPERTIES
        LABELS "luax;bind;bind-401;bind-402;m6;host;continuation;api-contract;product-link;sanitizer-contract"
        TIMEOUT 20
    )

    add_executable(luax_bind_async_completion_contract tests/contract/luax_bind_async_completion_contract.cpp)
    target_link_libraries(luax_bind_async_completion_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_bind_async_completion_contract)
    lua_configure_runtime_stack(luax_bind_async_completion_contract)
    add_test(NAME luax_bind_async_completion_contract COMMAND $<TARGET_FILE:luax_bind_async_completion_contract>)
    set_tests_properties(luax_bind_async_completion_contract PROPERTIES
        LABELS "luax;bind;bind-403;m6;host;continuation;api-contract;product-link;sanitizer-contract"
        TIMEOUT 20
    )

    add_executable(luax_host_boundary_meter_contract tests/contract/luax_host_boundary_meter_contract.cpp)
    target_link_libraries(luax_host_boundary_meter_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_host_boundary_meter_contract)
    lua_configure_runtime_stack(luax_host_boundary_meter_contract)
    add_test(NAME luax_host_boundary_meter_contract COMMAND $<TARGET_FILE:luax_host_boundary_meter_contract>)
    set_tests_properties(luax_host_boundary_meter_contract PROPERTIES
        LABELS "luax;bind;bind-200;lux-406;host;memory;api-contract;sanitizer-contract"
    )

    add_executable(luax_bind_class_contract tests/contract/luax_bind_class_contract.cpp)
    target_link_libraries(luax_bind_class_contract PRIVATE Luax::Bind Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_bind_class_contract)
    lua_configure_runtime_stack(luax_bind_class_contract)
    add_test(NAME luax_bind_class_contract COMMAND $<TARGET_FILE:luax_bind_class_contract>)
    set_tests_properties(luax_bind_class_contract PROPERTIES
        LABELS "luax;bind;bind-300;host;userdata;api-contract;sanitizer-contract"
    )

    add_executable(luax_m2_boundary_matrix tests/contract/luax_m2_boundary_matrix.cpp)
    target_link_libraries(luax_m2_boundary_matrix PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_m2_boundary_matrix)
    lua_configure_runtime_stack(luax_m2_boundary_matrix)
    add_test(NAME luax_m2_boundary_matrix COMMAND $<TARGET_FILE:luax_m2_boundary_matrix>)
    set_tests_properties(luax_m2_boundary_matrix PROPERTIES LABELS "luax;m2;numeric;sanitizer-contract")

    add_executable(luax_host_function_contract tests/contract/luax_host_function_contract.cpp)
    target_link_libraries(luax_host_function_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_host_function_contract)
    lua_configure_runtime_stack(luax_host_function_contract)
    add_test(NAME luax_host_function_contract COMMAND $<TARGET_FILE:luax_host_function_contract>)
    set_tests_properties(luax_host_function_contract PROPERTIES LABELS "luax;m3;host;api-contract")

    add_executable(luax_host_namespace_contract tests/contract/luax_host_namespace_contract.cpp)
    target_link_libraries(luax_host_namespace_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_host_namespace_contract)
    lua_configure_runtime_stack(luax_host_namespace_contract)
    add_test(NAME luax_host_namespace_contract COMMAND $<TARGET_FILE:luax_host_namespace_contract>)
    set_tests_properties(luax_host_namespace_contract PROPERTIES LABELS "luax;m7;host;namespace;api-contract")

    add_executable(luax_structured_continuation_contract
        tests/contract/luax_structured_continuation_contract.cpp
    )
    target_link_libraries(luax_structured_continuation_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_structured_continuation_contract)
    lua_configure_runtime_stack(luax_structured_continuation_contract)
    add_test(NAME luax_structured_continuation_contract
        COMMAND $<TARGET_FILE:luax_structured_continuation_contract>
    )
    set_tests_properties(luax_structured_continuation_contract PROPERTIES
        LABELS "luax;m6;lux-600;lux-601;lux-602;host;continuation;api-contract;sanitizer-contract"
        TIMEOUT 20
    )

    add_executable(luax_continuation_terminal_contract
        tests/contract/luax_continuation_terminal_contract.cpp
    )
    target_link_libraries(luax_continuation_terminal_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_continuation_terminal_contract)
    lua_configure_runtime_stack(luax_continuation_terminal_contract)
    add_test(NAME luax_continuation_terminal_contract
        COMMAND $<TARGET_FILE:luax_continuation_terminal_contract>
    )
    set_tests_properties(luax_continuation_terminal_contract PROPERTIES
        LABELS "luax;m6;lux-603;host;continuation;api-contract;sanitizer-contract"
        TIMEOUT 20
    )

    add_executable(luax_continuation_budget_contract
        tests/contract/luax_continuation_budget_contract.cpp
    )
    target_link_libraries(luax_continuation_budget_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_continuation_budget_contract)
    lua_configure_runtime_stack(luax_continuation_budget_contract)
    add_test(NAME luax_continuation_budget_contract
        COMMAND $<TARGET_FILE:luax_continuation_budget_contract>
    )
    set_tests_properties(luax_continuation_budget_contract PROPERTIES
        LABELS "luax;m6;lux-604;host;continuation;api-contract;sanitizer-contract"
        TIMEOUT 20
    )

    add_executable(luax_continuation_race_contract
        tests/contract/luax_continuation_race_contract.cpp
    )
    target_link_libraries(luax_continuation_race_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_continuation_race_contract)
    lua_configure_runtime_stack(luax_continuation_race_contract)
    add_test(NAME luax_continuation_race_contract
        COMMAND $<TARGET_FILE:luax_continuation_race_contract>
    )
    set_tests_properties(luax_continuation_race_contract PROPERTIES
        LABELS "luax;m6;lux-605;host;continuation;cancellation;race;api-contract;sanitizer-contract"
        TIMEOUT 60
    )

    add_executable(luax_typed_integer_stdlib_contract tests/contract/luax_typed_integer_stdlib_contract.cpp)
    target_link_libraries(luax_typed_integer_stdlib_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_typed_integer_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_integer_stdlib_contract)
    add_test(NAME luax_typed_integer_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_integer_stdlib_contract>)
    set_tests_properties(luax_typed_integer_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_bit32_stdlib_contract tests/contract/luax_typed_bit32_stdlib_contract.cpp)
    target_link_libraries(luax_typed_bit32_stdlib_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_typed_bit32_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_bit32_stdlib_contract)
    add_test(NAME luax_typed_bit32_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_bit32_stdlib_contract>)
    set_tests_properties(luax_typed_bit32_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_base_core_contract tests/contract/luax_typed_base_core_contract.cpp)
    target_link_libraries(luax_typed_base_core_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_typed_base_core_contract)
    lua_configure_runtime_stack(luax_typed_base_core_contract)
    add_test(NAME luax_typed_base_core_contract COMMAND $<TARGET_FILE:luax_typed_base_core_contract>)
    set_tests_properties(luax_typed_base_core_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_math_stdlib_contract tests/contract/luax_typed_math_stdlib_contract.cpp)
    target_link_libraries(luax_typed_math_stdlib_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_typed_math_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_math_stdlib_contract)
    add_test(NAME luax_typed_math_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_math_stdlib_contract>)
    set_tests_properties(luax_typed_math_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_string_stdlib_contract tests/contract/luax_typed_string_stdlib_contract.cpp)
    target_link_libraries(luax_typed_string_stdlib_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_typed_string_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_string_stdlib_contract)
    add_test(NAME luax_typed_string_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_string_stdlib_contract>)
    set_tests_properties(luax_typed_string_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_table_stdlib_contract tests/contract/luax_typed_table_stdlib_contract.cpp)
    target_link_libraries(luax_typed_table_stdlib_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_typed_table_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_table_stdlib_contract)
    add_test(NAME luax_typed_table_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_table_stdlib_contract>)
    set_tests_properties(luax_typed_table_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_byte_io_contract tests/contract/luax_typed_byte_io_contract.cpp)
    foreach(contract_source IN ITEMS
            luax_typed_utf8_stdlib_contract.cpp luax_typed_codec_stdlib_contract.cpp
            luax_json_random_stdlib_contract.cpp luax_debug_standard_library_contract.cpp
            luax_standard_services_contract.cpp)
        get_filename_component(contract_name "${contract_source}" NAME_WE)
        add_executable(${contract_name} tests/contract/${contract_source})
        target_link_libraries(${contract_name} PRIVATE Luax::DevelopmentRuntime)
        lua_configure_target_warnings(${contract_name})
        lua_configure_runtime_stack(${contract_name})
        add_test(NAME ${contract_name} COMMAND $<TARGET_FILE:${contract_name}>)
        set_tests_properties(${contract_name} PROPERTIES LABELS "luax;stdlib;api-contract;stdlib-v2" TIMEOUT 60)
    endforeach()
    add_executable(luax_diagnostic_snapshot_contract tests/internal/luax_diagnostic_snapshot_contract.cpp)
    target_include_directories(luax_diagnostic_snapshot_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(luax_diagnostic_snapshot_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_diagnostic_snapshot_contract)
    lua_configure_runtime_stack(luax_diagnostic_snapshot_contract)
    add_test(NAME luax_diagnostic_snapshot_contract COMMAND $<TARGET_FILE:luax_diagnostic_snapshot_contract>)
    set_tests_properties(luax_diagnostic_snapshot_contract PROPERTIES LABELS "luax;stdlib;stdlib-v2" TIMEOUT 30)
    target_link_libraries(luax_typed_byte_io_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_typed_byte_io_contract)
    lua_configure_runtime_stack(luax_typed_byte_io_contract)
    add_test(NAME luax_typed_byte_io_contract COMMAND $<TARGET_FILE:luax_typed_byte_io_contract>)
    set_tests_properties(luax_typed_byte_io_contract PROPERTIES LABELS "luax;m3;byte-io;api-contract")

    add_executable(luax_execution_control_contract tests/contract/luax_execution_control_contract.cpp)
    target_link_libraries(luax_execution_control_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_execution_control_contract)
    lua_configure_runtime_stack(luax_execution_control_contract)
    add_test(NAME luax_execution_control_contract COMMAND $<TARGET_FILE:luax_execution_control_contract>)
    set_tests_properties(luax_execution_control_contract PROPERTIES
        LABELS "luax;m3;execution;observer;cancellation;api-contract;sanitizer-contract"
    )

    add_executable(luax_unified_safepoint_contract tests/contract/luax_unified_safepoint_contract.cpp)
    target_link_libraries(luax_unified_safepoint_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_unified_safepoint_contract)
    lua_configure_runtime_stack(luax_unified_safepoint_contract)
    add_test(NAME luax_unified_safepoint_contract COMMAND $<TARGET_FILE:luax_unified_safepoint_contract>)
    set_tests_properties(luax_unified_safepoint_contract PROPERTIES
        LABELS "luax;m4;lux-404;execution;safepoint;gc;debug;api-contract;sanitizer-contract"
        TIMEOUT 20
    )

    add_executable(luax_m4_failure_race_contract tests/contract/luax_m4_failure_race_contract.cpp)
    target_link_libraries(luax_m4_failure_race_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_m4_failure_race_contract)
    lua_configure_runtime_stack(luax_m4_failure_race_contract)
    add_test(NAME luax_m4_failure_race_contract COMMAND $<TARGET_FILE:luax_m4_failure_race_contract>)
    set_tests_properties(luax_m4_failure_race_contract PROPERTIES
        LABELS "luax;m4;lux-407;execution;cancellation;race;api-contract;sanitizer-contract"
        TIMEOUT 30
    )

    add_executable(luax_sandbox_buffer_contract tests/contract/luax_sandbox_buffer_contract.cpp)
    target_link_libraries(luax_sandbox_buffer_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_sandbox_buffer_contract)
    lua_configure_runtime_stack(luax_sandbox_buffer_contract)
    add_test(NAME luax_sandbox_buffer_contract COMMAND $<TARGET_FILE:luax_sandbox_buffer_contract>)
    set_tests_properties(luax_sandbox_buffer_contract PROPERTIES
        LABELS "luax;m4;lux-405;sandbox;buffer;api-contract;sanitizer-contract"
    )

    add_executable(luax_memory_resource_contract tests/contract/luax_memory_resource_contract.cpp)
    target_link_libraries(luax_memory_resource_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_memory_resource_contract)
    lua_configure_runtime_stack(luax_memory_resource_contract)
    add_test(NAME luax_memory_resource_contract COMMAND $<TARGET_FILE:luax_memory_resource_contract>)
    set_tests_properties(luax_memory_resource_contract PROPERTIES
        LABELS "luax;m3;m4;lux-407;memory;allocator;oom;api-contract;sanitizer-contract"
    )

    add_executable(luax_resource_metrics_contract tests/contract/luax_resource_metrics_contract.cpp)
    target_link_libraries(luax_resource_metrics_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_resource_metrics_contract)
    lua_configure_runtime_stack(luax_resource_metrics_contract)
    add_test(NAME luax_resource_metrics_contract COMMAND $<TARGET_FILE:luax_resource_metrics_contract>)
    set_tests_properties(luax_resource_metrics_contract PROPERTIES
        LABELS "luax;m4;lux-403;memory;gc;metrics;api-contract;sanitizer-contract"
    )

    add_executable(luax_hierarchical_memory_contract tests/internal/luax_hierarchical_memory_contract.cpp)
    target_link_libraries(luax_hierarchical_memory_contract PRIVATE Luax::DevelopmentRuntime)
    target_include_directories(luax_hierarchical_memory_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

    add_executable(luax_tagged_userdata_contract tests/internal/luax_tagged_userdata_contract.cpp)
    target_link_libraries(luax_tagged_userdata_contract PRIVATE Luax::VM)
    target_include_directories(luax_tagged_userdata_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_tagged_userdata_contract)
    add_test(NAME luax_tagged_userdata_contract COMMAND $<TARGET_FILE:luax_tagged_userdata_contract>)
    set_tests_properties(luax_tagged_userdata_contract PROPERTIES
        LABELS "luax;m4;lux-405;userdata;gc;architecture-contract;sanitizer-contract"
    )
    lua_configure_target_warnings(luax_hierarchical_memory_contract)
    lua_configure_runtime_stack(luax_hierarchical_memory_contract)
    add_test(NAME luax_hierarchical_memory_contract COMMAND $<TARGET_FILE:luax_hierarchical_memory_contract>)
    set_tests_properties(luax_hierarchical_memory_contract PROPERTIES
        LABELS "luax;m4;memory;allocator;sanitizer-contract"
    )

    add_executable(luax_domain_owned_allocator_contract tests/internal/luax_domain_owned_allocator_contract.cpp)
    target_link_libraries(luax_domain_owned_allocator_contract PRIVATE Luax::DevelopmentRuntime)
    target_include_directories(luax_domain_owned_allocator_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_domain_owned_allocator_contract)
    lua_configure_runtime_stack(luax_domain_owned_allocator_contract)
    add_test(NAME luax_domain_owned_allocator_contract COMMAND $<TARGET_FILE:luax_domain_owned_allocator_contract>)
    set_tests_properties(luax_domain_owned_allocator_contract PROPERTIES
        LABELS "luax;m4;lux-407;memory;allocator;oom;sanitizer-contract"
    )

    add_executable(luax_string_pool_publish_contract
        tests/internal/luax_string_pool_publish_contract.cpp
    )
    target_link_libraries(luax_string_pool_publish_contract PRIVATE Luax::DevelopmentRuntime)
    target_include_directories(luax_string_pool_publish_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_string_pool_publish_contract)
    lua_configure_runtime_stack(luax_string_pool_publish_contract)
    add_test(NAME luax_string_pool_publish_contract COMMAND $<TARGET_FILE:luax_string_pool_publish_contract>)
    set_tests_properties(luax_string_pool_publish_contract PROPERTIES LABELS "luax;gc;string;regression" TIMEOUT 30)

    add_executable(luax_gc_allocation_transaction_contract
        tests/internal/luax_gc_allocation_transaction_contract.cpp
    )
    target_link_libraries(luax_gc_allocation_transaction_contract PRIVATE Luax::DevelopmentRuntime)
    target_include_directories(luax_gc_allocation_transaction_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_gc_allocation_transaction_contract)
    lua_configure_runtime_stack(luax_gc_allocation_transaction_contract)
    add_test(NAME luax_gc_allocation_transaction_contract
        COMMAND $<TARGET_FILE:luax_gc_allocation_transaction_contract>
    )
    set_tests_properties(luax_gc_allocation_transaction_contract PROPERTIES
        LABELS "luax;m4;lux-407;gc;finalizer;memory;allocator;oom;sanitizer-contract"
    )

    add_executable(luax_bytecode_format_contract tests/internal/luax_bytecode_format_contract.cpp)
    target_link_libraries(luax_bytecode_format_contract PRIVATE Luax::DevelopmentRuntime)
    target_include_directories(luax_bytecode_format_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_bytecode_format_contract)
    lua_configure_runtime_stack(luax_bytecode_format_contract)
    add_test(NAME luax_bytecode_format_contract COMMAND $<TARGET_FILE:luax_bytecode_format_contract>)
    set_tests_properties(luax_bytecode_format_contract PROPERTIES
        LABELS "luax;m5;lux-500;bytecode;integer;buffer;api-contract;sanitizer-contract"
        TIMEOUT 30
    )

    add_executable(luax_vm_compiler_separation_contract
        tests/internal/luax_vm_compiler_separation_contract.cpp
    )
    target_link_libraries(luax_vm_compiler_separation_contract PRIVATE Luax::VM)
    target_include_directories(luax_vm_compiler_separation_contract PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    set(LUAX_VM_COMPILER_SEPARATION_MAP
        ${CMAKE_CURRENT_BINARY_DIR}/luax-vm-compiler-separation.map
    )
    if(MSVC)
        target_link_options(luax_vm_compiler_separation_contract PRIVATE
            "/MAP:${LUAX_VM_COMPILER_SEPARATION_MAP}"
        )
    elseif(APPLE)
        target_link_options(luax_vm_compiler_separation_contract PRIVATE
            "-Wl,-map,${LUAX_VM_COMPILER_SEPARATION_MAP}"
        )
    else()
        target_link_options(luax_vm_compiler_separation_contract PRIVATE
            "-Wl,-Map,${LUAX_VM_COMPILER_SEPARATION_MAP}"
        )
    endif()
    lua_configure_target_warnings(luax_vm_compiler_separation_contract)
    lua_configure_runtime_stack(luax_vm_compiler_separation_contract)
    add_test(NAME luax_vm_compiler_separation_contract
        COMMAND $<TARGET_FILE:luax_vm_compiler_separation_contract>
    )
    set_tests_properties(luax_vm_compiler_separation_contract PROPERTIES
        LABELS "luax;m5;lux-501;vm;bytecode;compiler-separation;api-contract;sanitizer-contract"
        TIMEOUT 30
    )
    add_test(
        NAME luax_m5_vm_compiler_separation_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_vm_compiler_separation.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
            --link-map ${LUAX_VM_COMPILER_SEPARATION_MAP}
    )
    set_tests_properties(luax_m5_vm_compiler_separation_architecture_contract PROPERTIES
        DEPENDS luax_vm_compiler_separation_contract
        LABELS "luax;m5;lux-501;vm;bytecode;compiler-separation;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_executable(luax_bounded_bytecode_verifier_contract
        tests/internal/luax_bounded_bytecode_verifier_contract.cpp
    )
    target_link_libraries(luax_bounded_bytecode_verifier_contract PRIVATE Luax::VM)
    target_include_directories(luax_bounded_bytecode_verifier_contract PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    lua_configure_target_warnings(luax_bounded_bytecode_verifier_contract)
    lua_configure_runtime_stack(luax_bounded_bytecode_verifier_contract)
    add_test(NAME luax_bounded_bytecode_verifier_contract
        COMMAND $<TARGET_FILE:luax_bounded_bytecode_verifier_contract>
    )
    set_tests_properties(luax_bounded_bytecode_verifier_contract PROPERTIES
        LABELS "luax;m5;lux-502;bytecode;verifier;bounds;api-contract;sanitizer-contract"
        TIMEOUT 30
    )
    add_test(
        NAME luax_m5_bounded_bytecode_verifier_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_bounded_bytecode_verifier.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m5_bounded_bytecode_verifier_architecture_contract PROPERTIES
        DEPENDS luax_bounded_bytecode_verifier_contract
        LABELS "luax;m5;lux-502;bytecode;verifier;bounds;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    if(LUA_CPP_BUILD_TOOLS)
        add_test(
            NAME luax_deterministic_bytecode_tools_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/verify_luax_bytecode_tools.py
                --luaxc $<TARGET_FILE:luax_compiler_tool>
                --bytecode $<TARGET_FILE:luax_bytecode_tool>
                --fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/fixtures/luax_cli.lua
        )
        set_tests_properties(luax_deterministic_bytecode_tools_contract PROPERTIES
            LABELS "luax;m5;lux-503;tools;bytecode;determinism;api-contract;sanitizer-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            TIMEOUT 30
        )
        add_test(
            NAME luax_m5_deterministic_bytecode_tools_architecture_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_deterministic_bytecode_tools.py
                --root ${CMAKE_CURRENT_SOURCE_DIR}
        )
        set_tests_properties(luax_m5_deterministic_bytecode_tools_architecture_contract PROPERTIES
            DEPENDS luax_deterministic_bytecode_tools_contract
            LABELS "luax;m5;lux-503;tools;bytecode;determinism;architecture-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
        add_test(
            NAME luax_signed_bundle_tools_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/verify_luax_bundle_tool.py
                --luaxc $<TARGET_FILE:luax_compiler_tool>
                --bundle $<TARGET_FILE:luax_bundle_tool>
                --fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/fixtures/luax_cli.lua
        )
        set_tests_properties(luax_signed_bundle_tools_contract PROPERTIES
            LABELS "luax;m5;lux-505;tools;bundle;signature;determinism;api-contract;sanitizer-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            TIMEOUT 60
        )
        add_test(
            NAME luax_host_api_tooling_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/verify_luax_host_api_tools.py
                --api-gen $<TARGET_FILE:luax_api_gen_tool>
                --lint $<TARGET_FILE:luax_lint_tool>
                --schema ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/fixtures/host_api.luaxapi
                --valid ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/fixtures/host_api_valid.lua
                --invalid ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/fixtures/host_api_invalid.lua
        )
        set_tests_properties(luax_host_api_tooling_contract PROPERTIES
            LABELS "luax;m10;lux-1000;lux-1001;tools;host-api;lint;sanitizer-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            TIMEOUT 30
        )
        add_test(
            NAME luax_m10_host_api_tooling_architecture_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m10_host_api_tooling.py
                --root ${CMAKE_CURRENT_SOURCE_DIR}
        )
        set_tests_properties(luax_m10_host_api_tooling_architecture_contract PROPERTIES
            DEPENDS luax_host_api_tooling_contract
            LABELS "luax;m10;lux-1000;lux-1001;tools;host-api;lint;architecture-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()

    add_executable(luax_bundle_manifest_contract
        tests/contract/luax_bundle_manifest_contract.cpp
    )
    target_link_libraries(luax_bundle_manifest_contract PRIVATE Luax::Bundle)
    lua_configure_target_warnings(luax_bundle_manifest_contract)
    add_test(NAME luax_bundle_manifest_contract
        COMMAND $<TARGET_FILE:luax_bundle_manifest_contract>
    )
    set_tests_properties(luax_bundle_manifest_contract PROPERTIES
        LABELS "luax;m5;lux-504;bundle;manifest;compatibility;api-contract;sanitizer-contract"
        TIMEOUT 30
    )
    add_executable(luax_ed25519_bundle_contract
        tests/internal/luax_ed25519_bundle_contract.cpp
    )
    target_link_libraries(luax_ed25519_bundle_contract PRIVATE Luax::Bundle)
    target_include_directories(luax_ed25519_bundle_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_ed25519_bundle_contract)
    add_test(NAME luax_ed25519_bundle_contract COMMAND $<TARGET_FILE:luax_ed25519_bundle_contract>)
    set_tests_properties(luax_ed25519_bundle_contract PROPERTIES
        LABELS "luax;m5;lux-505;bundle;signature;ed25519;api-contract;sanitizer-contract"
        TIMEOUT 30
    )
    add_executable(luax_production_bundle_contract
        tests/internal/luax_production_bundle_contract.cpp
    )
    target_link_libraries(luax_production_bundle_contract
        PRIVATE Luax::Runtime Luax::VM Luax::Host Luax::Bundle
    )
    target_include_directories(luax_production_bundle_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set(LUAX_PRODUCTION_BUNDLE_MAP
        ${CMAKE_CURRENT_BINARY_DIR}/luax-production-bundle.map
    )
    if(MSVC)
        target_link_options(luax_production_bundle_contract PRIVATE
            "/MAP:${LUAX_PRODUCTION_BUNDLE_MAP}"
        )
    elseif(APPLE)
        target_link_options(luax_production_bundle_contract PRIVATE
            "-Wl,-map,${LUAX_PRODUCTION_BUNDLE_MAP}"
        )
    else()
        target_link_options(luax_production_bundle_contract PRIVATE
            "-Wl,-Map,${LUAX_PRODUCTION_BUNDLE_MAP}"
        )
    endif()
    lua_configure_target_warnings(luax_production_bundle_contract)
    lua_configure_runtime_stack(luax_production_bundle_contract)
    add_test(NAME luax_production_bundle_contract
        COMMAND $<TARGET_FILE:luax_production_bundle_contract>
    )
    set_tests_properties(luax_production_bundle_contract PROPERTIES
        LABELS "luax;m5;lux-506;runtime;bundle;signature;compatibility;compiler-separation;api-contract;sanitizer-contract"
        TIMEOUT 30
    )
    add_executable(luax_bundle_loader_hardening_contract
        tests/internal/luax_bundle_loader_hardening_contract.cpp
    )
    target_link_libraries(luax_bundle_loader_hardening_contract
        PRIVATE Luax::Runtime Luax::VM Luax::Host Luax::Bundle
    )
    target_include_directories(luax_bundle_loader_hardening_contract PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_bundle_loader_hardening_contract)
    lua_configure_runtime_stack(luax_bundle_loader_hardening_contract)
    add_test(NAME luax_bundle_loader_hardening_contract
        COMMAND $<TARGET_FILE:luax_bundle_loader_hardening_contract>
    )
    set_tests_properties(luax_bundle_loader_hardening_contract PROPERTIES
        LABELS "luax;m5;lux-507;runtime;bundle;mutation;fuzz;bounds;api-contract;sanitizer-contract"
        TIMEOUT 60
    )
    add_test(
        NAME luax_m5_bundle_loader_hardening_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_bundle_loader_hardening.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m5_bundle_loader_hardening_architecture_contract PROPERTIES
        DEPENDS luax_bundle_loader_hardening_contract
        LABELS "luax;m5;lux-507;runtime;bundle;mutation;fuzz;bounds;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )
    add_test(
        NAME luax_m5_production_bundle_runtime_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_production_bundle_runtime.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
            --link-map ${LUAX_PRODUCTION_BUNDLE_MAP}
    )
    set_tests_properties(luax_m5_production_bundle_runtime_architecture_contract PROPERTIES
        DEPENDS luax_production_bundle_contract
        LABELS "luax;m5;lux-506;runtime;bundle;compiler-separation;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )
    if(LUA_CPP_BUILD_TOOLS)
        add_test(
            NAME luax_m5_signed_bundle_tools_architecture_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_signed_bundle_tools.py
                --root ${CMAKE_CURRENT_SOURCE_DIR}
        )
        set_tests_properties(luax_m5_signed_bundle_tools_architecture_contract PROPERTIES
            DEPENDS "luax_signed_bundle_tools_contract;luax_ed25519_bundle_contract"
            LABELS "luax;m5;lux-505;bundle;signature;tools;architecture-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()
    add_test(
        NAME luax_m5_bundle_manifest_architecture_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_bundle_manifest.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(luax_m5_bundle_manifest_architecture_contract PROPERTIES
        DEPENDS luax_bundle_manifest_contract
        LABELS "luax;m5;lux-504;bundle;manifest;compatibility;architecture-contract"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_executable(luax_language_semantics_contract tests/contract/luax_language_semantics_contract.cpp)
    target_link_libraries(luax_language_semantics_contract PRIVATE Luax::DevelopmentRuntime)
    lua_configure_target_warnings(luax_language_semantics_contract)
    lua_configure_runtime_stack(luax_language_semantics_contract)
    add_test(NAME luax_language_semantics_contract COMMAND $<TARGET_FILE:luax_language_semantics_contract>)
    set_tests_properties(luax_language_semantics_contract PROPERTIES
        LABELS "luax;m3;language-semantics;compatibility;sanitizer-contract"
    )

    if(LUA_CPP_BUILD_TOOLS)
        add_test(
            NAME luax_cli_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/verify_luax_cli.py
                --cli $<TARGET_FILE:luax_cli>
                --fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/fixtures/luax_cli.lua
        )
        set_tests_properties(luax_cli_contract PROPERTIES
            LABELS "luax;m1;m2;cli;api-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )

        add_test(
            NAME luax_product_symbol_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_luax_product_symbols.py
                --artifact common=$<TARGET_FILE:luax_common>
                --artifact ast=$<TARGET_FILE:luax_ast>
                --artifact bytecode=$<TARGET_FILE:luax_bytecode>
                --artifact bundle=$<TARGET_FILE:luax_bundle>
                --artifact vm=$<TARGET_FILE:luax_vm>
                --artifact compiler=$<TARGET_FILE:luax_compiler>
                --artifact host=$<TARGET_FILE:luax_host>
                --artifact runtime=$<TARGET_FILE:luax_runtime>
                --artifact development-runtime=$<TARGET_FILE:luax_development_runtime>
                --artifact bind=$<TARGET_FILE:luax_bind_surface_contract>
                --artifact bind-traits=$<TARGET_FILE:luax_bind_function_traits_contract>
                --artifact bind-codec=$<TARGET_FILE:luax_bind_value_codec_contract>
                --artifact bind-function=$<TARGET_FILE:luax_bind_function_contract>
                --artifact bind-overload=$<TARGET_FILE:luax_bind_overload_contract>
                --artifact bind-class=$<TARGET_FILE:luax_bind_class_contract>
                --artifact bind-async=$<TARGET_FILE:luax_bind_async_return_contract>
                --artifact bind-completion=$<TARGET_FILE:luax_bind_async_completion_contract>
                --artifact metrics=$<TARGET_FILE:luax_resource_metrics_contract>
                --artifact safepoint=$<TARGET_FILE:luax_unified_safepoint_contract>
                --artifact cli=$<TARGET_FILE:luax_cli>
                --artifact luaxc=$<TARGET_FILE:luax_compiler_tool>
                --artifact bytecode-tool=$<TARGET_FILE:luax_bytecode_tool>
                --artifact bundle-tool=$<TARGET_FILE:luax_bundle_tool>
                --artifact api-gen-tool=$<TARGET_FILE:luax_api_gen_tool>
                --artifact lint-tool=$<TARGET_FILE:luax_lint_tool>
                --artifact embedding=$<TARGET_FILE:luax_cpp_embedding_example>
                --tool ${_luax_symbol_tool}
                --format ${_luax_symbol_format}
        )
        set_tests_properties(luax_product_symbol_contract PROPERTIES
            LABELS "luax;m1;m3;api-contract;product-link;architecture-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()

    add_test(
        NAME cmake_package_consumer
        COMMAND ${CMAKE_COMMAND}
            -DPROJECT_BUILD_DIR=${CMAKE_CURRENT_BINARY_DIR}
            -DPROJECT_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -DTEST_CONFIGURATION=$<CONFIG>
            -DEXPECT_LUAX_CLI=${LUA_CPP_BUILD_TOOLS}
            -DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}
            -DLUAX_SYMBOL_TOOL=${_luax_symbol_tool}
            -DLUAX_SYMBOL_FORMAT=${_luax_symbol_format}
            -DLUAX_CONSUMER_SANITIZER=${LUA_CPP_SANITIZER}
            -DLUAX_CONSUMER_COVERAGE=${LUA_CPP_ENABLE_COVERAGE}
            -DLUAX_CONSUMER_CXX_COMPILER=${CMAKE_CXX_COMPILER}
            -DLUAX_EXPECTED_SOURCE_REVISION=${LUAX_PACKAGE_SOURCE_REVISION_RESOLVED}
            -DLUAX_EXPECTED_RELEASE_TAG=${LUAX_PACKAGE_RELEASE_TAG}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/packaging/verify_package.cmake
    )
    set_tests_properties(cmake_package_consumer PROPERTIES
        LABELS "api-contract;package"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        TIMEOUT 180
    )
    if(LUA_CPP_ENABLE_COVERAGE)
        # The consumer rebuilds the installed static SDK in a separate binary.
        # Keep its duplicate profile records out of the product-object merge.
        set_property(TEST cmake_package_consumer APPEND PROPERTY ENVIRONMENT
            "LLVM_PROFILE_FILE=${CMAKE_CURRENT_BINARY_DIR}/package-test/consumer-%p.profraw"
        )
    endif()

    add_test(
        NAME test_binary_sha_checker_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_check_test_binary_sha.py
    )
    set_tests_properties(test_binary_sha_checker_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME test_build_sha_resolution_contract
        COMMAND ${CMAKE_COMMAND}
            "-DLUA_CPP_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/test_resolve_test_build_git_sha.cmake
    )
    set_tests_properties(test_build_sha_resolution_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME build_provenance_cmake_contract
        COMMAND ${CMAKE_COMMAND}
            "-DLUA_CPP_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "-DLUA_CPP_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            "-DLUA_CPP_PROVENANCE_FILE=${LUA_CPP_BUILD_PROVENANCE_FILE}"
            "-DLUA_CPP_GIT_EXECUTABLE=${GIT_EXECUTABLE}"
            "-DLUA_CPP_EXPECTED_SYSTEM_NAME=${CMAKE_SYSTEM_NAME}"
            "-DLUA_CPP_EXPECTED_SYSTEM_PROCESSOR=${CMAKE_SYSTEM_PROCESSOR}"
            "-DLUA_CPP_EXPECTED_POINTER_SIZE=${CMAKE_SIZEOF_VOID_P}"
            "-DLUA_CPP_EXPECTED_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/test_build_provenance.cmake
    )
    set_tests_properties(build_provenance_cmake_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME coverage_threshold_policy_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_coverage_thresholds.py
    )
    set_tests_properties(coverage_threshold_policy_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME sbom_generator_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_generate_sbom.py
    )
    set_tests_properties(sbom_generator_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME release_artifact_validator_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_validate_release_artifacts.py
    )
    set_tests_properties(release_artifact_validator_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME platform_baseline_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_platform_baseline.py
    )
    set_tests_properties(platform_baseline_contract PROPERTIES
        LABELS "quality-contract;package"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME release_package_consumer_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_release_package_consumer.py
    )
    set_tests_properties(release_package_consumer_contract PROPERTIES
        LABELS "quality-contract;package"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME release_evidence_verifier_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_release_evidence.py
    )
    set_tests_properties(release_evidence_verifier_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME yangame_integration_evidence_verifier_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_yangame_integration_evidence.py
    )
    set_tests_properties(yangame_integration_evidence_verifier_contract PROPERTIES
        LABELS "quality-contract;integration;m7;m8;m9"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME yangame_performance_evidence_verifier_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_yangame_performance_evidence.py
    )
    set_tests_properties(yangame_performance_evidence_verifier_contract PROPERTIES
        LABELS "quality-contract;integration;m10;performance"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME yangame_endurance_evidence_verifier_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_yangame_endurance_evidence.py
    )
    set_tests_properties(yangame_endurance_evidence_verifier_contract PROPERTIES
        LABELS "quality-contract;integration;m10;endurance"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME rc_observation_evidence_verifier_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_rc_observation_evidence.py
    )
    set_tests_properties(rc_observation_evidence_verifier_contract PROPERTIES
        LABELS "quality-contract;integration;release;observation"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME release_governance_verifier_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_release_governance.py
    )
    set_tests_properties(release_governance_verifier_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME source_readiness_evidence_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_source_readiness_evidence.py
    )
    set_tests_properties(source_readiness_evidence_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME release_body_consumer_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_build_release_body.py
    )
    set_tests_properties(release_body_consumer_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME release_tag_identity_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_release_tag.py
    )
    set_tests_properties(release_tag_identity_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME workflow_evidence_writer_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_write_workflow_evidence.py
    )
    set_tests_properties(workflow_evidence_writer_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME required_equivalent_ci_verifier_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_required_equivalent_ci.py
    )
    set_tests_properties(required_equivalent_ci_verifier_contract PROPERTIES
        LABELS "quality-contract;governance;release"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME clang_tidy_diff_filter_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_run_clang_tidy.py
    )
    set_tests_properties(clang_tidy_diff_filter_contract PROPERTIES
        LABELS "quality-contract;lint"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME documentation_consistency_unit_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_documentation_consistency.py
    )
    set_tests_properties(documentation_consistency_unit_contract PROPERTIES
        LABELS "quality-contract;documentation"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME documentation_consistency_verifier_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_documentation_consistency.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
            --build-dir ${CMAKE_CURRENT_BINARY_DIR}
    )
    set_tests_properties(documentation_consistency_verifier_contract PROPERTIES
        DEPENDS documentation_consistency_unit_contract
        LABELS "quality-contract;documentation;package"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME lua51_conformance_verifier_unit_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_lua51_conformance.py
    )
    set_tests_properties(lua51_conformance_verifier_unit_contract PROPERTIES
        LABELS "quality-contract;documentation;compatibility"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME cost_model_identity_verifier_unit_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_cost_model_identity.py
    )
    set_tests_properties(cost_model_identity_verifier_unit_contract PROPERTIES
        LABELS "quality-contract;documentation;compatibility;cost-model"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
    )

    add_test(
        NAME cost_model_identity_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_cost_model_identity.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(cost_model_identity_contract PROPERTIES
        DEPENDS cost_model_identity_verifier_unit_contract
        LABELS "quality-contract;documentation;compatibility;cost-model"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME lua51_conformance_declaration_contract
        COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_lua51_conformance.py
            --root ${CMAKE_CURRENT_SOURCE_DIR}
    )
    set_tests_properties(lua51_conformance_declaration_contract PROPERTIES
        DEPENDS "luax_language_semantics_contract;lua51_conformance_verifier_unit_contract;cost_model_identity_contract"
        LABELS "quality-contract;documentation;compatibility;language-semantics"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    find_program(LUA_CPP_POWERSHELL_EXECUTABLE NAMES pwsh powershell)
    if(LUA_CPP_POWERSHELL_EXECUTABLE)
        set(LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS -NoProfile -NonInteractive)
        if(WIN32)
            list(APPEND LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS -ExecutionPolicy Bypass)
        endif()

        add_test(
            NAME test_binary_sha_contract
            COMMAND ${LUA_CPP_POWERSHELL_EXECUTABLE}
                ${LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS}
                -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_test_binary_sha.ps1
        )
        set_tests_properties(test_binary_sha_contract PROPERTIES
            LABELS quality-contract
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )

        add_test(
            NAME test_signal_integrity_check
            COMMAND ${LUA_CPP_POWERSHELL_EXECUTABLE}
                ${LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS}
                -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_test_signal_integrity.ps1
        )
        set_tests_properties(test_signal_integrity_check PROPERTIES
            LABELS quality-contract
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )

        add_test(
            NAME test_signal_integrity_contract
            COMMAND ${LUA_CPP_POWERSHELL_EXECUTABLE}
                ${LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS}
                -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_test_signal_integrity.ps1
        )
        set_tests_properties(test_signal_integrity_contract PROPERTIES
            LABELS quality-contract
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )

        add_test(
            NAME visual_studio_environment_contract
            COMMAND ${LUA_CPP_POWERSHELL_EXECUTABLE}
                ${LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS}
                -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_visual_studio_environment.ps1
        )
        set_tests_properties(visual_studio_environment_contract PROPERTIES
            LABELS quality-contract
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )

        add_test(
            NAME package_build_provenance_contract
            COMMAND ${LUA_CPP_POWERSHELL_EXECUTABLE}
                ${LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS}
                -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_package_build_provenance.ps1
        )
        set_tests_properties(package_build_provenance_contract PROPERTIES
            LABELS quality-contract
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            TIMEOUT 120
        )

        add_test(
            NAME release_identity_contract
            COMMAND ${LUA_CPP_POWERSHELL_EXECUTABLE}
                ${LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS}
                -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_release_identity.ps1
        )
        set_tests_properties(release_identity_contract PROPERTIES
            LABELS quality-contract
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
        unset(LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS)
    elseif(LUA_CPP_REQUIRE_POWERSHELL_CONTRACTS)
        message(FATAL_ERROR
            "PowerShell-only test contracts are required but neither pwsh nor powershell was found. "
            "Install PowerShell or explicitly configure "
            "-DLUA_CPP_REQUIRE_POWERSHELL_CONTRACTS=OFF."
        )
    else()
        message(STATUS
            "PowerShell was not found; PowerShell-only test contracts are not registered "
            "because LUA_CPP_REQUIRE_POWERSHELL_CONTRACTS=OFF."
        )
    endif()

    if(LUA_CPP_BUILD_TOOLS)
        add_test(NAME example_luax_cpp_embedding COMMAND $<TARGET_FILE:luax_cpp_embedding_example>)
        set_tests_properties(example_luax_cpp_embedding PROPERTIES LABELS "luax;examples")
    endif()
endif()
