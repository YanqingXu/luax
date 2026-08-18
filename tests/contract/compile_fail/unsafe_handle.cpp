#include <luax/Module.hpp>

int main() {
    // The raw runtime/slot/generation constructor must remain inaccessible to hosts.
    luax::ModuleHandle forged(1, 2, 3, 4, 5);
    return forged.valid() ? 0 : 1;
}
