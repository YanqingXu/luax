#include <luax/Runtime.hpp>

#include <array>
#include <iostream>
#include <span>
#include <string>

int main() {
    auto runtime = luax::Runtime::create();
    if (!runtime) {
        std::cerr << runtime.error().message() << '\n';
        return 1;
    }

    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        std::cerr << isolate.error().message() << '\n';
        return 1;
    }
    auto initialMemory = isolate->memorySnapshot();
    if (!initialMemory || initialMemory->generation.liveBytes == 0) {
        std::cerr << "Luax isolate memory ledger is unavailable\n";
        return 1;
    }

    // Each module owns its environment; both Host functions and standard libraries
    // cross typed boundaries instead of a raw VM stack.
    auto module = isolate->compile("function describe(answer, label) "
                                   "  return host_describe(integer.add(answer, 1), label) "
                                   "end "
                                   "return true",
                                   "=(embedding)");
    if (!module) {
        std::cerr << module.error().message() << '\n';
        return 1;
    }

    auto host = isolate->registerHostFunction(
        *module, "host_describe",
        luax::HostFunction([](luax::HostCallContext& context,
                              std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            if (context.functionName() != "host_describe" || arguments.size() != 2 ||
                arguments[0].integerIf() == nullptr || arguments[1].stringIf() == nullptr) {
                return std::unexpected(luax::Error(luax::ErrorCode::invalid_argument, luax::ErrorPhase::execution,
                                                   "host_describe expects an integer and a string"));
            }
            return luax::HostStep::completed({
                luax::OwnedValue::integer(*arguments[0].integerIf()),
                luax::OwnedValue::string(*arguments[1].stringIf() + "-host"),
            });
        }));
    if (!host) {
        std::cerr << host.error().message() << '\n';
        return 1;
    }

    auto initialized = isolate->call(*module);
    if (!initialized || initialized->values.size() != 1 || initialized->values[0].booleanIf() == nullptr ||
        !*initialized->values[0].booleanIf()) {
        if (!initialized) {
            std::cerr << initialized.error().message() << '\n';
        }
        return 1;
    }

    auto describe = isolate->findFunction(*module, "describe");
    if (!describe) {
        std::cerr << describe.error().message() << '\n';
        return 1;
    }

    const std::array argumentValues{
        luax::OwnedValue::integer(41),
        luax::OwnedValue::string("luax"),
    };
    const std::array arguments{argumentValues[0].view(), argumentValues[1].view()};
    auto result = isolate->call(*describe, arguments);
    if (!result) {
        std::cerr << result.error().message() << '\n';
        return 1;
    }
    if (result->values.size() != 2 || result->values[0].integerIf() == nullptr ||
        *result->values[0].integerIf() != 42 || result->values[1].stringIf() == nullptr ||
        *result->values[1].stringIf() != "luax-host") {
        std::cerr << "unexpected typed embedding result\n";
        return 1;
    }

    auto memory = isolate->memorySnapshot();
    if (!memory || memory->generation.peakBytes < memory->generation.liveBytes) {
        return 1;
    }
    std::cout << "Luax returned " << *result->values[0].integerIf() << " and " << *result->values[1].stringIf()
              << " (generation peak bytes: " << memory->generation.peakBytes << ")\n";
    if (!isolate->close()) {
        return 1;
    }
    return (*runtime)->shutdown() ? 0 : 1;
}
