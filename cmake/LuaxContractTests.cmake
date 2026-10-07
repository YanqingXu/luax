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
