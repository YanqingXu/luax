luax_add_native_contract(luax_move_only_function_contract
    SOURCES tests/contract/luax_move_only_function_contract.cpp
    LINK Luax::Common
    LABELS "luax;m3;host;api-contract;portability;sanitizer-contract"
)

luax_add_python_contract(luax_m5_bytecode_format_architecture_contract
    tools/verify_m5_bytecode_format_contract.py
    "luax;m5;lux-500;bytecode;buffer;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_native_contract(luax_runtime_facade_contract
    SOURCES tests/contract/luax_runtime_facade.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m1;m2;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_bind_surface_contract
    SOURCES tests/contract/luax_bind_surface_contract.cpp
    LINK Luax::Bind
    LABELS "luax;bind;bind-101;api-contract;product-link"
)

luax_add_native_contract(luax_bind_function_traits_contract
    SOURCES tests/contract/luax_bind_function_traits_contract.cpp
    LINK Luax::Bind
    LABELS "luax;bind;bind-102;api-contract;product-link"
)

luax_add_native_contract(luax_bind_value_codec_contract
    SOURCES tests/contract/luax_bind_value_codec_contract.cpp
    LINK Luax::Bind
    LABELS "luax;bind;bind-103;api-contract;product-link;sanitizer-contract"
)

luax_add_native_contract(luax_bind_function_contract
    SOURCES tests/contract/luax_bind_function_contract.cpp
    LINK Luax::Bind Luax::DevelopmentRuntime
    LABELS "luax;bind;bind-104;api-contract;product-link;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_bind_overload_contract
    SOURCES tests/contract/luax_bind_overload_contract.cpp
    LINK Luax::Bind Luax::DevelopmentRuntime
    LABELS "luax;bind;bind-105;api-contract;product-link;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_bind_async_return_contract
    SOURCES tests/contract/luax_bind_async_return_contract.cpp
    LINK Luax::Bind Luax::DevelopmentRuntime
    LABELS "luax;bind;bind-401;bind-402;m6;host;continuation;api-contract;product-link;sanitizer-contract"
    TIMEOUT 20
    RUNTIME_STACK
)

luax_add_native_contract(luax_bind_async_completion_contract
    SOURCES tests/contract/luax_bind_async_completion_contract.cpp
    LINK Luax::Bind Luax::DevelopmentRuntime
    LABELS "luax;bind;bind-403;m6;host;continuation;api-contract;product-link;sanitizer-contract"
    TIMEOUT 20
    RUNTIME_STACK
)

luax_add_native_contract(luax_host_boundary_meter_contract
    SOURCES tests/contract/luax_host_boundary_meter_contract.cpp
    LINK Luax::Bind Luax::DevelopmentRuntime
    LABELS "luax;bind;bind-200;lux-406;host;memory;api-contract;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_bind_class_contract
    SOURCES tests/contract/luax_bind_class_contract.cpp
    LINK Luax::Bind Luax::DevelopmentRuntime
    LABELS "luax;bind;bind-300;host;userdata;api-contract;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_m2_boundary_matrix
    SOURCES tests/contract/luax_m2_boundary_matrix.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m2;numeric;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_host_function_contract
    SOURCES tests/contract/luax_host_function_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;host;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_host_namespace_contract
    SOURCES tests/contract/luax_host_namespace_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m7;host;namespace;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_structured_continuation_contract
    SOURCES tests/contract/luax_structured_continuation_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m6;lux-600;lux-601;lux-602;host;continuation;api-contract;sanitizer-contract"
    TIMEOUT 20
    RUNTIME_STACK
)

luax_add_native_contract(luax_continuation_terminal_contract
    SOURCES tests/contract/luax_continuation_terminal_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m6;lux-603;host;continuation;api-contract;sanitizer-contract"
    TIMEOUT 20
    RUNTIME_STACK
)

luax_add_native_contract(luax_continuation_budget_contract
    SOURCES tests/contract/luax_continuation_budget_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m6;lux-604;host;continuation;api-contract;sanitizer-contract"
    TIMEOUT 20
    RUNTIME_STACK
)

luax_add_native_contract(luax_continuation_race_contract
    SOURCES tests/contract/luax_continuation_race_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m6;lux-605;host;continuation;cancellation;race;api-contract;sanitizer-contract"
    TIMEOUT 60
    RUNTIME_STACK
)

