cmake_minimum_required(VERSION 3.20)

if(POLICY CMP0184)
    cmake_policy(SET CMP0184 NEW)
endif()

# Luax 是 C++23 产品。过渡期的 YanLua C ABI 已由
# LUX-305 移除，因此仓库构建图中没有 C 语言目标。
project(luax VERSION 0.1.0 LANGUAGES CXX)

# Initialize BUILD_TESTING before any conditional test registration, including P7.
include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/LuaxContractTests.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/LuaxFacadeTargetGraph.cmake")
set(LUAX_FACADE_TARGET_GRAPH
    "${CMAKE_CURRENT_BINARY_DIR}/luax-facade-targets-$<CONFIG>.json"
)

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

# 测试和基准证据必须标明确切的源码提交。在 YanLua 测试框架退役前，
# 保留现有的缓存覆盖参数名。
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
    # 这些目录选项必须在产品目标之前声明，以便
    # libFuzzer 观测完整解析器、VM 和运行时中的覆盖率。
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

# 加入命名空间后的 Monocypher C 源码保留了上游的字节转位
# 表达式；它在 C 中安全，但会触发项目 C++ 的 -Wconversion 警告。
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

# Luax 构建图管理所有参与构建的运行时源码。LUX-305 已移除
# 过渡期 YanLua 整体库及其 C API 使用方。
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

# Bind 是基于类型化 HostFunction 边界的可选纯头文件组件。
# 后续 BIND 阶段只添加模板，不创建第二个运行时组件。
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

# Runtime 是不含编译器的生产接口。DevelopmentRuntime 是
# 显式支持可信源码的变体；两种静态库不能同时链接。
set(LUAX_RUNTIME_SOURCES
    src/luax/hierarchical_memory_resource.cpp
    src/luax/memory_budget_group.cpp
    src/luax/runtime.cpp
    src/luax/runtime_config.cpp
    src/luax/runtime_continuation.cpp
    src/luax/runtime_errors.cpp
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
        # Debug 构建的 VM 分派栈帧更大；从 C 库函数发起的 Lua 回调
        # 可能在触及 Lua 自身的栈保护之前，
        # 就已通过 VM 发生递归。
        target_link_options(${target_name} PRIVATE "/STACK:16777216")
    endif()
endfunction()

# 基准和长时间运行测试使用与工具相同的私有支持库。
# 即使未构建 CLI/工具集，启用测试时也必须提供该库。
if(LUA_CPP_BUILD_TOOLS OR LUA_CPP_BUILD_TESTS)
    add_library(luax_tool_support STATIC src/tools/tool_support.cpp src/tools/catalog_schema.cpp)
    add_library(Luax::ToolSupport ALIAS luax_tool_support)
    luax_configure_component(luax_tool_support ToolSupport)
    target_link_libraries(luax_tool_support PUBLIC Luax::Host)
endif()

if(LUA_CPP_BUILD_TOOLS)
    add_executable(luax_cli src/luax/cli_main.cpp)
    add_executable(Luax::CLI ALIAS luax_cli)
    target_link_libraries(luax_cli PRIVATE Luax::DevelopmentRuntime)
    set_target_properties(luax_cli PROPERTIES OUTPUT_NAME luax)

    add_executable(luax_compiler_tool src/tools/luaxc_main.cpp)
    add_executable(Luax::CompilerTool ALIAS luax_compiler_tool)
    target_link_libraries(luax_compiler_tool PRIVATE luax_tool_support Luax::DevelopmentRuntime)
    target_include_directories(luax_compiler_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(luax_compiler_tool PROPERTIES OUTPUT_NAME luaxc)

    add_executable(luax_bytecode_tool src/tools/luax_bytecode_main.cpp)
    add_executable(Luax::BytecodeTool ALIAS luax_bytecode_tool)
    target_link_libraries(luax_bytecode_tool PRIVATE luax_tool_support Luax::VM)
    target_include_directories(luax_bytecode_tool PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    set_target_properties(luax_bytecode_tool PROPERTIES OUTPUT_NAME luax-bytecode)

    add_executable(luax_bundle_tool src/tools/luax_bundle_main.cpp)
    add_executable(Luax::BundleTool ALIAS luax_bundle_tool)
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

if(BUILD_TESTING AND LUA_CPP_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/CoreContracts.cmake")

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

    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/NegativeCompileContracts.cmake")

    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/ArchitectureContracts.cmake")

    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/RuntimeContracts.cmake")

    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tests/PackagingAndQualityContracts.cmake")

    if(LUA_CPP_BUILD_TOOLS)
        add_test(NAME example_luax_cpp_embedding COMMAND $<TARGET_FILE:luax_cpp_embedding_example>)
        set_tests_properties(example_luax_cpp_embedding PROPERTIES LABELS "luax;examples")
    endif()
endif()

# 在所有子目录和目标处理完毕后，捕获完整的配置目标图。
luax_write_facade_target_graph("${LUAX_FACADE_TARGET_GRAPH}")
