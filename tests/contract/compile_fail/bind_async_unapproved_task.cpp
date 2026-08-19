#include <luax/bind/Bind.hpp>

struct UnapprovedTask {};

int main() {
    auto invalid = luax::bind::function([]() -> UnapprovedTask { return {}; });
    return static_cast<bool>(invalid) ? 0 : 1;
}
