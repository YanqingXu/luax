#include <luax/bind/Bind.hpp>

#include <cstdint>

struct Object {
    [[nodiscard]] std::int64_t method(std::int64_t value) const {
        return value;
    }
};

int main() {
    auto bound = luax::bind::function(&Object::method);
    return bound ? 0 : 1;
}
