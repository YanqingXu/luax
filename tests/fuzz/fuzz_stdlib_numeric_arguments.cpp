#include <luax/Runtime.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (data == nullptr || size < 1) {
        return 0;
    }

    double first = 0.0;
    double second = 0.0;
    if (size >= 1 + sizeof(first)) {
        std::memcpy(&first, data + 1, sizeof(first));
    }
    if (size >= 1 + sizeof(first) + sizeof(second)) {
        std::memcpy(&second, data + 1 + sizeof(first), sizeof(second));
    }

    constexpr std::string_view source = R"lua(
function fuzz_numeric(operation, first, second)
    local values = {1, 2, 3}
    operation = operation % 12
    if operation == 0 then return string.sub("abcdef", first, second) end
    if operation == 1 then return string.rep("x", first) end
    if operation == 2 then return string.byte("abcdef", first, second) end
    if operation == 3 then return string.char(first, second) end
    if operation == 4 then return string.find("abcdef", "b", first, true) end
    if operation == 5 then return string.format("%*.*f", first, second, 1.0) end
    if operation == 6 then table.insert(values, first, second); return values end
    if operation == 7 then return table.remove(values, first) end
    if operation == 8 then return table.concat(values, ",", first, second) end
    if operation == 9 then return table.unpack(values, first, second) end
    if operation == 10 then return math.random(first, second) end
    return math.ldexp(first, second)
end
)lua";

    try {
        auto runtime = luax::Runtime::create();
        if (!runtime) {
            return 0;
        }
        auto isolate = (*runtime)->createIsolate();
        if (!isolate) {
            return 0;
        }
        auto module = isolate->compile(source, "=fuzz_stdlib_numeric_arguments");
        if (!module || !isolate->call(*module)) {
            return 0;
        }
        auto function = isolate->findFunction(*module, "fuzz_numeric");
        if (!function) {
            return 0;
        }

        const std::array owned{
            luax::OwnedValue::integer(static_cast<std::int64_t>(data[0])),
            luax::OwnedValue::number(first),
            luax::OwnedValue::number(second),
        };
        const std::array arguments{owned[0].view(), owned[1].view(), owned[2].view()};
        luax::ExecutionOptions options;
        options.limits.instructionBudget = 10'000;
        options.limits.nativeWorkBudget = 10'000;
        (void)isolate->call(*function, arguments, std::move(options));
        (void)isolate->close();
        (void)(*runtime)->shutdown();
    } catch (...) {
        // Invalid numeric library arguments are expected and must fail closed.
    }
    return 0;
}
