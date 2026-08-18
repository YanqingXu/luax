#include <luax/ByteIo.hpp>

luax::Result<luax::SourceChunk> rawReader(void*) {
    return luax::SourceChunk::end();
}

int main() {
    luax::SourceProvider source(rawReader);
    return source ? 0 : 1;
}
