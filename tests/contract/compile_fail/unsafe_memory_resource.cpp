#include <luax/Runtime.hpp>

#include <cstddef>

void* rawAllocator(void*, void*, std::size_t, std::size_t);

int main() {
    luax::RuntimeConfig config;
    config.memoryResource = rawAllocator;
    return config.memoryResource ? 0 : 1;
}