luax_add_native_contract(luax_typed_integer_stdlib_contract
    SOURCES tests/contract/luax_typed_integer_stdlib_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;stdlib;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_typed_bit32_stdlib_contract
    SOURCES tests/contract/luax_typed_bit32_stdlib_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;stdlib;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_typed_base_core_contract
    SOURCES tests/contract/luax_typed_base_core_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;stdlib;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_typed_math_stdlib_contract
    SOURCES tests/contract/luax_typed_math_stdlib_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;stdlib;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_typed_string_stdlib_contract
    SOURCES tests/contract/luax_typed_string_stdlib_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;stdlib;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_typed_table_stdlib_contract
    SOURCES tests/contract/luax_typed_table_stdlib_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;stdlib;api-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_typed_byte_io_contract
    SOURCES tests/contract/luax_typed_byte_io_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;byte-io;api-contract"
    RUNTIME_STACK
)
foreach(contract_source IN ITEMS
        luax_typed_utf8_stdlib_contract.cpp luax_typed_codec_stdlib_contract.cpp
        luax_json_random_stdlib_contract.cpp luax_debug_standard_library_contract.cpp
        luax_standard_services_contract.cpp)
    get_filename_component(contract_name "${contract_source}" NAME_WE)
    luax_add_native_contract(${contract_name}
        SOURCES tests/contract/${contract_source}
        LINK Luax::DevelopmentRuntime
        LABELS "luax;stdlib;api-contract;stdlib-v2"
        TIMEOUT 60 RUNTIME_STACK)
endforeach()
luax_add_native_contract(luax_diagnostic_snapshot_contract
    SOURCES tests/internal/luax_diagnostic_snapshot_contract.cpp
    LINK Luax::DevelopmentRuntime
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;stdlib;stdlib-v2"
    TIMEOUT 30
    RUNTIME_STACK
)

luax_add_native_contract(luax_execution_control_contract
    SOURCES tests/contract/luax_execution_control_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;execution;observer;cancellation;api-contract;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_unified_safepoint_contract
    SOURCES tests/contract/luax_unified_safepoint_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m4;lux-404;execution;safepoint;gc;debug;api-contract;sanitizer-contract"
    TIMEOUT 20
    RUNTIME_STACK
)

luax_add_native_contract(luax_m4_failure_race_contract
    SOURCES tests/contract/luax_m4_failure_race_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m4;lux-407;execution;cancellation;race;api-contract;sanitizer-contract"
    TIMEOUT 30
    RUNTIME_STACK
)

luax_add_native_contract(luax_sandbox_buffer_contract
    SOURCES tests/contract/luax_sandbox_buffer_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m4;lux-405;sandbox;buffer;api-contract;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_memory_resource_contract
    SOURCES tests/contract/luax_memory_resource_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;m4;lux-407;memory;allocator;oom;api-contract;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_resource_metrics_contract
    SOURCES tests/contract/luax_resource_metrics_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m4;lux-403;memory;gc;metrics;api-contract;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_hierarchical_memory_contract
    SOURCES tests/internal/luax_hierarchical_memory_contract.cpp
    LINK Luax::DevelopmentRuntime
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;m4;memory;allocator;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_tagged_userdata_contract
    SOURCES tests/internal/luax_tagged_userdata_contract.cpp
    LINK Luax::VM
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    LABELS "luax;m4;lux-405;userdata;gc;architecture-contract;sanitizer-contract"
)

luax_add_native_contract(luax_domain_owned_allocator_contract
    SOURCES tests/internal/luax_domain_owned_allocator_contract.cpp
    LINK Luax::DevelopmentRuntime
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;m4;lux-407;memory;allocator;oom;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_string_pool_publish_contract
    SOURCES tests/internal/luax_string_pool_publish_contract.cpp
    LINK Luax::DevelopmentRuntime
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;gc;string;regression"
    TIMEOUT 30
    RUNTIME_STACK
)

luax_add_native_contract(luax_gc_allocation_transaction_contract
    SOURCES tests/internal/luax_gc_allocation_transaction_contract.cpp
    LINK Luax::DevelopmentRuntime
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;m4;lux-407;gc;finalizer;memory;allocator;oom;sanitizer-contract"
    RUNTIME_STACK
)

luax_add_native_contract(luax_bytecode_format_contract
    SOURCES tests/internal/luax_bytecode_format_contract.cpp
    LINK Luax::DevelopmentRuntime
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;m5;lux-500;bytecode;integer;buffer;api-contract;sanitizer-contract"
    TIMEOUT 30
    RUNTIME_STACK
)

