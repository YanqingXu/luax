cmake_minimum_required(VERSION 3.20)
project(luax_unsafe_handle LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(luax_unsafe_handle STATIC unsafe_handle.cpp)
target_include_directories(luax_unsafe_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_unsafe_function_handle STATIC unsafe_function_handle.cpp)
target_include_directories(luax_unsafe_function_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_unsafe_host_callback STATIC unsafe_host_callback.cpp)
target_include_directories(luax_unsafe_host_callback PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_unsafe_byte_io STATIC unsafe_byte_io.cpp)
target_include_directories(luax_unsafe_byte_io PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_unsafe_binary_sink STATIC unsafe_binary_sink.cpp)
target_include_directories(luax_unsafe_binary_sink PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_unsafe_execution_observer STATIC unsafe_execution_observer.cpp)
target_include_directories(luax_unsafe_execution_observer PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_unsafe_memory_resource STATIC unsafe_memory_resource.cpp)
target_include_directories(luax_unsafe_memory_resource PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_generic_lambda_requires_signature STATIC bind_generic_lambda_requires_signature.cpp)
target_include_directories(luax_bind_generic_lambda_requires_signature PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_overloaded_callable_requires_signature STATIC bind_overloaded_callable_requires_signature.cpp)
target_include_directories(luax_bind_overloaded_callable_requires_signature PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_raw_pointer_codec STATIC bind_raw_pointer_codec.cpp)
target_include_directories(luax_bind_raw_pointer_codec PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_shared_pointer_codec STATIC bind_shared_pointer_codec.cpp)
target_include_directories(luax_bind_shared_pointer_codec PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_class_raw_pointer_handle STATIC bind_class_raw_pointer_handle.cpp)
target_include_directories(luax_bind_class_raw_pointer_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_class_shared_pointer_handle STATIC bind_class_shared_pointer_handle.cpp)
target_include_directories(luax_bind_class_shared_pointer_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_class_immutable_mutation STATIC bind_class_immutable_mutation.cpp)
target_include_directories(luax_bind_class_immutable_mutation PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_member_function_requires_handle STATIC bind_member_function_requires_handle.cpp)
target_include_directories(luax_bind_member_function_requires_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_call_as_borrowed_result STATIC bind_call_as_borrowed_result.cpp)
target_include_directories(luax_bind_call_as_borrowed_result PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_empty_overload STATIC bind_empty_overload.cpp)
target_include_directories(luax_bind_empty_overload PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_overload_generic_requires_signatures STATIC bind_overload_generic_requires_signatures.cpp)
target_include_directories(luax_bind_overload_generic_requires_signatures PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_overload_member_requires_handle STATIC bind_overload_member_requires_handle.cpp)
target_include_directories(luax_bind_overload_member_requires_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_async_raw_host_suspend STATIC bind_async_raw_host_suspend.cpp)
target_include_directories(luax_bind_async_raw_host_suspend PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_async_unapproved_task STATIC bind_async_unapproved_task.cpp)
target_include_directories(luax_bind_async_unapproved_task PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_async_borrowed_completion STATIC bind_async_borrowed_completion.cpp)
target_include_directories(luax_bind_async_borrowed_completion PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_async_completion_object_handle STATIC bind_async_completion_object_handle.cpp)
target_include_directories(luax_bind_async_completion_object_handle PRIVATE "${LUAX_SOURCE_DIR}/include")

add_library(luax_bind_async_completion_direct_packet STATIC bind_async_completion_direct_packet.cpp)
target_include_directories(luax_bind_async_completion_direct_packet PRIVATE "${LUAX_SOURCE_DIR}/include")

# Only compile/archive: undefined runtime symbols must not satisfy a negative contract.
add_library(luax_compile_contract_control STATIC control.cpp)
target_include_directories(luax_compile_contract_control PRIVATE "${LUAX_SOURCE_DIR}/include")
