if(NOT DEFINED PROJECT_BUILD_DIR OR NOT DEFINED PROJECT_SOURCE_DIR OR
   NOT DEFINED PYTHON_EXECUTABLE OR NOT DEFINED LUAX_SYMBOL_TOOL OR
   NOT DEFINED LUAX_SYMBOL_FORMAT OR
   NOT DEFINED LUAX_EXPECTED_SOURCE_REVISION OR
   NOT DEFINED LUAX_EXPECTED_RELEASE_TAG OR NOT DEFINED LUAX_EXPECTED_VERSION)
    message(FATAL_ERROR
        "PROJECT_BUILD_DIR, PROJECT_SOURCE_DIR, PYTHON_EXECUTABLE and Luax symbol contract inputs are required"
    )
endif()

if(NOT DEFINED TEST_CONFIGURATION OR TEST_CONFIGURATION STREQUAL "")
    set(TEST_CONFIGURATION Release)
endif()

set(prefix "${PROJECT_BUILD_DIR}/package-test/${TEST_CONFIGURATION}/luax-prefix")
string(MD5 consumer_variant
    "${LUAX_CONSUMER_CXX_COMPILER};${LUAX_CONSUMER_CXX_FLAGS};${LUAX_CONSUMER_SANITIZER};${LUAX_CONSUMER_COVERAGE}"
)
set(consumer_build
    "${PROJECT_BUILD_DIR}/package-test/${TEST_CONFIGURATION}/luax-consumer-${consumer_variant}"
)
set(consumer_sanitizer_argument "-DLUAX_CONSUMER_SANITIZER=${LUAX_CONSUMER_SANITIZER}")
set(consumer_coverage_argument "-DLUAX_CONSUMER_COVERAGE=${LUAX_CONSUMER_COVERAGE}")
set(consumer_compiler_argument "-DCMAKE_CXX_COMPILER=${LUAX_CONSUMER_CXX_COMPILER}")
set(consumer_flags_argument "-DCMAKE_CXX_FLAGS=${LUAX_CONSUMER_CXX_FLAGS}")

execute_process(
    COMMAND "${CMAKE_COMMAND}" --install "${PROJECT_BUILD_DIR}" --config "${TEST_CONFIGURATION}" --prefix "${prefix}"
    RESULT_VARIABLE install_result
    OUTPUT_VARIABLE install_output
    ERROR_VARIABLE install_error
)
if(NOT install_result EQUAL 0)
    message(FATAL_ERROR "SDK install failed:\n${install_output}\n${install_error}")
endif()

execute_process(
    COMMAND "${PYTHON_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tools/verify_luax_installed_sdk.py"
        --prefix "${prefix}"
        --tool "${LUAX_SYMBOL_TOOL}"
        --format "${LUAX_SYMBOL_FORMAT}"
    RESULT_VARIABLE luax_sdk_contract_result
    OUTPUT_VARIABLE luax_sdk_contract_output
    ERROR_VARIABLE luax_sdk_contract_error
)
if(NOT luax_sdk_contract_result EQUAL 0)
    message(FATAL_ERROR
        "Installed Luax SDK contract failed:\n${luax_sdk_contract_output}\n${luax_sdk_contract_error}"
    )
endif()

