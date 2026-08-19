#include <luax/bind/Bind.hpp>

static_assert(luax::bind::interfaceVersion == 1U);

int main() {
    return luax::bind::interfaceVersion == 1U ? 0 : 1;
}
