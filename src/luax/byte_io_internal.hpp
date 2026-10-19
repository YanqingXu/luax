#pragma once

#include <luax/ByteIo.hpp>

namespace luax::detail {

class ByteIoAccess {
public:
    [[nodiscard]] static Result<SourceChunk> read(SourceProvider& provider) {
        return provider.callback_();
    }

    [[nodiscard]] static Status write(BinarySink& sink, luax::Span<const std::byte> bytes) {
        return sink.callback_(bytes);
    }
};

} // 命名空间 luax::detail
