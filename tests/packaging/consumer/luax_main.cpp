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
    auto module =
        isolate->compile("function add(left, right) return left + right end return true", "=(installed-consumer)");
    if (!module) {
        return 3;
    }
    auto initialized = isolate->call(*module);
    if (!initialized) {
        return 4;
    }
    auto add = isolate->findFunction(*module, "add");
    if (!add) {
        return 5;
    }
    const std::array argumentValues{luax::OwnedValue::number(20), luax::OwnedValue::number(22)};
    const std::array arguments{argumentValues[0].view(), argumentValues[1].view()};
    auto result = isolate->call(*add, arguments);
    if (!result || result->values.size() != 1 || result->values[0].numberIf() == nullptr ||
        std::abs(*result->values[0].numberIf() - 42.0) > 0.000001) {
        return 6;
    }
    if (!isolate->close()) {
        return 7;
    }
    return (*runtime)->shutdown() ? 0 : 8;
}
