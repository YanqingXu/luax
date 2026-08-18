#include <luax/Runtime.hpp>

#include <array>
#include <iostream>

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

    // Each module owns its environment; exported functions are resolved as typed handles.
    auto module =
        isolate->compile("function describe(answer, label) return answer, label end return true", "=(embedding)");
    if (!module) {
        std::cerr << module.error().message() << '\n';
        return 1;
    }

    auto initialized = isolate->call(*module);
    if (!initialized) {
        std::cerr << initialized.error().message() << '\n';
        return 1;
    }

    auto describe = isolate->findFunction(*module, "describe");
    if (!describe) {
        std::cerr << describe.error().message() << '\n';
        return 1;
    }

    const std::array argumentValues{
        luax::OwnedValue::number(42),
        luax::OwnedValue::string("luax"),
    };
    const std::array arguments{argumentValues[0].view(), argumentValues[1].view()};
    auto result = isolate->call(*describe, arguments);
    if (!result) {
        std::cerr << result.error().message() << '\n';
        return 1;
    }

    std::cout << "Luax returned " << result->values.size() << " values\n";
    if (!isolate->close()) {
        return 1;
    }
    return (*runtime)->shutdown() ? 0 : 1;
}
