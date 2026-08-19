#include <luax/bind/Bind.hpp>

#include <cstdint>
#include <functional>

struct Object {
    std::int64_t mutate(std::int64_t value) {
        return value;
    }
};

template <> struct luax::bind::ObjectHandleTraits<Object> {
    static constexpr luax::TypeTag type{0x494d'4d55U, 1};
};

int main() {
    using Handle = luax::bind::ImmutableResourceHandle<Object>;
    auto builder = luax::bind::class_<Handle>(
        "Object", {0, 1, 0}, [](const Handle&) -> luax::Result<std::reference_wrapper<const Object>> {
            static const Object object;
            return std::cref(object);
        });
    builder.method("mutate", &Object::mutate);
    return 0;
}
