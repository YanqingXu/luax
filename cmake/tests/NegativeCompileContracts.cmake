luax_expect_compile_failure(LUAX_UNSAFE_HANDLE_CONSTRUCTION_COMPILES
    luax-compile-fail unsafe_handle.cpp
    "ModuleHandle raw identity construction unexpectedly compiled")

luax_expect_compile_failure(LUAX_UNSAFE_FUNCTION_HANDLE_CONSTRUCTION_COMPILES
    luax-function-compile-fail unsafe_function_handle.cpp
    "FunctionHandle raw identity construction unexpectedly compiled")

luax_expect_compile_failure(LUAX_UNSAFE_HOST_CALLBACK_COMPILES
    luax-host-compile-fail unsafe_host_callback.cpp
    "A raw-pointer Host callback unexpectedly compiled")

luax_expect_compile_failure(LUAX_UNSAFE_BYTE_IO_COMPILES
    luax-byte-io-compile-fail unsafe_byte_io.cpp
    "A raw-pointer byte-I/O callback unexpectedly compiled")

luax_expect_compile_failure(LUAX_UNSAFE_BINARY_SINK_COMPILES
    luax-binary-sink-compile-fail unsafe_binary_sink.cpp
    "A raw-pointer binary sink unexpectedly compiled")

luax_expect_compile_failure(LUAX_UNSAFE_EXECUTION_OBSERVER_COMPILES
    luax-execution-observer-compile-fail unsafe_execution_observer.cpp
    "A raw-pointer execution observer unexpectedly compiled")

luax_expect_compile_failure(LUAX_UNSAFE_MEMORY_RESOURCE_COMPILES
    luax-memory-resource-compile-fail unsafe_memory_resource.cpp
    "A lua_Alloc-style memory callback unexpectedly compiled")

luax_expect_compile_failure(LUAX_BIND_GENERIC_LAMBDA_INFERENCE_COMPILES
    luax-bind-generic-compile-fail bind_generic_lambda_requires_signature.cpp
    "A generic lambda unexpectedly received inferred FunctionTraits")

luax_expect_compile_failure(LUAX_BIND_OVERLOADED_CALLABLE_INFERENCE_COMPILES
    luax-bind-overloaded-compile-fail bind_overloaded_callable_requires_signature.cpp
    "An overloaded function object unexpectedly received inferred FunctionTraits")

luax_expect_compile_failure(LUAX_BIND_RAW_POINTER_CODEC_COMPILES
    luax-bind-raw-pointer-codec-compile-fail bind_raw_pointer_codec.cpp
    "A raw pointer unexpectedly received a public ValueCodec")

luax_expect_compile_failure(LUAX_BIND_SHARED_POINTER_CODEC_COMPILES
    luax-bind-shared-pointer-codec-compile-fail bind_shared_pointer_codec.cpp
    "A shared_ptr unexpectedly received a public ValueCodec")

luax_expect_compile_failure(LUAX_BIND_CLASS_RAW_POINTER_HANDLE_COMPILES
    luax-bind-class-raw-pointer-compile-fail bind_class_raw_pointer_handle.cpp
    "A raw pointer unexpectedly received a ClassBuilder handle contract")

luax_expect_compile_failure(LUAX_BIND_CLASS_SHARED_POINTER_HANDLE_COMPILES
    luax-bind-class-shared-pointer-compile-fail bind_class_shared_pointer_handle.cpp
    "A shared_ptr unexpectedly received a ClassBuilder handle contract")

luax_expect_compile_failure(LUAX_BIND_CLASS_IMMUTABLE_MUTATION_COMPILES
    luax-bind-class-immutable-mutation-compile-fail bind_class_immutable_mutation.cpp
    "An ImmutableResourceHandle unexpectedly bound a mutating member")

luax_expect_compile_failure(LUAX_BIND_MEMBER_FUNCTION_LOWERING_COMPILES
    luax-bind-member-function-compile-fail bind_member_function_requires_handle.cpp
    "A member function pointer unexpectedly bypassed handle-based class binding")

luax_expect_compile_failure(LUAX_BIND_BORROWED_CALL_RESULT_COMPILES
    luax-bind-borrowed-result-compile-fail bind_call_as_borrowed_result.cpp
    "callAs unexpectedly allowed a borrowed result to escape CallResult storage")

luax_expect_compile_failure(LUAX_BIND_EMPTY_OVERLOAD_COMPILES
    luax-bind-empty-overload-compile-fail bind_empty_overload.cpp
    "An empty deterministic overload set unexpectedly compiled")

luax_expect_compile_failure(LUAX_BIND_OVERLOAD_GENERIC_INFERENCE_COMPILES
    luax-bind-overload-generic-compile-fail bind_overload_generic_requires_signatures.cpp
    "A generic overload candidate unexpectedly compiled without an explicit signature")

luax_expect_compile_failure(LUAX_BIND_OVERLOAD_MEMBER_FUNCTION_COMPILES
    luax-bind-overload-member-compile-fail bind_overload_member_requires_handle.cpp
    "An overload member-function candidate unexpectedly bypassed handle-based class binding")

luax_expect_compile_failure(LUAX_BIND_ASYNC_RAW_HOST_SUSPEND_COMPILES
    luax-bind-async-raw-suspend-compile-fail bind_async_raw_host_suspend.cpp
    "A synchronous Bind return unexpectedly forged HostSuspend without AsyncReturnCodec approval")

luax_expect_compile_failure(LUAX_BIND_ASYNC_UNAPPROVED_TASK_COMPILES
    luax-bind-async-unapproved-task-compile-fail bind_async_unapproved_task.cpp
    "An unapproved Task unexpectedly received structured-async Bind lowering")

luax_expect_compile_failure(LUAX_BIND_ASYNC_BORROWED_COMPLETION_COMPILES
    luax-bind-async-borrowed-completion-compile-fail bind_async_borrowed_completion.cpp
    "An async Task unexpectedly published a borrowed completion type")

luax_expect_compile_failure(LUAX_BIND_ASYNC_COMPLETION_OBJECT_HANDLE_COMPILES
    luax-bind-async-completion-object-handle-compile-fail bind_async_completion_object_handle.cpp
    "A bound object handle unexpectedly crossed the detached async completion boundary")

luax_expect_compile_failure(LUAX_BIND_ASYNC_COMPLETION_DIRECT_PACKET_COMPILES
    luax-bind-async-completion-direct-packet-compile-fail bind_async_completion_direct_packet.cpp
    "An unvalidated detached async completion packet was directly constructible")
