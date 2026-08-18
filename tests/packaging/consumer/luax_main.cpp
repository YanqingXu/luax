#include <luax/Runtime.hpp>

#include <array>
#include <cmath>

int main() {
    auto runtime = luax::Runtime::create();
    if (!runtime) {
        return 1;
    }
    auto isolate = (*runtime)->createIsolate();
    if (!isolate) {
        return 2;
    }
    auto module = isolate->compile("function add(left, right) return left + right end "
                                   "function integer_add(left, right) return integer.add(left, right) end "
                                   "function call_host(value) return installed_host(value) end "
                                   "return installed_host(41)",
                                   "=(installed-consumer)");
    if (!module) {
        return 3;
    }
    auto host = isolate->registerHostFunction(
        *module, "installed_host",
        luax::HostFunction([](luax::HostCallContext& context,
                              std::span<const luax::ValueView> arguments) -> luax::Result<luax::HostStep> {
            if (context.functionName() != "installed_host" || arguments.size() != 1 ||
                arguments[0].integerIf() == nullptr) {
                return std::unexpected(luax::Error(luax::ErrorCode::invalid_argument, luax::ErrorPhase::execution,
                                                   "invalid installed Host call"));
            }
            return luax::HostStep::completed({luax::OwnedValue::integer(*arguments[0].integerIf() + 1)});
        }));
    if (!host) {
        return 4;
    }
    auto initialized = isolate->call(*module);
    if (!initialized || initialized->values.size() != 1 || initialized->values[0].integerIf() == nullptr ||
        *initialized->values[0].integerIf() != 42) {
        return 5;
    }
    auto add = isolate->findFunction(*module, "add");
    if (!add) {
        return 6;
    }
    const std::array argumentValues{luax::OwnedValue::number(20), luax::OwnedValue::number(22)};
    const std::array arguments{argumentValues[0].view(), argumentValues[1].view()};
    auto result = isolate->call(*add, arguments);
    if (!result || result->values.size() != 1 || result->values[0].numberIf() == nullptr ||
        std::abs(*result->values[0].numberIf() - 42.0) > 0.000001) {
        return 7;
    }
    auto callHost = isolate->findFunction(*module, "call_host");
    if (!callHost) {
        return 8;
    }
    const auto hostArgument = luax::OwnedValue::integer(99);
    const std::array hostArguments{hostArgument.view()};
    auto hostResult = isolate->call(*callHost, hostArguments);
    if (!hostResult || hostResult->values.size() != 1 || hostResult->values[0].integerIf() == nullptr ||
        *hostResult->values[0].integerIf() != 100) {
        return 9;
    }
    auto integerAdd = isolate->findFunction(*module, "integer_add");
    if (!integerAdd) {
        return 10;
    }
    const std::array integerValues{luax::OwnedValue::integer(20), luax::OwnedValue::integer(22)};
    const std::array integerArguments{integerValues[0].view(), integerValues[1].view()};
    auto integerResult = isolate->call(*integerAdd, integerArguments);
    if (!integerResult || integerResult->values.size() != 1 || integerResult->values[0].integerIf() == nullptr ||
        *integerResult->values[0].integerIf() != 42) {
        return 11;
    }
    if (!isolate->close()) {
        return 12;
    }
    return (*runtime)->shutdown() ? 0 : 13;
}
