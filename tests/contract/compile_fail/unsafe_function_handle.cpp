#include <luax/Module.hpp>

int main() {
    // Function identities are allocated only by Isolate::findFunction.
    luax::FunctionHandle forged(1, 2, 3, 4, 5, 6, 7);
    return forged.valid() ? 0 : 1;
}
