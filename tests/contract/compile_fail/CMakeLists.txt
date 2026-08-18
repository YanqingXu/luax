cmake_minimum_required(VERSION 3.20)
project(luax_unsafe_handle LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(luax_unsafe_handle unsafe_handle.cpp)
target_include_directories(luax_unsafe_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_executable(luax_unsafe_function_handle unsafe_function_handle.cpp)
target_include_directories(luax_unsafe_function_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_executable(luax_unsafe_host_callback unsafe_host_callback.cpp)
target_include_directories(luax_unsafe_host_callback PRIVATE "${LUAX_SOURCE_DIR}/include")

add_executable(luax_unsafe_byte_io unsafe_byte_io.cpp)
target_include_directories(luax_unsafe_byte_io PRIVATE "${LUAX_SOURCE_DIR}/include")

add_executable(luax_unsafe_binary_sink unsafe_binary_sink.cpp)
target_include_directories(luax_unsafe_binary_sink PRIVATE "${LUAX_SOURCE_DIR}/include")

add_executable(luax_unsafe_execution_observer unsafe_execution_observer.cpp)
target_include_directories(luax_unsafe_execution_observer PRIVATE "${LUAX_SOURCE_DIR}/include")

add_executable(luax_unsafe_memory_resource unsafe_memory_resource.cpp)
target_include_directories(luax_unsafe_memory_resource PRIVATE "${LUAX_SOURCE_DIR}/include")
