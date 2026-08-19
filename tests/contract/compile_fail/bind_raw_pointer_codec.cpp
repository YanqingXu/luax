#include <luax/bind/Bind.hpp>

int main() {
    const luax::OwnedValue input = luax::OwnedValue::nil();
    luax::bind::DecodeContext context(1, 0, 64);
    auto pointer = luax::bind::decodeValue<int*>(input.view(), context);
    return pointer.has_value() ? 0 : 1;
}
