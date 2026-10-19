luax_add_python_contract(luax_m0_product_contract
    tools/verify_m0_contract.py
    "luax;m0;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m1_facade_contract
    tools/verify_m1_facade_contract.py
    "luax;m1;api-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
    --target-graph ${LUAX_FACADE_TARGET_GRAPH}
)

luax_add_python_contract(luax_m1_facade_verifier_unit_contract
    tools/test_verify_m1_facade_contract.py
    "luax;m1;api-contract;architecture-contract;quality-contract"
)

luax_add_python_contract(luax_public_type_spelling_verifier_unit_contract
    tools/test_cpp_type_spelling.py
    "luax;types;api-contract;architecture-contract;quality-contract"
)

luax_add_python_contract(luax_cpp_namespace_boundary_verifier_unit_contract
    tools/test_cpp_namespace_boundary.py
    "luax;api-contract;architecture-contract;quality-contract"
)

luax_add_python_contract(luax_m5_target_graph_verifier_unit_contract
    tools/test_verify_m5_target_graph.py
    "luax;m5;compiler-separation;architecture-contract;quality-contract"
)

luax_add_python_contract(luax_product_symbol_scanner_contract
        tests/contract/test_luax_product_symbols.py
    "luax;m3;api-contract;product-link;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m3_host_function_contract
    tools/verify_m3_host_function_contract.py
    "luax;m3;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m6_structured_continuation_contract
    tools/verify_m6_structured_continuation.py
    "luax;m6;lux-600;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m6_continuation_epoch_contract
    tools/verify_m6_continuation_epoch.py
    "luax;m6;lux-601;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m6_async_transfer_contract
    tools/verify_m6_async_transfer.py
    "luax;m6;lux-602;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m6_async_transfer_verifier_unit_contract
    tools/test_verify_m6_async_transfer.py
    "luax;m6;lux-602;architecture-contract;ownership"
)

luax_add_python_contract(luax_m6_continuation_terminal_contract
    tools/verify_m6_continuation_terminal.py
    "luax;m6;lux-603;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m6_continuation_budget_contract
    tools/verify_m6_continuation_budget.py
    "luax;m6;lux-604;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m6_continuation_race_contract
    tools/verify_m6_continuation_race.py
    "luax;m6;lux-605;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m3_internal_trampoline_contract
    tools/verify_m3_internal_trampoline_contract.py
    "luax;m3;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m3_typed_stdlib_contract
    tools/verify_m3_typed_stdlib_contract.py
    "luax;m3;stdlib;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m3_no_c_abi_contract
    tools/verify_m3_no_c_abi_contract.py
    "luax;m3;api-contract;product-link;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(test_m3_consumer_boundary_contract
    tools/test_verify_m3_no_c_abi_contract.py
    "luax;m3;api-contract;architecture-contract;quality-contract"
)

luax_add_python_contract(luax_bind_component_architecture_contract
    tools/verify_bind_component_contract.py
    "luax;bind;bind-101;bind-102;bind-103;bind-104;bind-105;bind-300;bind-401;bind-402;bind-403;api-contract;product-link;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
    --target-graph ${LUAX_FACADE_TARGET_GRAPH}
    --build-dir ${CMAKE_CURRENT_BINARY_DIR}
    --config $<CONFIG>
    --ctest ${CMAKE_CTEST_COMMAND}
)

luax_add_python_contract(luax_bind_async_return_architecture_contract
    tools/verify_bind_async_return.py
    "luax;bind;bind-401;bind-402;m6;host;continuation;api-contract;product-link;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
    --target-graph ${LUAX_FACADE_TARGET_GRAPH}
    --build-dir ${CMAKE_CURRENT_BINARY_DIR}
    --config $<CONFIG>
    --ctest ${CMAKE_CTEST_COMMAND}
)

luax_add_python_contract(luax_bind_async_completion_architecture_contract
    tools/verify_bind_async_completion.py
    "luax;bind;bind-403;m6;host;continuation;api-contract;product-link;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
    --target-graph ${LUAX_FACADE_TARGET_GRAPH}
    --build-dir ${CMAKE_CURRENT_BINARY_DIR}
    --config $<CONFIG>
    --ctest ${CMAKE_CTEST_COMMAND}
)

luax_add_python_contract(luax_m7_adapter_authorization_contract
    tools/verify_m7_adapter_authorization.py
    "luax;m7;lux-700;integration;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m7_generic_script_port_contract
    tools/verify_m7_generic_script_port.py
    "luax;m7;lux-701;integration;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m7_private_adapter_target_contract
    tools/verify_m7_private_adapter_target.py
    "luax;m7;lux-702;integration;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m7_binding_registry_contract
    tools/verify_m7_binding_registry.py
    "luax;m7;lux-703;integration;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m7_policy_mapping_contract
    tools/verify_m7_policy_mapping.py
    "luax;m7;lux-704;integration;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m7_vertical_script_slices_contract
    tools/verify_m7_vertical_script_slices.py
    "luax;m7;lux-705;integration;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m3_typed_byte_io_contract
    tools/verify_m3_typed_byte_io_contract.py
    "luax;m3;byte-io;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m3_execution_control_contract
    tools/verify_m3_execution_control_contract.py
    "luax;m3;execution;observer;cancellation;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m3_memory_resource_contract
    tools/verify_m3_memory_resource_contract.py
    "luax;m3;memory;allocator;api-contract;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m4_allocation_domain_verifier_unit_contract
    tools/test_verify_m4_allocation_domains.py
    "luax;m4;memory;allocator;architecture-contract;quality-contract"
)

luax_add_python_contract(luax_m4_allocation_domain_contract
    tools/verify_m4_allocation_domains.py
    "luax;m4;memory;allocator;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
    --target-graph ${LUAX_FACADE_TARGET_GRAPH}
    --build-dir ${CMAKE_CURRENT_BINARY_DIR}
    --config $<CONFIG>
    --ctest ${CMAKE_CTEST_COMMAND}
)

luax_add_python_contract(luax_m4_host_boundary_meter_contract
    tools/verify_host_boundary_meter_contract.py
    "luax;m4;lux-406;bind;bind-200;host;memory;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m4_hierarchical_memory_contract
    tools/verify_m4_hierarchical_memory_contract.py
    "luax;m4;memory;allocator;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m4_resource_metrics_contract
    tools/verify_m4_resource_metrics_contract.py
    "luax;m4;lux-403;memory;gc;metrics;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m4_unified_safepoint_contract
    tools/verify_m4_unified_safepoint_contract.py
    "luax;m4;lux-404;execution;safepoint;gc;debug;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m4_sandbox_buffer_contract
    tools/verify_m4_sandbox_buffer_contract.py
    "luax;m4;lux-405;sandbox;buffer;userdata;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)

luax_add_python_contract(luax_m4_failure_race_architecture_contract
    tools/verify_m4_failure_race_contract.py
    "luax;m4;lux-407;memory;gc;cancellation;fuzz;architecture-contract"
    --root ${CMAKE_CURRENT_SOURCE_DIR}
)
