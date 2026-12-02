luax_add_native_contract(luax_public_types_contract
    SOURCES tests/contract/luax_public_types_contract.cpp
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/include
    LABELS "luax;m1;types;header;api-contract"
)

# 聚焦内部行为的测试仍可在独立的 Luax 检出目录中运行；
# 其轻量运行器和断言框架由本仓库维护。
luax_add_native_contract(luax_refactor_units
    SOURCES tests/unit/framework/refactor_test_runner.cpp
        tests/unit/compiler/test_expression_emitter.cpp
        tests/unit/compiler/test_statement_emitter.cpp
        tests/unit/compiler/test_scope_manager.cpp
        tests/unit/compiler/test_jump_patcher.cpp
        tests/unit/compiler/test_codegen_state.cpp
        tests/unit/compiler/test_codegen_characterization.cpp
        tests/unit/compiler/test_value_pipeline.cpp
        tests/unit/compiler/test_parser_recursion.cpp
        tests/unit/vm/test_vm_trace_debug.cpp
        tests/unit/vm/test_vm_operand_errors.cpp
    LINK Luax::DevelopmentRuntime
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/framework
    LABELS "luax;compiler;vm;refactor;sanitizer-contract"
    TIMEOUT 60
    RUNTIME_STACK
)

luax_add_native_contract(luax_debugger_lifecycle_contract
    SOURCES tests/contract/luax_debugger_lifecycle_contract.cpp
    LINK Luax::DevelopmentRuntime Threads::Threads
    LABELS "luax;debugger;api-contract;lifecycle;sanitizer-contract"
    TIMEOUT 90
    RUNTIME_STACK
)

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

luax_add_native_contract(luax_soak_clock_contract
    SOURCES tests/contract/luax_soak_clock_contract.cpp
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/tests
    LABELS "luax;m10;lux-1004;soak;clock;sanitizer-contract"
    TIMEOUT 15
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
