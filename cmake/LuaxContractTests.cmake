# 源码合同和工具合同共用解释器与仓库工作目录。
# 各测试特有的参数和标签在调用处指定。
function(luax_add_python_contract test_name script labels)
    add_test(NAME "${test_name}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/${script}" ${ARGN}
    )
    set_tests_properties("${test_name}" PROPERTIES
        LABELS "${labels}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endfunction()

# 保留每个合同的链接边界；仅复用目标与 CTest 的登记机制。
function(luax_add_native_contract test_name)
    cmake_parse_arguments(PARSE_ARGV 1 contract "RUNTIME_STACK" "TIMEOUT;LABELS"
        "SOURCES;LINK;INCLUDES")
    if(contract_UNPARSED_ARGUMENTS OR NOT contract_SOURCES)
        message(FATAL_ERROR "Invalid native contract arguments for ${test_name}")
    endif()
    add_executable(${test_name} ${contract_SOURCES})
    if(contract_LINK)
        target_link_libraries(${test_name} PRIVATE ${contract_LINK})
    endif()
    if(contract_INCLUDES)
        target_include_directories(${test_name} PRIVATE ${contract_INCLUDES})
    endif()
    lua_configure_target_warnings(${test_name})
    if(contract_RUNTIME_STACK)
        lua_configure_runtime_stack(${test_name})
    endif()
    add_test(NAME ${test_name} COMMAND $<TARGET_FILE:${test_name}>)
    set_tests_properties(${test_name} PROPERTIES LABELS "${contract_LABELS}")
    if(contract_TIMEOUT)
        set_tests_properties(${test_name} PROPERTIES TIMEOUT "${contract_TIMEOUT}")
    endif()
endfunction()

function(luax_expect_compile_failure result_variable build_subdirectory fixture message)
    get_property(control_checked GLOBAL PROPERTY LUAX_COMPILE_CONTROL_PASSED)
    if(NOT control_checked)
        try_compile(control_compiles
            "${CMAKE_CURRENT_BINARY_DIR}/luax-positive-compile-control"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail"
            luax_unsafe_handle luax_compile_contract_control
            CMAKE_FLAGS "-DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE control_diagnostic)
        if(NOT control_compiles)
            message(FATAL_ERROR "Public SDK compile control failed:\n${control_diagnostic}")
        endif()
        set_property(GLOBAL PROPERTY LUAX_COMPILE_CONTROL_PASSED TRUE)
    endif()
    get_filename_component(fixture_name "${fixture}" NAME_WE)
    try_compile(${result_variable}
        "${CMAKE_CURRENT_BINARY_DIR}/${build_subdirectory}"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail"
        luax_unsafe_handle "luax_${fixture_name}"
        CMAKE_FLAGS "-DLUAX_SOURCE_DIR:PATH=${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE diagnostic)
    if(${result_variable})
        message(FATAL_ERROR "${message}:\n${diagnostic}")
    endif()
    set(${result_variable} FALSE PARENT_SCOPE)
    # 配置图记录实际执行的结果，门禁不再依赖 try_compile 的拼写。
    _luax_graph_quote(source "${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/compile_fail/${fixture}")
    _luax_graph_quote(name "luax_${fixture_name}")
    set_property(GLOBAL APPEND PROPERTY LUAX_COMPILE_FAILURE_CONTRACTS
        "{\"name\": ${name}, \"source\": ${source}, \"phase\": \"compile\", \"compiled\": false}")
endfunction()
