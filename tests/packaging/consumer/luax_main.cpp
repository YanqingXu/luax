#include <luax/Runtime.hpp>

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
    auto module = isolate->compile("return 20 + 22", "=(installed-consumer)");
    if (!module) {
        return 3;
    }
    auto result = isolate->call(*module);
    if (!result || result->values.size() != 1 || result->values[0].numberIf() == nullptr ||
        std::abs(*result->values[0].numberIf() - 42.0) > 0.000001) {
        return 4;
    }
    if (!isolate->close()) {
        return 5;
    }
    return (*runtime)->shutdown() ? 0 : 6;
}