# C 编译器必须能基于包元数据完成配置，但不得编译任何
# Luax 公开头文件。这证明安装后的 SDK 没有意外暴露
# 兼容 C 的嵌入接口；下方的成功 C++23 使用方测试则证明
# 包本身仍然可用。
set(pure_c_build
    "${PROJECT_BUILD_DIR}/package-test/${TEST_CONFIGURATION}/luax-pure-c-consumer-${consumer_variant}"
)
execute_process(
    COMMAND "${CMAKE_COMMAND}"
        -S "${PROJECT_SOURCE_DIR}/tests/packaging/pure_c_consumer"
        -B "${pure_c_build}"
        -DLUAX_PACKAGE_ROOT=${prefix}
        -DCMAKE_FIND_USE_PACKAGE_REGISTRY=FALSE
        -DCMAKE_FIND_PACKAGE_NO_PACKAGE_REGISTRY=TRUE
    RESULT_VARIABLE pure_c_configure_result
    OUTPUT_VARIABLE pure_c_configure_output
    ERROR_VARIABLE pure_c_configure_error
)
if(NOT pure_c_configure_result EQUAL 0)
    message(FATAL_ERROR
        "Pure C negative consumer must configure before its compile failure:\n"
        "${pure_c_configure_output}\n${pure_c_configure_error}"
    )
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${pure_c_build}" --config "${TEST_CONFIGURATION}"
    RESULT_VARIABLE pure_c_build_result
    OUTPUT_VARIABLE pure_c_build_output
    ERROR_VARIABLE pure_c_build_error
)
if(pure_c_build_result EQUAL 0)
    message(FATAL_ERROR
        "A pure C consumer unexpectedly compiled Luax public headers:\n"
        "${pure_c_build_output}\n${pure_c_build_error}"
    )
endif()
set(pure_c_failure "${pure_c_build_output}\n${pure_c_build_error}")
string(FIND "${pure_c_failure}"
    "LUAX_REQUIRES_CPP: Luax public headers require a C++ compiler."
    pure_c_boundary_diagnostic
)
if(NOT pure_c_failure MATCHES "main\\.c" OR
   pure_c_boundary_diagnostic EQUAL -1)
    message(FATAL_ERROR
        "Pure C consumer failed for an unrelated reason instead of the Luax C++ header boundary:\n"
        "${pure_c_failure}"
    )
endif()

if(EXPECT_LUAX_CLI)
    if(WIN32)
        set(luax_cli "${prefix}/bin/luax.exe")
        set(luax_compiler_tool "${prefix}/bin/luaxc.exe")
        set(luax_bytecode_tool "${prefix}/bin/luax-bytecode.exe")
        set(luax_bundle_tool "${prefix}/bin/luax-bundle.exe")
        set(luax_api_gen_tool "${prefix}/bin/luax-api-gen.exe")
        set(luax_lint_tool "${prefix}/bin/luax-lint.exe")
    else()
        set(luax_cli "${prefix}/bin/luax")
        set(luax_compiler_tool "${prefix}/bin/luaxc")
        set(luax_bytecode_tool "${prefix}/bin/luax-bytecode")
        set(luax_bundle_tool "${prefix}/bin/luax-bundle")
        set(luax_api_gen_tool "${prefix}/bin/luax-api-gen")
        set(luax_lint_tool "${prefix}/bin/luax-lint")
    endif()
    foreach(installed_tool IN ITEMS
        "${luax_cli}" "${luax_compiler_tool}" "${luax_bytecode_tool}" "${luax_bundle_tool}"
        "${luax_api_gen_tool}" "${luax_lint_tool}")
        if(NOT EXISTS "${installed_tool}")
            message(FATAL_ERROR "Installed Luax tool is missing: ${installed_tool}")
        endif()
    endforeach()
    execute_process(
        COMMAND "${luax_cli}" -e "return 42"
        RESULT_VARIABLE luax_cli_result
        OUTPUT_VARIABLE luax_cli_output
        ERROR_VARIABLE luax_cli_error
    )
    if(NOT luax_cli_result EQUAL 0 OR NOT luax_cli_output STREQUAL "42\n")
        message(FATAL_ERROR
            "Installed Luax CLI probe failed:\n${luax_cli_output}\n${luax_cli_error}"
        )
    endif()
    execute_process(
        COMMAND "${luax_compiler_tool}" --version
        RESULT_VARIABLE luax_compiler_tool_result
    )
    execute_process(
        COMMAND "${luax_bytecode_tool}" --version
        RESULT_VARIABLE luax_bytecode_tool_result
    )
    execute_process(
        COMMAND "${luax_bundle_tool}" --version
        RESULT_VARIABLE luax_bundle_tool_result
    )
    execute_process(
        COMMAND "${luax_api_gen_tool}" --version
        RESULT_VARIABLE luax_api_gen_tool_result
    )
    execute_process(
        COMMAND "${luax_lint_tool}" --version
        RESULT_VARIABLE luax_lint_tool_result
    )
    if(NOT luax_compiler_tool_result EQUAL 0 OR NOT luax_bytecode_tool_result EQUAL 0 OR
       NOT luax_bundle_tool_result EQUAL 0 OR NOT luax_api_gen_tool_result EQUAL 0 OR
       NOT luax_lint_tool_result EQUAL 0)
        message(FATAL_ERROR "Installed deterministic artifact tools failed their version probes")
    endif()
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}"
        -S "${PROJECT_SOURCE_DIR}/tests/packaging/consumer"
        -B "${consumer_build}"
        -DCMAKE_BUILD_TYPE=${TEST_CONFIGURATION}
        -DLUAX_PACKAGE_ROOT=${prefix}
        ${consumer_sanitizer_argument}
        ${consumer_coverage_argument}
        ${consumer_compiler_argument}
        "${consumer_flags_argument}"
        -DLUAX_EXPECTED_SOURCE_REVISION=${LUAX_EXPECTED_SOURCE_REVISION}
        -DLUAX_EXPECTED_RELEASE_TAG=${LUAX_EXPECTED_RELEASE_TAG}
        -DCMAKE_FIND_USE_PACKAGE_REGISTRY=FALSE
        -DCMAKE_FIND_PACKAGE_NO_PACKAGE_REGISTRY=TRUE
    RESULT_VARIABLE configure_result
    OUTPUT_VARIABLE configure_output
    ERROR_VARIABLE configure_error
)
if(NOT configure_result EQUAL 0)
    message(FATAL_ERROR "Installed SDK consumer configure failed:\n${configure_output}\n${configure_error}")
