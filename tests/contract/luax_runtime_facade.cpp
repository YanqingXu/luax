#include <luax/Runtime.hpp>

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <type_traits>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax façade contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

} // namespace

int main() {
    static_assert(!std::is_copy_constructible_v<luax::Runtime>);
    static_assert(!std::is_move_constructible_v<luax::Runtime>);
    static_assert(std::is_copy_constructible_v<luax::Isolate>);
    static_assert(std::is_copy_constructible_v<luax::ModuleHandle>);
    static_assert(!std::is_constructible_v<luax::ModuleHandle, std::uint64_t, std::uint32_t, std::uint32_t,
                                           std::uint32_t, std::uint32_t>);

    luax::RuntimeConfig invalidConfig;
    invalidConfig.maxIsolates = 0;
    auto invalidRuntime = luax::Runtime::create(invalidConfig);
    require(!invalidRuntime && invalidRuntime.error().code() == luax::ErrorCode::invalid_argument,
            "zero capacity must be rejected deterministically");

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");

    auto module = isolate->compile("return true, 40 + 2, 'luax'", "=(facade-contract)");
    require(module.has_value() && module->valid(), "compile-and-load returns a valid module handle");

    auto result = isolate->call(*module);
    require(result.has_value(), "module call succeeds");
    require(result->values.size() == 3, "module returns three detached values");
    require(result->values[0].booleanIf() != nullptr && *result->values[0].booleanIf(), "boolean result is preserved");
    require(result->values[1].numberIf() != nullptr && std::abs(*result->values[1].numberIf() - 42.0) < 0.000001,
            "number result is preserved");
    require(result->values[2].stringIf() != nullptr && *result->values[2].stringIf() == "luax",
            "string result is detached from the VM");

    std::array<std::optional<luax::ErrorCode>, 6> foreignThreadCodes;
    luax::Runtime* runtimePointer = runtime->get();
    std::thread foreignThread([&] {
        auto foreignResult = isolate->call(*module);
        require(!foreignResult, "foreign-thread call must fail");
        foreignThreadCodes[0] = foreignResult.error().code();

        auto foreignCompile = isolate->compile("return 1", "=(foreign-thread)");
        require(!foreignCompile, "foreign-thread compile must fail");
        foreignThreadCodes[1] = foreignCompile.error().code();

        auto foreignUnload = isolate->unload(*module);
        require(!foreignUnload, "foreign-thread unload must fail");
        foreignThreadCodes[2] = foreignUnload.error().code();

        auto foreignClose = isolate->close();
        require(!foreignClose, "foreign-thread close must fail");
        foreignThreadCodes[3] = foreignClose.error().code();

        auto foreignIsolate = runtimePointer->createIsolate();
        require(!foreignIsolate, "foreign-thread isolate creation must fail");
        foreignThreadCodes[4] = foreignIsolate.error().code();

        auto foreignShutdown = runtimePointer->shutdown();
        require(!foreignShutdown, "foreign-thread runtime shutdown must fail");
        foreignThreadCodes[5] = foreignShutdown.error().code();
    });
    foreignThread.join();
    for (const auto code : foreignThreadCodes) {
        require(code == luax::ErrorCode::wrong_thread, "every foreign-thread runtime entry returns wrong_thread");
    }
    require(isolate->call(*module).has_value(), "wrong-thread attempt does not poison the isolate");

    auto peerIsolate = (*runtime)->createIsolate();
    require(peerIsolate.has_value(), "same-runtime peer isolate creation");
    auto crossIsolate = peerIsolate->call(*module);
    require(!crossIsolate && crossIsolate.error().code() == luax::ErrorCode::stale_handle,
            "cross-isolate module handles are rejected");

    auto secondRuntime = luax::Runtime::create();
    require(secondRuntime.has_value(), "second runtime creation");
    auto secondIsolate = (*secondRuntime)->createIsolate();
    require(secondIsolate.has_value(), "second isolate creation");
    auto crossRuntime = secondIsolate->call(*module);
    require(!crossRuntime && crossRuntime.error().code() == luax::ErrorCode::stale_handle,
            "cross-runtime module handles are rejected");

    auto syntaxError = isolate->compile("return )", "=(syntax-error)");
    require(!syntaxError && syntaxError.error().code() == luax::ErrorCode::syntax_error &&
                syntaxError.error().location().has_value(),
            "parser failures retain stable code and source location");

    auto runtimeErrorModule = isolate->compile("return 1 + nil", "=(runtime-error)");
    require(runtimeErrorModule.has_value(), "runtime-error fixture compiles");
    auto runtimeError = isolate->call(*runtimeErrorModule);
    require(!runtimeError && runtimeError.error().code() == luax::ErrorCode::runtime_error,
            "VM faults map to runtime_error");

    require(isolate->unload(*module).has_value(), "module unload succeeds");
    auto staleModule = isolate->call(*module);
    require(!staleModule && staleModule.error().code() == luax::ErrorCode::stale_handle,
            "unloaded module generation is stale");

    require(isolate->close().has_value(), "isolate close succeeds");
    auto staleIsolate = isolate->call(*runtimeErrorModule);
    require(!staleIsolate && staleIsolate.error().code() == luax::ErrorCode::stale_handle,
            "closed isolate generation is stale");

    auto secondModule = secondIsolate->compile("return 'before-shutdown'", "=(shutdown)");
    require(secondModule.has_value(), "shutdown fixture compiles");
    require((*secondRuntime)->shutdown().has_value(), "runtime shutdown succeeds");
    auto afterShutdown = secondIsolate->call(*secondModule);
    require(!afterShutdown && afterShutdown.error().code() == luax::ErrorCode::stale_handle,
            "shutdown invalidates isolate and module handles");

    luax::Isolate orphanedIsolate;
    luax::ModuleHandle orphanedModule;
    {
        auto ephemeralRuntime = luax::Runtime::create();
        require(ephemeralRuntime.has_value(), "ephemeral runtime creation");
        auto ephemeralIsolate = (*ephemeralRuntime)->createIsolate();
        require(ephemeralIsolate.has_value(), "ephemeral isolate creation");
        auto ephemeralModule = ephemeralIsolate->compile("return 1", "=(runtime-destruction)");
        require(ephemeralModule.has_value(), "ephemeral module compilation");
        orphanedIsolate = *ephemeralIsolate;
        orphanedModule = *ephemeralModule;
    }
    auto destroyedRuntimeUse = orphanedIsolate.call(orphanedModule);
    require(!destroyedRuntimeUse && destroyedRuntimeUse.error().code() == luax::ErrorCode::stale_handle,
            "runtime destruction leaves outliving handles safely stale");

    require(peerIsolate->close().has_value(), "peer isolate close succeeds");
    require((*runtime)->shutdown().has_value(), "primary runtime shutdown succeeds");
    std::cout << "Luax façade contract passed\n";
    return 0;
}
