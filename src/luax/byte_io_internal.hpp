#pragma once

#include <luax/ByteIo.hpp>

namespace luax::detail {

class ByteIoAccess {
public:
    [[nodiscard]] static Result<SourceChunk> read(SourceProvider& provider) {
        return provider.callback_();
    }

    [[nodiscard]] static Status write(BinarySink& sink, std::span<const std::byte> bytes) {
        return sink.callback_(bytes);
    }
};

} // namespace luax::detail