endif()

set(consumer_cache "${consumer_build}/CMakeCache.txt")
if(EXISTS "${consumer_cache}")
    file(READ "${consumer_cache}" consumer_cache_contents)
    if(consumer_cache_contents MATCHES "CMAKE_GENERATOR:INTERNAL=Visual Studio")
        set(consumer_projects
            "${consumer_build}/luax_package_consumer.vcxproj"
            "${consumer_build}/luax_production_package_consumer.vcxproj"
            "${consumer_build}/luax_bind_package_consumer.vcxproj"
            "${consumer_build}/luax_bundle_package_consumer.vcxproj"
        )

        file(TO_CMAKE_PATH "${prefix}/include" package_include_directory)
        foreach(consumer_project IN LISTS consumer_projects)
            if(NOT EXISTS "${consumer_project}")
                message(FATAL_ERROR "Expected installed SDK consumer project is missing: ${consumer_project}")
            endif()

            file(READ "${consumer_project}" consumer_project_contents)
            if(consumer_project_contents MATCHES "/external:I")
                message(FATAL_ERROR
                    "Installed SDK include directory is still emitted as /external:I in ${consumer_project}"
                )
            endif()

            set(in_compile_settings FALSE)
            set(found_compile_include FALSE)
            file(STRINGS "${consumer_project}" consumer_project_lines)
            foreach(consumer_project_line IN LISTS consumer_project_lines)
                if(consumer_project_line MATCHES "<ClCompile>")
                    set(in_compile_settings TRUE)
                elseif(consumer_project_line MATCHES "</ClCompile>")
                    set(in_compile_settings FALSE)
                elseif(in_compile_settings)
                    string(REPLACE "\\" "/" normalized_project_line "${consumer_project_line}")
                    string(FIND
                        "${normalized_project_line}"
                        "${package_include_directory}"
                        package_include_index
                    )
                    if(NOT package_include_index EQUAL -1)
                        set(found_compile_include TRUE)
                    endif()
                endif()
            endforeach()
            if(NOT found_compile_include)
                message(FATAL_ERROR
                    "Installed SDK include directory is not a normal compiler include in ${consumer_project}"
                )
            endif()
        endforeach()
    endif()
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${consumer_build}" --config "${TEST_CONFIGURATION}"
    RESULT_VARIABLE build_result
    OUTPUT_VARIABLE build_output
    ERROR_VARIABLE build_error
)
if(NOT build_result EQUAL 0)
    message(FATAL_ERROR "Installed SDK consumer build failed:\n${build_output}\n${build_error}")
