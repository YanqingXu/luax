#include <luax/bind/Bind.hpp>

int main() {
    auto generic = []<typename T>(T value) { return value; };
    auto invalid = luax::bind::overload(generic);
    return static_cast<bool>(invalid) ? 0 : 1;
}
