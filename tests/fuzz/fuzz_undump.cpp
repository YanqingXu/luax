#include <luax/Runtime.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kMaxInput = 1024 * 1024;
    if (data == nullptr || size > kMaxInput) {
        return 0;
    }

    try {
        luax::RuntimeConfig config;
        config.maxBytecodeBytes = kMaxInput;
        auto runtime = luax::Runtime::create(std::move(config));
        if (!runtime) {
            return 0;
        }
        auto isolate = (*runtime)->createIsolate();
        if (!isolate) {
            return 0;
        }
        const auto bytes = std::span(data, size);
        (void)isolate->loadBytecode(std::as_bytes(bytes), "=fuzz_undump");
        (void)isolate->close();
        (void)(*runtime)->shutdown();
    } catch (...) {
        // The typed load boundary must fail closed for malformed input.
    }
    return 0;
}