endif()

execute_process(
    COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${consumer_build}" -C "${TEST_CONFIGURATION}" --output-on-failure
    RESULT_VARIABLE test_result
    OUTPUT_VARIABLE test_output
    ERROR_VARIABLE test_error
)
if(NOT test_result EQUAL 0)
    message(FATAL_ERROR "Installed SDK consumer test failed:\n${test_output}\n${test_error}")
endif()

# Exercise the actual ZIP consumer used by release packaging. Instrumented SDKs
# keep the direct consumer above, which explicitly supplies sanitizer/coverage flags.
if(NOT LUAX_CONSUMER_SANITIZER AND NOT LUAX_CONSUMER_COVERAGE)
    if(CMAKE_HOST_WIN32)
        set(zip_rid windows-x64)
    else()
        set(zip_rid linux-x64)
    endif()
    set(zip_version "${LUAX_EXPECTED_VERSION}")
    if(NOT LUAX_EXPECTED_RELEASE_TAG STREQUAL "")
        string(SUBSTRING "${LUAX_EXPECTED_RELEASE_TAG}" 1 -1 zip_version)
    endif()
    set(zip_root "lua-cpp-${zip_version}-${zip_rid}")
    set(zip_stage "${PROJECT_BUILD_DIR}/package-test/${TEST_CONFIGURATION}/zip-stage")
    set(zip_archive "${PROJECT_BUILD_DIR}/package-test/${TEST_CONFIGURATION}/${zip_root}.zip")
    file(MAKE_DIRECTORY "${zip_stage}/${zip_root}")
    file(COPY "${prefix}/" DESTINATION "${zip_stage}/${zip_root}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar cf "${zip_archive}" --format=zip "${zip_root}"
        WORKING_DIRECTORY "${zip_stage}"
        RESULT_VARIABLE zip_result
        ERROR_VARIABLE zip_error
    )
    if(NOT zip_result EQUAL 0)
        message(FATAL_ERROR "Installed SDK ZIP creation failed: ${zip_error}")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env
            "CXX=${LUAX_CONSUMER_CXX_COMPILER}"
            "CXXFLAGS=${LUAX_CONSUMER_CXX_FLAGS}"
            "${PYTHON_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tools/verify_release_package_consumer.py"
            --archive "${zip_archive}"
            --expected-version "${zip_version}"
            --expected-rid "${zip_rid}"
            --expected-commit "${LUAX_EXPECTED_SOURCE_REVISION}"
            "--expected-release-tag=${LUAX_EXPECTED_RELEASE_TAG}"
            --consumer-source "${PROJECT_SOURCE_DIR}/tests/packaging/consumer"
            --configuration "${TEST_CONFIGURATION}"
        RESULT_VARIABLE zip_consumer_result
        OUTPUT_VARIABLE zip_consumer_output
        ERROR_VARIABLE zip_consumer_error
    )
    if(NOT zip_consumer_result EQUAL 0)
        message(FATAL_ERROR "Installed SDK ZIP consumer failed:\n${zip_consumer_output}\n${zip_consumer_error}")
    endif()
    message(STATUS "${zip_consumer_output}")
endif()
