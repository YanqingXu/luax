#include <luax/bind/Bind.hpp>

#include <functional>
#include <memory>

struct Object {};

int main() {
    auto builder = luax::bind::class_<std::shared_ptr<Object>>(
        "Object", {}, [](const std::shared_ptr<Object>&) -> luax::Result<std::reference_wrapper<Object>> {
            static Object object;
            return std::ref(object);
        });
    return builder.build().members().empty() ? 0 : 1;
}
