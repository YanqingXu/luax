cmake_minimum_required(VERSION 3.20)

if(POLICY CMP0184)
    cmake_policy(SET CMP0184 NEW)
endif()

# Luax is a pre-preview C++23 product. C remains enabled only while the
# imported YanLua C ABI is retained as a differential oracle through M3.
project(luax VERSION 0.1.0 LANGUAGES C CXX)
set(LUA_CPP_ABI_VERSION 0)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(LUA_CPP_BUILD_TOOLS "Build the interpreter and bytecode tools" ON)
option(LUA_CPP_BUILD_TESTS "Build the unit test runner" ON)
option(LUA_CPP_BUILD_BENCHMARKS "Build the runtime benchmark driver" OFF)
option(LUA_CPP_BUILD_FUZZERS "Build libFuzzer security-boundary targets" OFF)
option(LUA_CPP_BUILD_SHARED "Build the transitional YanLua C API shared library" OFF)
option(LUA_CPP_BUILD_DEBUGGER "Build the optional editor-independent debugger core" ON)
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
if(LUA_CPP_BUILD_TESTS OR LUA_CPP_BUILD_BENCHMARKS)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ResolveTestBuildGitSha.cmake")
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

if(LUA_CPP_ENABLE_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "LUA_CPP_ENABLE_COVERAGE requires Clang or AppleClang")
    endif()
    add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
    add_link_options(-fprofile-instr-generate -fcoverage-mapping)
endif()

if(LUA_CPP_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "LUA_CPP_BUILD_FUZZERS requires Clang or AppleClang")
    endif()
    if(LUA_CPP_SANITIZER STREQUAL "thread")
        message(FATAL_ERROR "libFuzzer's address/undefined instrumentation is incompatible with TSan")
    endif()
    add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
endif()

function(lua_configure_target_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /permissive- /utf-8 /FS)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
    endif()
endfunction()

set(LUAX_COMMON_SOURCES
    src/io/dynamic_buffer.cpp
    src/io/file_loader.cpp
    src/io/input_stream.cpp
)

set(LUAX_AST_SOURCES
    src/compiler/ast.cpp
)

set(LUAX_BYTECODE_SOURCES
    src/compiler/opcode.cpp
)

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
    src/vm/state/lua_state.cpp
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
    src/runtime/native_module_registry.cpp
    src/stdlib/base_library.cpp
    src/stdlib/bit32_library.cpp
    src/stdlib/integer_library.cpp
    src/stdlib/math_library.cpp
    src/stdlib/native_call.cpp
    src/stdlib/standard_library.cpp
    src/stdlib/string_library.cpp
    src/stdlib/table_library.cpp
)

set(LUA_LEGACY_HOST_SOURCES
    src/api/lapi.cpp
    src/api/lauxlib.cpp
    src/lib/baselib.cpp
    src/lib/bitlib.cpp
    src/lib/coroutinelib.cpp
    src/lib/debuglib.cpp
    src/lib/packagelib.cpp
    src/lib/iolib.cpp
    src/lib/intlib.cpp
    src/lib/lib_catalog.cpp
    src/lib/lib_manager.cpp
    src/lib/lib_registry.cpp
    src/lib/mathlib.cpp
    src/lib/oslib.cpp
    src/lib/stringlib.cpp
    src/lib/tablelib.cpp
    src/lib/testlib.cpp
)

set(LUA_CORE_SOURCES
    ${LUAX_COMMON_SOURCES}
    ${LUAX_AST_SOURCES}
    ${LUAX_BYTECODE_SOURCES}
    ${LUAX_COMPILER_SOURCES}
    ${LUAX_VM_SOURCES}
    ${LUA_LEGACY_HOST_SOURCES}
)

set(LUA_DEBUGGER_SOURCES
    src/debugger/debug_info.cpp
    src/debugger/breakpoint_manager.cpp
    src/debugger/debug_cli.cpp
    src/debugger/debug_runtime.cpp
    src/debugger/remote_protocol.cpp
    src/debugger/remote_messages.cpp
    src/debugger/remote_server.cpp
    src/debugger/remote_transport.cpp
    src/debugger/source_registry.cpp
    src/debugger/stack_inspector.cpp
)
if(LUA_CPP_BUILD_DEBUGGER)
    list(APPEND LUA_CORE_SOURCES ${LUA_DEBUGGER_SOURCES})
endif()

set(LUA_REPL_SOURCES
    src/repl.cpp
    src/repl/repl_comp.cpp
    src/repl/repl_ctx.cpp
    src/repl/repl_exe.cpp
    src/repl/repl_hist.cpp
    src/repl/repl_meta.cpp
    src/repl/repl_prompt.cpp
    src/repl/repl_sig.cpp
)

