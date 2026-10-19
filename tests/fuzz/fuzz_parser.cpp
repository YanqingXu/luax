#include "compiler/parser/parser.hpp"
#include "runtime/runtime_services.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kMaxInput = 1024 * 1024;
    if (data == nullptr || size > kMaxInput) {
        return 0;
    }

    try {
        luax::core::EngineContext context;
        context.resourcePolicy().maxSourceBytes = kMaxInput;
        context.compilationPolicy().maxSourceBytes = kMaxInput;
        luax::core::RuntimeServices services = context.services();
        luax::core::OwnedStr source(reinterpret_cast<const char*>(data), size);
        luax::core::Parser parser(source, services, luax::core::ParserOptions{luax::core::ParseRecoveryMode::StatementBoundary});
        (void)parser.parse();
    } catch (...) {
        // 语法、资源和分配错误均属于预期结果。
    }
    return 0;
}
