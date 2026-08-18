#include <luax/Host.hpp>

int main() {
    // Product callbacks must use HostCallContext + ValueView, never a raw pointer ABI.
    luax::HostFunction callback([](void*) -> luax::Result<luax::HostStep> { return luax::HostStep::completed(); });
    return callback ? 0 : 1;
}
