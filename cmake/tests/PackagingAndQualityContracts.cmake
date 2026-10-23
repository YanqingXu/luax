if(LUA_CPP_BUILD_TOOLS)
    luax_add_python_contract(luax_cli_contract
        tests/contract/verify_luax_cli.py
        "luax;m1;m2;cli;api-contract"
        --cli $<TARGET_FILE:luax_cli>
        --fixture ${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/fixtures/luax_cli.lua
    )

    luax_add_python_contract(luax_product_symbol_contract
        tools/verify_luax_product_symbols.py
        "luax;m1;m3;api-contract;product-link;architecture-contract"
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
        "-DLUAX_CONSUMER_CXX_FLAGS=${CMAKE_CXX_FLAGS}"
        -DLUAX_EXPECTED_VERSION=${PROJECT_VERSION}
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
    # 使用方将已安装的静态 SDK 重新链接到独立二进制文件中。
    # 合并产品对象的性能记录时，排除由此产生的重复记录。
    set_property(TEST cmake_package_consumer APPEND PROPERTY ENVIRONMENT
        "LLVM_PROFILE_FILE=${CMAKE_CURRENT_BINARY_DIR}/package-test/consumer-%p.profraw"
    )
endif()

luax_add_python_contract(test_binary_sha_checker_contract
    tools/test_check_test_binary_sha.py
    quality-contract
)

luax_add_python_contract(ctest_registration_unit_contract
    tools/test_verify_ctest_registration.py
    quality-contract
)

luax_add_python_contract(local_ci_policy_contract
    tools/verify_local_ci.py
    "quality-contract;platform"
)
luax_add_python_contract(local_ci_policy_unit_contract
    tools/test_verify_local_ci.py
    "quality-contract;platform"
)

luax_add_python_contract(ctest_registration_contract
    tools/verify_ctest_registration.py
    quality-contract
    --build-dir ${CMAKE_CURRENT_BINARY_DIR}
    --config $<CONFIG>
    --ctest ${CMAKE_CTEST_COMMAND}
    --require-testing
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

luax_add_python_contract(coverage_threshold_policy_contract
    tools/test_coverage_thresholds.py
    quality-contract
)

luax_add_python_contract(sbom_generator_contract
    tools/test_generate_sbom.py
    quality-contract
)

luax_add_python_contract(release_artifact_validator_contract
    tools/test_validate_release_artifacts.py
    quality-contract
)

add_test(
    NAME platform_baseline_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_platform_baseline.py
)
set_tests_properties(platform_baseline_contract PROPERTIES
    LABELS "quality-contract;package"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)

luax_add_python_contract(release_package_consumer_contract
    tools/test_verify_release_package_consumer.py
    "quality-contract;package"
)

luax_add_python_contract(release_evidence_verifier_contract
    tools/test_verify_release_evidence.py
    quality-contract
)

luax_add_python_contract(yangame_integration_evidence_verifier_contract
    tools/test_verify_yangame_integration_evidence.py
    "quality-contract;integration;m7;m8;m9"
)

add_test(
    NAME yangame_performance_evidence_verifier_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_yangame_performance_evidence.py
)
set_tests_properties(yangame_performance_evidence_verifier_contract PROPERTIES
    LABELS "quality-contract;integration;m10;performance"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)

luax_add_python_contract(core_performance_comparison_contract
    tools/test_runtime_performance.py
    "quality-contract;performance"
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

luax_add_python_contract(release_governance_verifier_contract
    tools/test_verify_release_governance.py
    quality-contract
)

luax_add_python_contract(source_readiness_evidence_contract
    tools/test_verify_source_readiness_evidence.py
    quality-contract
)

luax_add_python_contract(release_body_consumer_contract
    tools/test_build_release_body.py
    quality-contract
)

luax_add_python_contract(release_tag_identity_contract
    tools/test_verify_release_tag.py
    quality-contract
)

luax_add_python_contract(workflow_evidence_writer_contract
    tools/test_write_workflow_evidence.py
    quality-contract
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
    NAME luax_language_semantics_verifier_unit_contract
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/test_verify_language_semantics.py
)
set_tests_properties(luax_language_semantics_verifier_unit_contract PROPERTIES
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
    NAME luax_language_semantics_declaration_contract
    COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_language_semantics.py
        --root ${CMAKE_CURRENT_SOURCE_DIR}
)
set_tests_properties(luax_language_semantics_declaration_contract PROPERTIES
    DEPENDS "luax_language_semantics_contract;luax_language_semantics_verifier_unit_contract;cost_model_identity_contract"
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
