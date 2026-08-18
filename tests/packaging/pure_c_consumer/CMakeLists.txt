cmake_minimum_required(VERSION 3.20)
project(luax_pure_c_consumer LANGUAGES C)

if(NOT DEFINED LUAX_PACKAGE_ROOT)
    message(FATAL_ERROR "LUAX_PACKAGE_ROOT is required")
endif()

find_package(
    Luax CONFIG REQUIRED
    PATHS "${LUAX_PACKAGE_ROOT}/lib/cmake/Luax"
    NO_DEFAULT_PATH
)

get_target_property(luax_include_directories Luax::Runtime INTERFACE_INCLUDE_DIRECTORIES)
if(NOT luax_include_directories)
    message(FATAL_ERROR "Luax::Runtime has no installed public include directory")
endif()

add_executable(luax_pure_c_consumer main.c)
target_include_directories(luax_pure_c_consumer PRIVATE ${luax_include_directories})
