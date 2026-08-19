#include <luax/bind/Bind.hpp>

struct UnsafeObject {
    int method(int value) const {
        return value;
    }
};

int main() {
    auto invalid = luax::bind::overload(&UnsafeObject::method);
    return static_cast<bool>(invalid) ? 0 : 1;
}
