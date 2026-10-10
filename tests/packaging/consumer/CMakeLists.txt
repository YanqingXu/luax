cmake_minimum_required(VERSION 3.20)

project(luax_package_consumer LANGUAGES CXX)

if(NOT DEFINED LUAX_PACKAGE_ROOT OR LUAX_PACKAGE_ROOT STREQUAL "")
    message(FATAL_ERROR
        "LUAX_PACKAGE_ROOT is required; the consumer must bind to one extracted package"
    )
endif()

set(_luax_config_directory "${LUAX_PACKAGE_ROOT}/lib/cmake/Luax")
if(NOT EXISTS "${_luax_config_directory}/LuaxConfig.cmake")
    message(FATAL_ERROR
        "The extracted package has no LuaxConfig.cmake: ${_luax_config_directory}"
    )
endif()
set(Luax_DIR "${_luax_config_directory}" CACHE PATH
    "Exact extracted Luax package config directory" FORCE
)
find_package(Luax 0.1 CONFIG REQUIRED
    PATHS "${_luax_config_directory}"
    NO_DEFAULT_PATH
)
string(LENGTH "${LUAX_EXPECTED_SOURCE_REVISION}" _luax_expected_revision_length)
if(NOT DEFINED LUAX_EXPECTED_SOURCE_REVISION OR
   NOT _luax_expected_revision_length EQUAL 40 OR
   NOT LUAX_EXPECTED_SOURCE_REVISION MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "LUAX_EXPECTED_SOURCE_REVISION must be an exact lowercase Git SHA")
endif()
unset(_luax_expected_revision_length)
if(NOT Luax_SOURCE_REVISION STREQUAL LUAX_EXPECTED_SOURCE_REVISION)
    message(FATAL_ERROR
        "Installed Luax source revision mismatch: expected "
        "${LUAX_EXPECTED_SOURCE_REVISION}, got ${Luax_SOURCE_REVISION}"
    )
endif()
if(NOT Luax_VERSION STREQUAL "0.1.0")
    message(FATAL_ERROR "Installed Luax package version identity changed: ${Luax_VERSION}")
endif()
if(NOT Luax_RELEASE_TAG STREQUAL LUAX_EXPECTED_RELEASE_TAG)
    message(FATAL_ERROR
        "Installed Luax release tag mismatch: expected '${LUAX_EXPECTED_RELEASE_TAG}', "
        "got '${Luax_RELEASE_TAG}'"
    )
endif()
if(NOT Luax_RELEASE_TAG STREQUAL "" AND
   NOT Luax_RELEASE_TAG MATCHES "^v0\\.1\\.0(-rc\\.[0-9]+)?$")
    message(FATAL_ERROR "Installed Luax release tag is not immutable release syntax")
endif()
file(REAL_PATH "${Luax_DIR}" _luax_resolved_config_directory)
file(REAL_PATH "${_luax_config_directory}" _luax_expected_config_directory)
if(NOT _luax_resolved_config_directory STREQUAL _luax_expected_config_directory)
    message(FATAL_ERROR
        "Luax resolved outside the extracted package: ${_luax_resolved_config_directory}"
    )
endif()

if(TARGET LuaCpp::Lua OR TARGET LuaCpp::Shared)
    message(FATAL_ERROR "find_package(Luax) exposed a deleted LuaCpp compatibility target")
endif()

set(_luax_components Common Ast Bytecode Bundle VM Compiler Host Runtime DevelopmentRuntime Bind)
foreach(_luax_component IN LISTS _luax_components)
    if(NOT TARGET "Luax::${_luax_component}")
        message(FATAL_ERROR "Installed Luax component target is missing: Luax::${_luax_component}")
    endif()

    if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.23")
        get_target_property(_luax_imported_no_system "Luax::${_luax_component}" IMPORTED_NO_SYSTEM)
        if(NOT _luax_imported_no_system)
            message(FATAL_ERROR
                "Luax::${_luax_component} must preserve non-system package include precedence"
            )
        endif()
    endif()
endforeach()

get_target_property(_luax_runtime_links Luax::Runtime INTERFACE_LINK_LIBRARIES)
if(NOT "${_luax_runtime_links}" MATCHES "Luax::Host" OR
   NOT "${_luax_runtime_links}" MATCHES "Luax::Bundle" OR
   "${_luax_runtime_links}" MATCHES "Luax::(Compiler|Ast|DevelopmentRuntime)|LuaCpp::|lua_core")
    message(FATAL_ERROR "Luax::Runtime has an invalid production dependency graph: ${_luax_runtime_links}")
endif()

get_target_property(_luax_development_runtime_links Luax::DevelopmentRuntime INTERFACE_LINK_LIBRARIES)
if(NOT "${_luax_development_runtime_links}" MATCHES "Luax::Compiler" OR
   "${_luax_development_runtime_links}" MATCHES "LuaCpp::|lua_core")
    message(FATAL_ERROR
        "Luax::DevelopmentRuntime has an invalid development dependency graph: ${_luax_development_runtime_links}"
    )
