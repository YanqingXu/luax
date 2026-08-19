#include <luax/bind/Bind.hpp>

#include <functional>

struct Object {};

int main() {
    auto builder = luax::bind::class_<Object*>(
        "Object", {}, [](Object* const&) -> luax::Result<std::reference_wrapper<Object>> {
            static Object object;
            return std::ref(object);
        });
    return builder.build().members().empty() ? 0 : 1;
}
