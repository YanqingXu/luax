#pragma once

#include <luax/Async.hpp>

namespace luax {
/** LXT v1: canonical little-endian detached values, including exact numeric bit patterns.
 * maxTotalBytes excludes the four-byte format header. maxDepth must be in [1, 256].
 * No VM, handle, callback, address, or runtime registry is encoded.
 */
[[nodiscard]] Result<Buffer> encodeTransferValue(const TransferValue& value,
                                                 const TransferValueLimits& limits = {}) noexcept;
[[nodiscard]] Result<TransferValue> decodeTransferValue(std::span<const std::byte> bytes,
                                                        const TransferValueLimits& limits = {}) noexcept;
} // namespace luax