luax_add_native_contract(luax_vm_compiler_separation_contract
    SOURCES tests/internal/luax_vm_compiler_separation_contract.cpp
    LINK Luax::VM
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    LABELS "luax;m5;lux-501;vm;bytecode;compiler-separation;api-contract;sanitizer-contract"
    TIMEOUT 30
    RUNTIME_STACK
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

add_test(
    NAME luax_m5_vm_compiler_separation_architecture_contract
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_vm_compiler_separation.py
        --root ${CMAKE_CURRENT_SOURCE_DIR}
        --link-map ${LUAX_VM_COMPILER_SEPARATION_MAP}
        --target-graph ${LUAX_FACADE_TARGET_GRAPH}
        --build-dir ${CMAKE_CURRENT_BINARY_DIR}
        --config $<CONFIG>
        --ctest ${CMAKE_CTEST_COMMAND}
)
set_tests_properties(luax_m5_vm_compiler_separation_architecture_contract PROPERTIES
    DEPENDS luax_vm_compiler_separation_contract
    LABELS "luax;m5;lux-501;vm;bytecode;compiler-separation;architecture-contract"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_native_contract(luax_bounded_bytecode_verifier_contract
    SOURCES tests/internal/luax_bounded_bytecode_verifier_contract.cpp
    LINK Luax::VM
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    LABELS "luax;m5;lux-502;bytecode;verifier;bounds;api-contract;sanitizer-contract"
    TIMEOUT 30
    RUNTIME_STACK
)

add_test(
    NAME luax_m5_bounded_bytecode_verifier_architecture_contract
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_m5_bounded_bytecode_verifier.py
        --root ${CMAKE_CURRENT_SOURCE_DIR}
        --target-graph ${LUAX_FACADE_TARGET_GRAPH}
        --build-dir ${CMAKE_CURRENT_BINARY_DIR}
        --config $<CONFIG>
        --ctest ${CMAKE_CTEST_COMMAND}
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
            --target-graph ${LUAX_FACADE_TARGET_GRAPH}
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

luax_add_native_contract(luax_bundle_manifest_contract
    SOURCES tests/contract/luax_bundle_manifest_contract.cpp
    LINK Luax::Bundle
    LABELS "luax;m5;lux-504;bundle;manifest;compatibility;api-contract;sanitizer-contract"
    TIMEOUT 30
)

luax_add_native_contract(luax_ed25519_bundle_contract
    SOURCES tests/internal/luax_ed25519_bundle_contract.cpp
    LINK Luax::Bundle
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;m5;lux-505;bundle;signature;ed25519;api-contract;sanitizer-contract"
    TIMEOUT 30
)

luax_add_native_contract(luax_production_bundle_contract
    SOURCES tests/internal/luax_production_bundle_contract.cpp
    LINK Luax::Runtime Luax::VM Luax::Host Luax::Bundle
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;m5;lux-506;runtime;bundle;signature;compatibility;compiler-separation;api-contract;sanitizer-contract"
    TIMEOUT 30
    RUNTIME_STACK
)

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

luax_add_native_contract(luax_bundle_loader_hardening_contract
    SOURCES tests/internal/luax_bundle_loader_hardening_contract.cpp
    LINK Luax::Runtime Luax::VM Luax::Host Luax::Bundle
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
    LABELS "luax;m5;lux-507;runtime;bundle;mutation;fuzz;bounds;api-contract;sanitizer-contract"
    TIMEOUT 60
    RUNTIME_STACK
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
        --target-graph ${LUAX_FACADE_TARGET_GRAPH}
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
            --target-graph ${LUAX_FACADE_TARGET_GRAPH}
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
        --target-graph ${LUAX_FACADE_TARGET_GRAPH}
        --build-dir ${CMAKE_CURRENT_BINARY_DIR}
        --config $<CONFIG>
        --ctest ${CMAKE_CTEST_COMMAND}
)
set_tests_properties(luax_m5_bundle_manifest_architecture_contract PROPERTIES
    DEPENDS luax_bundle_manifest_contract
    LABELS "luax;m5;lux-504;bundle;manifest;compatibility;architecture-contract"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_native_contract(luax_language_semantics_contract
    SOURCES tests/contract/luax_language_semantics_contract.cpp
    LINK Luax::DevelopmentRuntime
    LABELS "luax;m3;language-semantics;compatibility;sanitizer-contract"
    RUNTIME_STACK
)
