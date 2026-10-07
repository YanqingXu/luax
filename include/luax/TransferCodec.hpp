#pragma once

#include <luax/Async.hpp>

namespace luax {
/** LXT v1：规范小端独立值编码，包含精确的数值位模式。
 * maxTotalBytes 不含四字节格式头；maxDepth 必须位于 [1, 256]。
 * 不编码 VM、句柄、回调、地址或运行时注册表。
 */
[[nodiscard]] Result<Buffer> encodeTransferValue(const TransferValue& value,
                                                 const TransferValueLimits& limits = {}) noexcept;
[[nodiscard]] Result<TransferValue> decodeTransferValue(std::span<const std::byte> bytes,
                                                        const TransferValueLimits& limits = {}) noexcept;
} // 命名空间 luax