set(LUA_TEST_SOURCES
    src/app/app_options.cpp
    src/bytecode/bytecode_printer.cpp
    ${LUA_REPL_SOURCES}
    tests/unit/framework/test_framework.cpp
    tests/unit/framework/test_runner.cpp
    tests/unit/app/test_app_options.cpp
    tests/unit/app/test_repl_commands.cpp
    tests/unit/api/test_lua_c_api.cpp
    tests/unit/bytecode/test_bytecode_printer.cpp
    tests/unit/compiler/test_ast_visitor.cpp
    tests/unit/compiler/test_indexed_access.cpp
    tests/unit/compiler/test_lexer_lookahead.cpp
    tests/unit/compiler/test_lexer_number.cpp
    tests/unit/compiler/test_method_call.cpp
    tests/unit/compiler/test_parser_boundaries.cpp
    tests/unit/compiler/test_parser_error_recovery.cpp
    tests/unit/compiler/test_parser_memory_pool.cpp
    tests/unit/compiler/test_parser_recursion.cpp
    tests/unit/compiler/test_storevar.cpp
    tests/unit/compiler/test_lvalue_pipeline.cpp
    tests/unit/compiler/test_value_pipeline.cpp
    tests/unit/compiler/test_syntax_sugar.cpp
    tests/unit/compiler/test_binary_unary_expr.cpp
    tests/unit/compiler/test_codegen_characterization.cpp
    tests/unit/compiler/test_codegen_conditions.cpp
    tests/unit/compiler/test_codegen_multret.cpp
    tests/unit/compiler/test_call_pipeline.cpp
    tests/unit/compiler/test_symbol_binding.cpp
    tests/unit/compiler/test_codegen_result_types.cpp
    tests/unit/compiler/test_codegen_state.cpp
    tests/unit/compiler/test_jump_patcher.cpp
    tests/unit/compiler/test_scope_manager.cpp
    tests/unit/compiler/test_expression_emitter.cpp
    tests/unit/compiler/test_statement_emitter.cpp
    tests/unit/compiler/test_bytecode_builder.cpp
    tests/unit/compiler/test_function_codegen.cpp
    tests/unit/compiler/test_lua_functions.cpp
    tests/unit/core/test_function.cpp
    tests/unit/core/test_gc_string.cpp
    tests/unit/core/test_table.cpp
    tests/unit/core/test_value.cpp
    tests/unit/gc/test_gc.cpp
    tests/unit/io/test_dynamic_buffer.cpp
    tests/unit/io/test_file_loader.cpp
    tests/unit/io/test_input_stream_file.cpp
    tests/unit/io/test_input_stream_stream.cpp
    tests/unit/io/test_input_stream_string.cpp
    tests/unit/metamethod/test_metamethod_arith.cpp
    tests/unit/metamethod/test_metamethod_complete.cpp
    tests/unit/stdlib/test_baselib.cpp
    tests/unit/stdlib/test_coroutinelib.cpp
    tests/unit/stdlib/test_debuglib.cpp
    tests/unit/stdlib/test_integerlib.cpp
    tests/unit/stdlib/test_lib_catalog.cpp
    tests/unit/stdlib/test_mathlib.cpp
    tests/unit/stdlib/test_packagelib.cpp
    tests/unit/stdlib/test_oslib.cpp
    tests/unit/stdlib/test_stringlib.cpp
    tests/unit/stdlib/test_tablelib.cpp
    tests/unit/vm/test_function_call.cpp
    tests/unit/vm/test_lua_state_init.cpp
    tests/unit/vm/test_runtime_services.cpp
    tests/unit/vm/test_vm_trace_debug.cpp
    tests/unit/vm/test_vm_dispatch.cpp
    tests/unit/vm/test_vm_internal_boundaries.cpp
    tests/unit/vm/test_vm_core.cpp
    tests/unit/official/test_official_suite.cpp
)

if(LUA_CPP_BUILD_DEBUGGER)
    list(APPEND LUA_TEST_SOURCES
        tests/unit/debugger/test_breakpoints.cpp
        tests/unit/debugger/test_debug_cli.cpp
        tests/unit/debugger/test_debug_info.cpp
        tests/unit/debugger/test_debug_runtime.cpp
        tests/unit/debugger/test_debug_types.cpp
        tests/unit/debugger/test_remote_protocol.cpp
        tests/unit/debugger/test_stack_inspector.cpp
    )
endif()

