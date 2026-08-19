#include <luax/bind/Bind.hpp>

int main() {
    auto invalid = luax::bind::overload();
    return static_cast<bool>(invalid) ? 0 : 1;
}
