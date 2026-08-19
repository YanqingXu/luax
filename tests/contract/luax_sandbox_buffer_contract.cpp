#include <luax/Runtime.hpp>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax sandbox/buffer contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition)
        fail(message);
}

void requireCode(const auto& result, luax::ErrorCode code, const std::string& message) {
    require(!result && result.error().code() == code, message);
}

luax::FunctionHandle find(luax::Isolate isolate, luax::ModuleHandle module, std::string_view name) {
    auto function = isolate.findFunction(module, name);
    require(function.has_value(), std::string(name) + " lookup");
    return *function;
}

void verifyStrictSandboxAndBuffer() {
    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "strict runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "strict isolate creation");

    requireCode(isolate->compile("implicit = 1 return implicit", "=(implicit-global)"),
                luax::ErrorCode::code_generation_error, "ordinary implicit global is rejected at compilation");
    requireCode(isolate->compile("function outer() function leaked() return 1 end end", "=(nested-global)"),
                luax::ErrorCode::code_generation_error, "nested implicit global function is rejected");

    auto module = isolate->compile(R"lua(
        function exercise(input)
            local value = buffer.create(16)
            buffer.writei64(value, 0, -9223372036854775807)
            buffer.writef64(value, 8, 1.5)
            local echoed = echo_buffer(input)
            return buffer.readi64(value, 0), buffer.readf64(value, 8),
                buffer.len(echoed), buffer.readu8(echoed, 0), value
        end
        function mutate_library() math.abs = nil end
        function mutate_environment() _G.secret = 1 end
        function out_of_bounds() return buffer.readi64(buffer.create(4), 0) end
        return true
    )lua",
                                   "=(sandbox-buffer)");
    require(module.has_value(), "strict module compilation");

    auto echo = isolate->registerHostFunction(
        *module, "echo_buffer",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
                if (arguments.size() != 1 || arguments[0].bufferIf() == nullptr) {
                    return std::unexpected(luax::Error(luax::ErrorCode::unsupported_value, luax::ErrorPhase::execution,
                                                       "echo_buffer expects one buffer"));
                }
                std::vector<luax::OwnedValue> values;
                values.push_back(luax::OwnedValue::buffer(*arguments[0].bufferIf()));
                return luax::HostStep::completed(std::move(values));
            }));
    require(echo.has_value(), "module-local Host buffer binding");
    require(isolate->call(*module).has_value(), "strict module initialization");

    luax::Buffer input{std::byte{0xab}, std::byte{0xcd}, std::byte{0xef}};
    const luax::OwnedValue inputValue = luax::OwnedValue::buffer(input);
    const std::array arguments{inputValue.view()};
    auto exercised = isolate->call(find(*isolate, *module, "exercise"), arguments);
    require(exercised && exercised->values.size() == 5, "buffer exercise result count");
    require(exercised->values[0].integerIf() != nullptr && *exercised->values[0].integerIf() == -9223372036854775807LL,
            "buffer signed little-endian integer round trip");
    require(exercised->values[1].numberIf() != nullptr && *exercised->values[1].numberIf() == 1.5,
            "buffer floating-point bit round trip");
    require(exercised->values[2].integerIf() != nullptr && *exercised->values[2].integerIf() == 3,
            "Host buffer result remains a script buffer");
    require(exercised->values[3].integerIf() != nullptr && *exercised->values[3].integerIf() == 0xab,
            "Host buffer bytes remain exact");
    require(exercised->values[4].bufferIf() != nullptr && exercised->values[4].bufferIf()->size() == 16,
            "script buffer detaches through OwnedValue");

    auto direct = isolate->call(*echo, arguments);
    require(direct && direct->values.size() == 1 && direct->values[0].bufferIf() != nullptr &&
                *direct->values[0].bufferIf() == input,
            "direct Host buffer call copies exact bytes");
    requireCode(isolate->call(find(*isolate, *module, "mutate_library")), luax::ErrorCode::runtime_error,
                "readonly standard library rejects mutation");
    requireCode(isolate->call(find(*isolate, *module, "mutate_environment")), luax::ErrorCode::runtime_error,
                "safe module environment rejects implicit writes through _G");
    requireCode(isolate->call(find(*isolate, *module, "out_of_bounds")), luax::ErrorCode::runtime_error,
                "buffer bounds are checked");

    auto peer = isolate->compile("function absent() return echo_buffer end return true", "=(safe-env-peer)");
    require(peer && isolate->call(*peer), "peer module initialization");
    auto absent = isolate->call(find(*isolate, *peer, "absent"));
    require(absent && absent->values.size() == 1 && absent->values[0].isNil(), "Host capabilities remain module-local");

    auto collision = isolate->compile("function collision() return 1 end return true", "=(protected-host)");
    require(collision.has_value(), "protected Host collision module compilation");
    auto protectedHost = isolate->registerHostFunction(
        *collision, "collision",
        luax::HostFunction([](luax::HostCallContext&, std::span<const luax::ValueView>)
                               -> luax::Result<luax::HostStep> { return luax::HostStep::completed(); }));
    require(protectedHost.has_value(), "protected Host binding registration");
    requireCode(isolate->call(*collision), luax::ErrorCode::runtime_error,
                "script export cannot replace a protected Host capability");

    require(isolate->close().has_value(), "strict isolate close");
    require((*runtime)->shutdown().has_value(), "strict runtime shutdown");
}

void verifyBufferBoundaryLimit() {
    luax::RuntimeConfig config;
    config.maxArgumentBufferBytes = 2;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "bounded runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "bounded isolate creation");
    auto module =
        isolate->compile("function accept(value) return buffer.len(value) end return true", "=(buffer-limit)");
    require(module && isolate->call(*module), "bounded module initialization");
    const luax::OwnedValue input = luax::OwnedValue::buffer(luax::Buffer{std::byte{1}, std::byte{2}, std::byte{3}});
    const std::array arguments{input.view()};
    requireCode(isolate->call(find(*isolate, *module, "accept"), arguments), luax::ErrorCode::resource_limit,
                "public buffer argument byte limit");
    require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "bounded runtime shutdown");
}

} // namespace

int main() {
    verifyStrictSandboxAndBuffer();
    verifyBufferBoundaryLimit();
    std::cout << "Luax LUX-405 sandbox/buffer contract passed\n";
    return 0;
}