add_library(lua_core STATIC ${LUA_CORE_SOURCES})
add_library(LuaCpp::Lua ALIAS lua_core)
add_library(Luax::YanLuaBaseline ALIAS lua_core)
target_compile_definitions(lua_core PUBLIC
    LUA_CPP_ENABLE_DEBUGGER=$<BOOL:${LUA_CPP_BUILD_DEBUGGER}>
    LUA_CPP_LEGACY_C_ABI=1
)
target_include_directories(lua_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
if(LUA_CPP_SANITIZER)
    # Static-library consumers must link the same sanitizer runtime that
    # instrumented lua_core. Keep this requirement on the exported target.
    target_link_options(lua_core INTERFACE -fsanitize=${LUA_CPP_SANITIZER})
endif()
if(LUA_CPP_ENABLE_COVERAGE)
    target_link_options(lua_core INTERFACE -fprofile-instr-generate -fcoverage-mapping)
endif()
set_target_properties(lua_core PROPERTIES EXPORT_NAME Lua)
if(CMAKE_DL_LIBS)
    target_link_libraries(lua_core PUBLIC ${CMAKE_DL_LIBS})
endif()

lua_configure_target_warnings(lua_core)

# The Luax product graph deliberately recompiles the selected YanLua sources
# into debugger-free components. The transitional lua_core monolith remains
# available to compatibility tests, but it is not in the Luax product link
# closure and is not loaded by the Luax package configuration.
function(luax_configure_component target_name export_name)
    target_compile_features(${target_name} PUBLIC cxx_std_23)
    target_compile_definitions(${target_name} PRIVATE
        LUA_CPP_ENABLE_DEBUGGER=0
        LUA_CPP_LEGACY_C_ABI=0
    )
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

add_library(luax_vm STATIC ${LUAX_VM_SOURCES})
add_library(Luax::VM ALIAS luax_vm)
luax_configure_component(luax_vm VM)
target_link_libraries(luax_vm PRIVATE luax_common luax_bytecode)
if(CMAKE_DL_LIBS)
    target_link_libraries(luax_vm PRIVATE ${CMAKE_DL_LIBS})
endif()

add_library(luax_compiler STATIC ${LUAX_COMPILER_SOURCES})
add_library(Luax::Compiler ALIAS luax_compiler)
luax_configure_component(luax_compiler Compiler)
target_link_libraries(luax_compiler PRIVATE luax_common luax_ast luax_bytecode luax_vm)

add_library(luax_host STATIC src/luax/host.cpp)
add_library(Luax::Host ALIAS luax_host)
luax_configure_component(luax_host Host)
target_include_directories(luax_host
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(luax_host PUBLIC luax_common)
target_link_libraries(luax_vm PRIVATE luax_host)

# Runtime is the public C++ façade. Source compilation is a private development
# dependency for M1; M5 will move it out of the production runtime package.
add_library(luax_runtime STATIC src/luax/runtime.cpp)
add_library(Luax::Runtime ALIAS luax_runtime)
target_link_libraries(luax_runtime PUBLIC luax_host PRIVATE luax_compiler)
target_compile_features(luax_runtime PUBLIC cxx_std_23)
target_compile_definitions(luax_runtime PRIVATE
    LUA_CPP_ENABLE_DEBUGGER=0
    LUA_CPP_LEGACY_C_ABI=0
)
target_include_directories(luax_runtime
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)
set_target_properties(luax_runtime PROPERTIES EXPORT_NAME Runtime)
lua_configure_target_warnings(luax_runtime)

if(LUA_CPP_BUILD_SHARED)
    # Keep the public C ABI available as a production target, independent of
    # the test tree. The export manifests are also checked by the API contract.
    add_library(lua_public_api_shared SHARED ${LUA_CORE_SOURCES})
    add_library(LuaCpp::Shared ALIAS lua_public_api_shared)
    target_compile_definitions(lua_public_api_shared PUBLIC
        LUA_CPP_ENABLE_DEBUGGER=$<BOOL:${LUA_CPP_BUILD_DEBUGGER}>
        LUA_CPP_LEGACY_C_ABI=1
    )
    target_include_directories(lua_public_api_shared PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    if(LUA_CPP_SANITIZER)
        target_link_options(lua_public_api_shared INTERFACE -fsanitize=${LUA_CPP_SANITIZER})
    endif()
    if(LUA_CPP_ENABLE_COVERAGE)
        target_link_options(lua_public_api_shared INTERFACE -fprofile-instr-generate -fcoverage-mapping)
    endif()
    if(CMAKE_DL_LIBS)
        target_link_libraries(lua_public_api_shared PRIVATE ${CMAKE_DL_LIBS})
    endif()
    if(WIN32)
        target_sources(lua_public_api_shared PRIVATE tests/compatibility/lua_public_api_exports.def)
    elseif(APPLE)
        # Mach-O prefixes C symbols with an underscore. Derive its export list
        # from the Windows manifest so the API contract has one symbol source.
        file(STRINGS tests/compatibility/lua_public_api_exports.def lua_public_api_export_lines)
        set(lua_public_api_apple_exports "")
        foreach(export_line IN LISTS lua_public_api_export_lines)
            string(STRIP "${export_line}" export_line)
            if(export_line STREQUAL "" OR export_line STREQUAL "EXPORTS")
                continue()
            endif()
            string(REGEX MATCH "^[A-Za-z_][A-Za-z0-9_]*" export_symbol "${export_line}")
            if(export_symbol)
                string(APPEND lua_public_api_apple_exports "_${export_symbol}\n")
            endif()
        endforeach()
        set(lua_public_api_apple_export_file "${CMAKE_CURRENT_BINARY_DIR}/lua_public_api_exports.apple")
        file(WRITE "${lua_public_api_apple_export_file}" "${lua_public_api_apple_exports}")
        target_link_options(lua_public_api_shared PRIVATE
            "SHELL:-Wl,-exported_symbols_list,${lua_public_api_apple_export_file}"
        )
    elseif(UNIX AND NOT APPLE)
        target_link_options(lua_public_api_shared PRIVATE
            "SHELL:-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/tests/compatibility/lua_public_api_exports.map"
        )
    endif()
    set_target_properties(lua_public_api_shared PROPERTIES
        EXPORT_NAME Shared
        OUTPUT_NAME lua_public_api
        VERSION ${PROJECT_VERSION}
        SOVERSION ${LUA_CPP_ABI_VERSION}
    )
    lua_configure_target_warnings(lua_public_api_shared)
endif()

set(lua_cpp_install_targets lua_core)
if(TARGET lua_public_api_shared)
    list(APPEND lua_cpp_install_targets lua_public_api_shared)
endif()

install(TARGETS ${lua_cpp_install_targets}
    EXPORT LuaCppTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES
    src/lua.h
    src/lauxlib.h
    src/lualib.h
    src/lua_runtime.h
    src/lua_cpp_version.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DATADIR}/lua_cpp)

configure_package_config_file(
    cmake/LuaCppConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/LuaCppConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LuaCpp
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/LuaCppConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
)
install(EXPORT LuaCppTargets
    FILE LuaCppTargets.cmake
    NAMESPACE LuaCpp::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LuaCpp
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/LuaCppConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/LuaCppConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LuaCpp
)

install(TARGETS
    luax_common
    luax_ast
    luax_bytecode
    luax_vm
    luax_compiler
    luax_host
    luax_runtime
    EXPORT LuaxTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY include/luax DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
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
    set(LUA_FUZZ_TARGETS undump bytecode_verifier parser stdlib_numeric_arguments)
    if(LUA_CPP_BUILD_DEBUGGER)
        list(APPEND LUA_FUZZ_TARGETS remote_protocol debugger_expression)
    endif()
    foreach(fuzzer_name IN LISTS LUA_FUZZ_TARGETS)
        add_executable(fuzz_${fuzzer_name} tests/fuzz/fuzz_${fuzzer_name}.cpp)
        target_link_libraries(fuzz_${fuzzer_name} PRIVATE lua_core)
        target_include_directories(fuzz_${fuzzer_name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_options(fuzz_${fuzzer_name} PRIVATE -fsanitize=fuzzer,address,undefined)
        lua_configure_target_warnings(fuzz_${fuzzer_name})
    endforeach()
endif()

if(LUA_CPP_BUILD_BENCHMARKS)
    add_executable(lua_runtime_bench benchmarks/runtime_bench.cpp)
    target_link_libraries(lua_runtime_bench PRIVATE lua_core)
    target_include_directories(lua_runtime_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(lua_runtime_bench PRIVATE
        "LUA_RUNTIME_BENCH_BUILD_GIT_SHA=\"${LUA_TEST_BUILD_GIT_SHA_RESOLVED}\""
    )
    lua_configure_target_warnings(lua_runtime_bench)

    if(LUA_CPP_BUILD_DEBUGGER)
        add_executable(lua_debugger_bench benchmarks/debugger_bench.cpp)
        target_link_libraries(lua_debugger_bench PRIVATE lua_core)
        target_include_directories(lua_debugger_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        lua_configure_target_warnings(lua_debugger_bench)
    endif()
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
    add_executable(luax_cli src/luax/cli_main.cpp)
    add_executable(Luax::CLI ALIAS luax_cli)
    target_link_libraries(luax_cli PRIVATE Luax::Runtime)
    set_target_properties(luax_cli PROPERTIES OUTPUT_NAME luax)

    add_executable(lua_app
        src/app/app_options.cpp
        src/bytecode/bytecode_printer.cpp
        src/main.cpp
        ${LUA_REPL_SOURCES}
    )
    target_link_libraries(lua_app PRIVATE lua_core)
    target_include_directories(lua_app PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    add_executable(lua_bytecode
        src/bytecode/bytecode_main.cpp
        src/bytecode/bytecode_printer.cpp
    )

    add_executable(lua_embedding_example examples/embedding.cpp)
    target_link_libraries(lua_embedding_example PRIVATE lua_core)
    target_include_directories(lua_embedding_example PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

    add_executable(luax_cpp_embedding_example examples/luax_embedding.cpp)
    target_link_libraries(luax_cpp_embedding_example PRIVATE Luax::Runtime)

    add_executable(lua_production_worker examples/production_worker.cpp)
    target_link_libraries(lua_production_worker PRIVATE lua_core)
    target_include_directories(lua_production_worker PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

    target_link_libraries(lua_bytecode PRIVATE lua_core)
    target_include_directories(lua_bytecode PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    lua_configure_target_warnings(luax_cli)
    lua_configure_target_warnings(lua_app)
    lua_configure_target_warnings(lua_bytecode)
    lua_configure_target_warnings(lua_embedding_example)
    lua_configure_target_warnings(luax_cpp_embedding_example)
    lua_configure_target_warnings(lua_production_worker)
    lua_configure_runtime_stack(luax_cli)
    lua_configure_runtime_stack(lua_app)
    lua_configure_runtime_stack(lua_bytecode)
    lua_configure_runtime_stack(lua_embedding_example)
    lua_configure_runtime_stack(luax_cpp_embedding_example)
    lua_configure_runtime_stack(lua_production_worker)

    install(TARGETS luax_cli RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

include(CTest)

if(BUILD_TESTING AND LUA_CPP_BUILD_BENCHMARKS)
    add_test(
        NAME runtime_benchmark_contract
        COMMAND $<TARGET_FILE:lua_runtime_bench>
            --profile ci
            --json ${CMAKE_CURRENT_BINARY_DIR}/runtime-bench-ci.json
    )
    set_tests_properties(runtime_benchmark_contract PROPERTIES
        LABELS benchmark
        RUN_SERIAL TRUE
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        TIMEOUT 900
    )

    if(TARGET lua_debugger_bench)
        add_test(
            NAME debugger_benchmark_contract
            COMMAND $<TARGET_FILE:lua_debugger_bench>
                --profile all
                --json ${CMAKE_CURRENT_BINARY_DIR}/debugger-bench.json
        )
        set_tests_properties(debugger_benchmark_contract PROPERTIES
            LABELS "benchmark;debugger"
            RUN_SERIAL TRUE
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
            TIMEOUT 180
        )
    endif()
endif()

if(BUILD_TESTING AND LUA_CPP_BUILD_TESTS)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    if(MSVC)
        get_filename_component(_luax_linker_directory "${CMAKE_LINKER}" DIRECTORY)
        set(_luax_symbol_tool "${_luax_linker_directory}/dumpbin.exe")
        set(_luax_symbol_format dumpbin)
    elseif(CMAKE_NM)
        set(_luax_symbol_tool "${CMAKE_NM}")
        set(_luax_symbol_format nm)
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

    add_executable(luax_runtime_facade_contract tests/contract/luax_runtime_facade.cpp)
    target_link_libraries(luax_runtime_facade_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_runtime_facade_contract)
    lua_configure_runtime_stack(luax_runtime_facade_contract)
    add_test(NAME luax_runtime_facade_contract COMMAND $<TARGET_FILE:luax_runtime_facade_contract>)
    set_tests_properties(luax_runtime_facade_contract PROPERTIES LABELS "luax;m1;m2;api-contract")

    add_executable(luax_m2_boundary_matrix tests/contract/luax_m2_boundary_matrix.cpp)
    target_link_libraries(luax_m2_boundary_matrix PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_m2_boundary_matrix)
    lua_configure_runtime_stack(luax_m2_boundary_matrix)
    add_test(NAME luax_m2_boundary_matrix COMMAND $<TARGET_FILE:luax_m2_boundary_matrix>)
    set_tests_properties(luax_m2_boundary_matrix PROPERTIES LABELS "luax;m2;numeric;sanitizer-contract")

    add_executable(luax_host_function_contract tests/contract/luax_host_function_contract.cpp)
    target_link_libraries(luax_host_function_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_host_function_contract)
    lua_configure_runtime_stack(luax_host_function_contract)
    add_test(NAME luax_host_function_contract COMMAND $<TARGET_FILE:luax_host_function_contract>)
    set_tests_properties(luax_host_function_contract PROPERTIES LABELS "luax;m3;host;api-contract")

    add_executable(luax_typed_integer_stdlib_contract tests/contract/luax_typed_integer_stdlib_contract.cpp)
    target_link_libraries(luax_typed_integer_stdlib_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_typed_integer_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_integer_stdlib_contract)
    add_test(NAME luax_typed_integer_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_integer_stdlib_contract>)
    set_tests_properties(luax_typed_integer_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_bit32_stdlib_contract tests/contract/luax_typed_bit32_stdlib_contract.cpp)
    target_link_libraries(luax_typed_bit32_stdlib_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_typed_bit32_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_bit32_stdlib_contract)
    add_test(NAME luax_typed_bit32_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_bit32_stdlib_contract>)
    set_tests_properties(luax_typed_bit32_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_base_core_contract tests/contract/luax_typed_base_core_contract.cpp)
    target_link_libraries(luax_typed_base_core_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_typed_base_core_contract)
    lua_configure_runtime_stack(luax_typed_base_core_contract)
    add_test(NAME luax_typed_base_core_contract COMMAND $<TARGET_FILE:luax_typed_base_core_contract>)
    set_tests_properties(luax_typed_base_core_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_math_stdlib_contract tests/contract/luax_typed_math_stdlib_contract.cpp)
    target_link_libraries(luax_typed_math_stdlib_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_typed_math_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_math_stdlib_contract)
    add_test(NAME luax_typed_math_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_math_stdlib_contract>)
    set_tests_properties(luax_typed_math_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_string_stdlib_contract tests/contract/luax_typed_string_stdlib_contract.cpp)
    target_link_libraries(luax_typed_string_stdlib_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_typed_string_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_string_stdlib_contract)
    add_test(NAME luax_typed_string_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_string_stdlib_contract>)
    set_tests_properties(luax_typed_string_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_table_stdlib_contract tests/contract/luax_typed_table_stdlib_contract.cpp)
    target_link_libraries(luax_typed_table_stdlib_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_typed_table_stdlib_contract)
    lua_configure_runtime_stack(luax_typed_table_stdlib_contract)
    add_test(NAME luax_typed_table_stdlib_contract COMMAND $<TARGET_FILE:luax_typed_table_stdlib_contract>)
    set_tests_properties(luax_typed_table_stdlib_contract PROPERTIES LABELS "luax;m3;stdlib;api-contract")

    add_executable(luax_typed_byte_io_contract tests/contract/luax_typed_byte_io_contract.cpp)
    target_link_libraries(luax_typed_byte_io_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_typed_byte_io_contract)
    lua_configure_runtime_stack(luax_typed_byte_io_contract)
    add_test(NAME luax_typed_byte_io_contract COMMAND $<TARGET_FILE:luax_typed_byte_io_contract>)
    set_tests_properties(luax_typed_byte_io_contract PROPERTIES LABELS "luax;m3;byte-io;api-contract")

    add_executable(luax_execution_control_contract tests/contract/luax_execution_control_contract.cpp)
    target_link_libraries(luax_execution_control_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_execution_control_contract)
    lua_configure_runtime_stack(luax_execution_control_contract)
    add_test(NAME luax_execution_control_contract COMMAND $<TARGET_FILE:luax_execution_control_contract>)
    set_tests_properties(luax_execution_control_contract PROPERTIES
        LABELS "luax;m3;execution;observer;cancellation;api-contract;sanitizer-contract"
    )

    add_executable(luax_memory_resource_contract tests/contract/luax_memory_resource_contract.cpp)
    target_link_libraries(luax_memory_resource_contract PRIVATE Luax::Runtime)
    lua_configure_target_warnings(luax_memory_resource_contract)
    lua_configure_runtime_stack(luax_memory_resource_contract)
    add_test(NAME luax_memory_resource_contract COMMAND $<TARGET_FILE:luax_memory_resource_contract>)
    set_tests_properties(luax_memory_resource_contract PROPERTIES
        LABELS "luax;m3;memory;allocator;api-contract;sanitizer-contract"
    )

    add_executable(luax_base_core_differential tests/contract/luax_base_core_differential.cpp)
    target_link_libraries(luax_base_core_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_base_core_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_base_core_differential)
    lua_configure_runtime_stack(luax_base_core_differential)
    add_test(NAME luax_base_core_differential COMMAND $<TARGET_FILE:luax_base_core_differential>)
    set_tests_properties(luax_base_core_differential PROPERTIES
        LABELS "luax;m3;stdlib;differential;c-api-differential"
    )

    add_executable(luax_math_differential tests/contract/luax_math_differential.cpp)
    target_link_libraries(luax_math_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_math_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_math_differential)
    lua_configure_runtime_stack(luax_math_differential)
    add_test(NAME luax_math_differential COMMAND $<TARGET_FILE:luax_math_differential>)
    set_tests_properties(luax_math_differential PROPERTIES
        LABELS "luax;m3;stdlib;differential;c-api-differential"
    )

    add_executable(luax_string_differential tests/contract/luax_string_differential.cpp)
    target_link_libraries(luax_string_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_string_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_string_differential)
    lua_configure_runtime_stack(luax_string_differential)
    add_test(NAME luax_string_differential COMMAND $<TARGET_FILE:luax_string_differential>)
    set_tests_properties(luax_string_differential PROPERTIES
        LABELS "luax;m3;stdlib;differential;c-api-differential"
    )

    add_executable(luax_table_differential tests/contract/luax_table_differential.cpp)
    target_link_libraries(luax_table_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_table_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_table_differential)
    lua_configure_runtime_stack(luax_table_differential)
    add_test(NAME luax_table_differential COMMAND $<TARGET_FILE:luax_table_differential>)
    set_tests_properties(luax_table_differential PROPERTIES
        LABELS "luax;m3;stdlib;differential;c-api-differential"
    )

    add_executable(luax_byte_io_differential tests/contract/luax_byte_io_differential.cpp)
    target_link_libraries(luax_byte_io_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_byte_io_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_byte_io_differential)
    lua_configure_runtime_stack(luax_byte_io_differential)
    add_test(NAME luax_byte_io_differential COMMAND $<TARGET_FILE:luax_byte_io_differential>)
    set_tests_properties(luax_byte_io_differential PROPERTIES
        LABELS "luax;m3;byte-io;differential;c-api-differential"
    )

    add_executable(luax_execution_control_differential tests/contract/luax_execution_control_differential.cpp)
    target_link_libraries(luax_execution_control_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_execution_control_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_execution_control_differential)
    lua_configure_runtime_stack(luax_execution_control_differential)
    add_test(NAME luax_execution_control_differential COMMAND $<TARGET_FILE:luax_execution_control_differential>)
    set_tests_properties(luax_execution_control_differential PROPERTIES
        LABELS "luax;m3;execution;observer;differential;c-api-differential"
    )

    add_executable(luax_memory_resource_differential tests/contract/luax_memory_resource_differential.cpp)
    target_link_libraries(luax_memory_resource_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_memory_resource_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_memory_resource_differential)
    lua_configure_runtime_stack(luax_memory_resource_differential)
    add_test(NAME luax_memory_resource_differential COMMAND $<TARGET_FILE:luax_memory_resource_differential>)
    set_tests_properties(luax_memory_resource_differential PROPERTIES
        LABELS "luax;m3;memory;allocator;differential;c-api-differential"
    )

    add_executable(luax_bit32_differential tests/contract/luax_bit32_differential.cpp)
    target_link_libraries(luax_bit32_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_bit32_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_bit32_differential)
    lua_configure_runtime_stack(luax_bit32_differential)
    add_test(NAME luax_bit32_differential COMMAND $<TARGET_FILE:luax_bit32_differential>)
    set_tests_properties(luax_bit32_differential PROPERTIES
        LABELS "luax;m3;stdlib;differential;c-api-differential"
    )

    add_executable(luax_facade_differential tests/contract/luax_facade_differential.cpp)
    target_link_libraries(luax_facade_differential PRIVATE Luax::Runtime lua_core)
    target_include_directories(luax_facade_differential PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(luax_facade_differential)
    lua_configure_runtime_stack(luax_facade_differential)
    add_test(NAME luax_facade_differential COMMAND $<TARGET_FILE:luax_facade_differential>)
    set_tests_properties(luax_facade_differential PROPERTIES
        LABELS "luax;m1;differential;c-api-differential"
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
                --artifact vm=$<TARGET_FILE:luax_vm>
                --artifact compiler=$<TARGET_FILE:luax_compiler>
                --artifact host=$<TARGET_FILE:luax_host>
                --artifact runtime=$<TARGET_FILE:luax_runtime>
                --artifact cli=$<TARGET_FILE:luax_cli>
                --artifact embedding=$<TARGET_FILE:luax_cpp_embedding_example>
                --tool ${_luax_symbol_tool}
                --format ${_luax_symbol_format}
                --debt-manifest ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/luax_product_symbol_debt.json
        )
        set_tests_properties(luax_product_symbol_contract PROPERTIES
            LABELS "luax;m1;m3;api-contract;product-link;architecture-contract"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()

    if(TARGET lua_runtime_bench)
        add_test(
            NAME runtime_benchmark_build_sha_contract
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_runtime_bench_sha.py
                --report ${CMAKE_CURRENT_BINARY_DIR}/runtime-bench-ci.json
                --root ${CMAKE_CURRENT_SOURCE_DIR}
                --expected-sha ${LUA_TEST_BUILD_GIT_SHA_RESOLVED}
        )
        set_tests_properties(runtime_benchmark_build_sha_contract PROPERTIES
            DEPENDS runtime_benchmark_contract
            LABELS "benchmark;quality-contract;provenance"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()

    add_executable(lua_test ${LUA_TEST_SOURCES})
    target_link_libraries(lua_test PRIVATE lua_core)
    target_include_directories(lua_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/framework
        ${CMAKE_CURRENT_SOURCE_DIR}/lua_test/include
    )
    target_compile_definitions(lua_test PRIVATE
        "LUA_TEST_BUILD_GIT_SHA=\"${LUA_TEST_BUILD_GIT_SHA_RESOLVED}\""
    )

    lua_configure_target_warnings(lua_test)
    lua_configure_runtime_stack(lua_test)
    if(UNIX AND NOT MSVC)
        target_link_options(lua_test PRIVATE -rdynamic)
    endif()

    add_executable(lua_runtime_soak tests/soak/runtime_soak.cpp)
    target_link_libraries(lua_runtime_soak PRIVATE lua_core)
    target_include_directories(lua_runtime_soak PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    lua_configure_target_warnings(lua_runtime_soak)
    lua_configure_runtime_stack(lua_runtime_soak)

    add_executable(lua_public_api_consumer
        tests/compatibility/public_api_c_compile.c
        tests/compatibility/public_api_cpp_consumer.cpp
    )
    target_link_libraries(lua_public_api_consumer PRIVATE lua_core)
    target_include_directories(lua_public_api_consumer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(MSVC)
        # This consumer intentionally proves the optimized /EHsc ABI even
        # when the surrounding test tree is configured as Debug.
        set_property(TARGET lua_public_api_consumer PROPERTY MSVC_RUNTIME_CHECKS "")
        target_compile_options(lua_public_api_consumer PRIVATE
            $<$<COMPILE_LANGUAGE:C>:/W4>
            $<$<COMPILE_LANGUAGE:CXX>:/W4>
            $<$<COMPILE_LANGUAGE:CXX>:/permissive->
            $<$<COMPILE_LANGUAGE:CXX>:/utf-8>
            $<$<COMPILE_LANGUAGE:CXX>:/O2>
            $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
        )
    else()
        target_compile_options(lua_public_api_consumer PRIVATE
            $<$<COMPILE_LANGUAGE:C>:-Wall>
            $<$<COMPILE_LANGUAGE:C>:-Wextra>
            $<$<COMPILE_LANGUAGE:C>:-Wpedantic>
            $<$<COMPILE_LANGUAGE:CXX>:-Wall>
            $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
            $<$<COMPILE_LANGUAGE:CXX>:-Wpedantic>
            $<$<COMPILE_LANGUAGE:CXX>:-Wconversion>
            $<$<COMPILE_LANGUAGE:CXX>:-O2>
        )
    endif()
    lua_configure_runtime_stack(lua_public_api_consumer)

    if(TARGET lua_public_api_shared)
        add_executable(lua_public_api_shared_consumer
            tests/compatibility/public_api_c_compile.c
            tests/compatibility/public_api_cpp_consumer.cpp
        )
        target_link_libraries(lua_public_api_shared_consumer PRIVATE lua_public_api_shared)
        target_include_directories(lua_public_api_shared_consumer PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        if(MSVC)
            set_property(TARGET lua_public_api_shared_consumer PROPERTY MSVC_RUNTIME_CHECKS "")
            target_compile_options(lua_public_api_shared_consumer PRIVATE
                $<$<COMPILE_LANGUAGE:C>:/W4>
                $<$<COMPILE_LANGUAGE:CXX>:/W4>
                $<$<COMPILE_LANGUAGE:CXX>:/permissive->
                $<$<COMPILE_LANGUAGE:CXX>:/utf-8>
                $<$<COMPILE_LANGUAGE:CXX>:/O2>
                $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
            )
        else()
            target_compile_options(lua_public_api_shared_consumer PRIVATE
                $<$<COMPILE_LANGUAGE:C>:-Wall>
                $<$<COMPILE_LANGUAGE:C>:-Wextra>
                $<$<COMPILE_LANGUAGE:C>:-Wpedantic>
                $<$<COMPILE_LANGUAGE:CXX>:-Wall>
                $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
                $<$<COMPILE_LANGUAGE:CXX>:-Wpedantic>
                $<$<COMPILE_LANGUAGE:CXX>:-Wconversion>
                $<$<COMPILE_LANGUAGE:CXX>:-O2>
            )
        endif()
        lua_configure_runtime_stack(lua_public_api_shared_consumer)
    endif()

    add_executable(lua51_c_api_differential_probe tests/compatibility/lua51_c_api_differential_probe.c)
    target_link_libraries(lua51_c_api_differential_probe PRIVATE lua_core)
    target_include_directories(lua51_c_api_differential_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(lua51_c_api_differential_probe PROPERTIES LINKER_LANGUAGE CXX)
    if(MSVC)
        target_compile_options(lua51_c_api_differential_probe PRIVATE /W4)
    else()
        target_compile_options(lua51_c_api_differential_probe PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    lua_configure_runtime_stack(lua51_c_api_differential_probe)

    add_executable(lua_public_module_host tests/compatibility/public_native_module_host.cpp)
    target_link_libraries(lua_public_module_host PRIVATE lua_core)
    target_include_directories(lua_public_module_host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(lua_public_module_host PROPERTIES ENABLE_EXPORTS ON)
    # Let the lifecycle host exercise a loader search-name alias before the
    # fixture's absolute path; the registry must collapse both OS handles.
    if(APPLE)
        set_property(TARGET lua_public_module_host PROPERTY BUILD_RPATH "@executable_path")
    elseif(UNIX)
        set_property(TARGET lua_public_module_host PROPERTY BUILD_RPATH "$ORIGIN")
    endif()
    if(MSVC)
        target_sources(lua_public_module_host PRIVATE tests/compatibility/lua_public_api_exports.def)
    endif()
    lua_configure_target_warnings(lua_public_module_host)
    lua_configure_runtime_stack(lua_public_module_host)

    add_library(lua_public_native_module_host MODULE tests/compatibility/public_native_module.c)
    target_link_libraries(lua_public_native_module_host PRIVATE lua_public_module_host)
    target_include_directories(lua_public_native_module_host PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    set_target_properties(lua_public_native_module_host PROPERTIES PREFIX "" OUTPUT_NAME "publicfixture_host")
    lua_configure_target_warnings(lua_public_native_module_host)

    add_test(
        NAME lua51_public_api_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_lua51_public_api_contract.py
    )
    set_tests_properties(lua51_public_api_contract PROPERTIES
        LABELS api-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(NAME lua_public_api_consumer COMMAND $<TARGET_FILE:lua_public_api_consumer>)
    set_tests_properties(lua_public_api_consumer PROPERTIES
        LABELS api-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    if(TARGET lua_public_api_shared_consumer)
        add_test(NAME lua_public_api_shared_consumer COMMAND $<TARGET_FILE:lua_public_api_shared_consumer>)
        set_tests_properties(lua_public_api_shared_consumer PROPERTIES
            LABELS "api-contract;shared-library"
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
            -DLUAX_SYMBOL_DEBT_MANIFEST=${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/luax_product_symbol_debt.json
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/packaging/verify_package.cmake
    )
    set_tests_properties(cmake_package_consumer PROPERTIES
        LABELS "api-contract;package"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        TIMEOUT 180
    )

    add_test(NAME lua51_c_api_differential_probe COMMAND $<TARGET_FILE:lua51_c_api_differential_probe>)
    set_tests_properties(lua51_c_api_differential_probe PROPERTIES
        LABELS "api-contract;c-api-differential"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME lua_public_native_module_host
        COMMAND $<TARGET_FILE:lua_public_module_host> $<TARGET_FILE:lua_public_native_module_host>
    )
    set_tests_properties(lua_public_native_module_host PROPERTIES
        LABELS "api-contract;native-module"
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    if(LUA_CPP_BUILD_TOOLS)
        set_target_properties(lua_app PROPERTIES ENABLE_EXPORTS ON)
        if(MSVC)
            target_sources(lua_app PRIVATE tests/compatibility/lua_public_api_exports.def)
        elseif(APPLE)
            target_link_options(lua_app PRIVATE -Wl,-u,_lua_createtable)
        else()
            target_link_options(lua_app PRIVATE -Wl,--undefined=lua_createtable)
        endif()

        add_library(lua_public_native_module_app MODULE tests/compatibility/public_native_module.c)
        target_link_libraries(lua_public_native_module_app PRIVATE lua_app)
        target_include_directories(lua_public_native_module_app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        set_target_properties(lua_public_native_module_app PROPERTIES PREFIX "" OUTPUT_NAME "publicfixture_app")
        lua_configure_target_warnings(lua_public_native_module_app)

        add_test(
            NAME lua_public_native_module_app
            COMMAND $<TARGET_FILE:lua_app>
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/compatibility/public_native_module_app.lua
                $<TARGET_FILE:lua_public_native_module_app>
        )
        set_tests_properties(lua_public_native_module_app PROPERTIES
            LABELS "api-contract;native-module"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )

        set_target_properties(lua_embedding_example PROPERTIES ENABLE_EXPORTS ON)
        if(MSVC)
            target_sources(lua_embedding_example PRIVATE tests/compatibility/lua_public_api_exports.def)
        endif()

        add_library(lua_public_native_module_embedding MODULE tests/compatibility/public_native_module.c)
        target_link_libraries(lua_public_native_module_embedding PRIVATE lua_embedding_example)
        target_include_directories(lua_public_native_module_embedding PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        set_target_properties(lua_public_native_module_embedding PROPERTIES
            PREFIX ""
            OUTPUT_NAME "publicfixture_embedding"
        )
        lua_configure_target_warnings(lua_public_native_module_embedding)

        add_test(
            NAME lua_public_native_module_embedding
            COMMAND $<TARGET_FILE:lua_embedding_example> $<TARGET_FILE:lua_public_native_module_embedding>
        )
        set_tests_properties(lua_public_native_module_embedding PROPERTIES
            LABELS "api-contract;native-module"
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )
    endif()

    add_test(
        NAME lua_test
        COMMAND $<TARGET_FILE:lua_test> --exclude-filter "Lua 5.1 Official"
    )
    set_tests_properties(lua_test PROPERTIES
        LABELS unit
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    set(
        LUA_TEST_BUILD_SHA_CONTRACT_COMMAND
        "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_test_binary_sha.py"
        --test-executable "$<TARGET_FILE:lua_test>"
    )
    if(LUA_TEST_BUILD_GIT_SHA_IS_OVERRIDE)
        list(
            APPEND LUA_TEST_BUILD_SHA_CONTRACT_COMMAND
            --expected-sha "${LUA_TEST_BUILD_GIT_SHA_RESOLVED}"
        )
    else()
        list(
            APPEND LUA_TEST_BUILD_SHA_CONTRACT_COMMAND
            --source-dir "${CMAKE_CURRENT_SOURCE_DIR}"
            --git-executable "${GIT_EXECUTABLE}"
        )
    endif()
    add_test(NAME lua_test_build_sha_contract COMMAND ${LUA_TEST_BUILD_SHA_CONTRACT_COMMAND})
    set_tests_properties(lua_test_build_sha_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )
    unset(LUA_TEST_BUILD_SHA_CONTRACT_COMMAND)

    add_test(
        NAME test_binary_sha_checker_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_check_test_binary_sha.py
    )
    set_tests_properties(test_binary_sha_checker_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    )

    add_test(
        NAME test_selection_contract
        COMMAND
            ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_test_selection_contract.py
            --test-executable "$<TARGET_FILE:lua_test>"
    )
    set_tests_properties(test_selection_contract PROPERTIES
        LABELS quality-contract
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        TIMEOUT 180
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
            NAME runtime_benchmark_absolute_slo_contract
            COMMAND ${LUA_CPP_POWERSHELL_EXECUTABLE}
                ${LUA_CPP_POWERSHELL_CONTRACT_ARGUMENTS}
                -File ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_runtime_bench_absolute_slo.ps1
        )
        set_tests_properties(runtime_benchmark_absolute_slo_contract PROPERTIES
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

    add_test(
        NAME runtime_soak_smoke
        COMMAND $<TARGET_FILE:lua_runtime_soak>
            --iterations 20
            --max-cancel-latency-ms 250
    )
    set_tests_properties(runtime_soak_smoke PROPERTIES
        LABELS soak-smoke
        TIMEOUT 30
    )

    add_test(
        NAME official_smoke
        COMMAND $<TARGET_FILE:lua_test> --filter "Lua 5.1 Official Smoke"
    )
    set_tests_properties(official_smoke PROPERTIES
        LABELS official-smoke
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        TIMEOUT 180
    )

    add_test(
        NAME official_testc
        COMMAND $<TARGET_FILE:lua_test> --filter "Lua 5.1 Official TestC"
    )
    set_tests_properties(official_testc PROPERTIES
        LABELS official-testc
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        TIMEOUT 180
    )

    if(LUA_CPP_BUILD_TOOLS)
        set_tests_properties(official_smoke official_testc PROPERTIES
            ENVIRONMENT "LUA_TEST_APP_PATH=$<TARGET_FILE:lua_app>"
        )
    endif()

    if(LUA_CPP_BUILD_TOOLS)
        add_test(NAME example_hello COMMAND $<TARGET_FILE:lua_app> ${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.lua)
        add_test(NAME example_control_flow COMMAND $<TARGET_FILE:lua_app> ${CMAKE_CURRENT_SOURCE_DIR}/examples/control_flow.lua)
        add_test(NAME example_tables_and_methods COMMAND $<TARGET_FILE:lua_app> ${CMAKE_CURRENT_SOURCE_DIR}/examples/tables_and_methods.lua)
        add_test(NAME example_metamethods COMMAND $<TARGET_FILE:lua_app> ${CMAKE_CURRENT_SOURCE_DIR}/examples/metamethods.lua)
        add_test(NAME example_embedding COMMAND $<TARGET_FILE:lua_embedding_example>)
        add_test(NAME example_luax_cpp_embedding COMMAND $<TARGET_FILE:luax_cpp_embedding_example>)
        set_tests_properties(
            example_hello
            example_control_flow
            example_tables_and_methods
            example_metamethods
            example_embedding
            example_luax_cpp_embedding
            PROPERTIES
                LABELS examples
                WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        )

        if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
            add_test(
                NAME production_worker_success
                COMMAND $<TARGET_FILE:lua_production_worker>
                    --instruction-budget 100000
                    --timeout-ms 1000
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/production/worker_success.lua
            )
            set_tests_properties(production_worker_success PROPERTIES
                LABELS production-contract
                PASS_REGULAR_EXPRESSION "\"outcome\":\"success\".*\"allocator_live_bytes\":0"
                TIMEOUT 10
            )

            add_test(
                NAME production_worker_instruction_limit
                COMMAND $<TARGET_FILE:lua_production_worker>
                    --instruction-budget 1000
                    --timeout-ms 1000
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/production/worker_instruction_limit.lua
            )
            set_tests_properties(production_worker_instruction_limit PROPERTIES
                LABELS production-contract
                PASS_REGULAR_EXPRESSION "\"outcome\":\"instruction_budget\".*\"allocator_live_bytes\":0"
                TIMEOUT 10
            )

            add_test(
                NAME production_worker_resource_limit
                COMMAND $<TARGET_FILE:lua_production_worker>
                    --instruction-budget 100000
                    --timeout-ms 1000
                    --max-output-bytes 16384
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/production/worker_resource_limit.lua
            )
            set_tests_properties(production_worker_resource_limit PROPERTIES
                LABELS production-contract
                PASS_REGULAR_EXPRESSION "\"outcome\":\"resource_limit\".*\"allocator_live_bytes\":0"
                TIMEOUT 10
            )

            add_test(
                NAME production_worker_allocator_limit
                COMMAND $<TARGET_FILE:lua_production_worker>
                    --allocator-memory-mb 1
                    --instruction-budget 100000
                    --native-work-budget 4194304
                    --timeout-ms 1000
                    --max-output-bytes 4194304
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/production/worker_allocator_limit.lua
            )
            set_tests_properties(production_worker_allocator_limit PROPERTIES
                LABELS production-contract
                PASS_REGULAR_EXPRESSION "\"outcome\":\"allocator_limit\".*\"allocator_live_bytes\":0"
                TIMEOUT 10
            )

            add_test(
                NAME production_worker_json_encoding
                COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/production/verify_worker_json.py
                    $<TARGET_FILE:lua_production_worker>
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/production/worker_invalid_error.lua
            )
            set_tests_properties(production_worker_json_encoding PROPERTIES
                LABELS production-contract
                TIMEOUT 10
            )

            add_test(
                NAME production_worker_runtime_fault_matrix
                COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/production/verify_worker_fault_matrix.py
                    --worker $<TARGET_FILE:lua_production_worker>
                    --scripts ${CMAKE_CURRENT_SOURCE_DIR}/tests/production
                    --output ${CMAKE_CURRENT_BINARY_DIR}/worker-fault-matrix-$<CONFIG>.json
            )
            set_tests_properties(production_worker_runtime_fault_matrix PROPERTIES
                LABELS runtime-failure-contract
                TIMEOUT 30
            )
        endif()
    endif()
endif()
