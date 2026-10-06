# Source-level and tool contracts share the same interpreter and repository
# working directory. Keep test-specific arguments and labels at the call site.
function(luax_add_python_contract test_name script labels)
    add_test(NAME "${test_name}"
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/${script}" ${ARGN}
    )
    set_tests_properties("${test_name}" PROPERTIES
        LABELS "${labels}"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endfunction()