endif()

get_target_property(_luax_bind_links Luax::Bind INTERFACE_LINK_LIBRARIES)
if(NOT "${_luax_bind_links}" MATCHES "(^|;)Luax::Host($|;)" OR
   "${_luax_bind_links}" MATCHES "Luax::(VM|Compiler|Runtime)|LuaCpp::|lua_core|sol2|sol::")
    message(FATAL_ERROR "Luax::Bind has an invalid installed dependency graph: ${_luax_bind_links}")
endif()

if(CMAKE_VERSION VERSION_LESS "3.23")
    get_target_property(_luax_imported_include_directories Luax::Runtime INTERFACE_INCLUDE_DIRECTORIES)
    if(_luax_imported_include_directories)
        message(FATAL_ERROR
            "Luax::Runtime must delegate includes to the CMake 3.20 compatibility provider"
        )
    endif()
    if(NOT _luax_runtime_links MATCHES "_Luax_Runtime_non_system_headers_")
        message(FATAL_ERROR "Luax::Runtime is missing its CMake 3.20 compatibility provider")
    endif()
    get_target_property(_luax_bind_include_directories Luax::Bind INTERFACE_INCLUDE_DIRECTORIES)
    if(_luax_bind_include_directories)
        message(FATAL_ERROR
            "Luax::Bind must delegate includes to the CMake 3.20 compatibility provider"
        )
    endif()
    if(NOT _luax_bind_links MATCHES "_Luax_Bind_non_system_headers_")
        message(FATAL_ERROR "Luax::Bind is missing its CMake 3.20 compatibility provider")
    endif()
endif()

add_executable(luax_package_consumer luax_main.cpp)
target_link_libraries(luax_package_consumer PRIVATE Luax::DevelopmentRuntime Luax::Bind)
add_executable(luax_production_package_consumer production_main.cpp)
target_link_libraries(luax_production_package_consumer
    PRIVATE Luax::Runtime Luax::VM Luax::Host Luax::Bundle
)
add_executable(luax_bind_package_consumer bind_main.cpp)
target_link_libraries(luax_bind_package_consumer PRIVATE Luax::Bind)
add_executable(luax_bundle_package_consumer bundle_main.cpp)
target_link_libraries(luax_bundle_package_consumer PRIVATE Luax::Bundle)
set(_luax_consumer_targets
    luax_package_consumer
    luax_production_package_consumer
    luax_bind_package_consumer
    luax_bundle_package_consumer
)
if(LUAX_CONSUMER_SANITIZER)
    if(NOT LUAX_CONSUMER_SANITIZER MATCHES "^(address|undefined|thread)$")
        message(FATAL_ERROR "Unsupported Luax consumer sanitizer: ${LUAX_CONSUMER_SANITIZER}")
    endif()
    foreach(_luax_consumer IN LISTS _luax_consumer_targets)
        target_compile_options(${_luax_consumer} PRIVATE
            -fsanitize=${LUAX_CONSUMER_SANITIZER}
            -fno-omit-frame-pointer
        )
        target_link_options(${_luax_consumer} PRIVATE
            -fsanitize=${LUAX_CONSUMER_SANITIZER}
            -fno-omit-frame-pointer
        )
    endforeach()
endif()
if(LUAX_CONSUMER_COVERAGE)
    foreach(_luax_consumer IN LISTS _luax_consumer_targets)
        target_compile_options(${_luax_consumer} PRIVATE
            -fprofile-instr-generate
            -fcoverage-mapping
        )
        target_link_options(${_luax_consumer} PRIVATE
            -fprofile-instr-generate
            -fcoverage-mapping
        )
    endforeach()
endif()
if(MSVC)
    foreach(_luax_consumer IN LISTS _luax_consumer_targets)
        target_compile_options(${_luax_consumer} PRIVATE /W4 /WX /permissive- /utf-8)
    endforeach()
else()
    foreach(_luax_consumer IN LISTS _luax_consumer_targets)
        target_compile_options(${_luax_consumer} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endforeach()
endif()

enable_testing()
foreach(_luax_consumer_role IN ITEMS bind bundle)
    get_target_property(_luax_consumer_links luax_${_luax_consumer_role}_package_consumer LINK_LIBRARIES)
    if(_luax_consumer_role STREQUAL "bind")
        set(_luax_expected_link Luax::Bind)
    else()
        set(_luax_expected_link Luax::Bundle)
    endif()
    if(NOT _luax_consumer_links STREQUAL _luax_expected_link)
        message(FATAL_ERROR "Installed ${_luax_consumer_role} consumer must link only to ${_luax_expected_link}")
    endif()
endforeach()
add_test(NAME installed_luax_consumer COMMAND luax_package_consumer)
add_test(NAME installed_luax_production_consumer COMMAND luax_production_package_consumer)
add_test(NAME installed_luax_bind_consumer COMMAND luax_bind_package_consumer)
add_test(NAME installed_luax_bundle_consumer COMMAND luax_bundle_package_consumer)
