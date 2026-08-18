#include <luax/Runtime.hpp>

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

    // M1 compiles and loads the source atomically into an isolate-owned slot.
    auto module = isolate->compile("return true, 40 + 2, 'luax'", "=(embedding)");
    if (!module) {
        std::cerr << module.error().message() << '\n';
        return 1;
    }

    auto result = isolate->call(*module);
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
