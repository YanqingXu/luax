#include <luax/ByteIo.hpp>

luax::Status rawWriter(void*, std::span<const std::byte>) {
    return {};
}

int main() {
    luax::BinarySink sink(rawWriter);
    return sink ? 0 : 1;
}
