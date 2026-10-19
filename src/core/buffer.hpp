#pragma once

/** @file buffer.hpp @brief 由 GC 管理的确定性二进制缓冲区表示。 */

#include "common/lua_error.hpp"
#include "core/userdata.hpp"

#include <cstddef>
#include <span>

namespace luax::core {

inline constexpr TypeTag BufferTypeTag{0x4c555842U, 1U}; // "LUXB"
inline constexpr u64 BufferCapability = 0;

inline void initializeBuffer(Userdata& userdata) noexcept {
    userdata.tagRawData(BufferTypeTag, BufferCapability);
}

[[nodiscard]] inline bool isBuffer(const Userdata* userdata) noexcept {
    return userdata != nullptr && userdata->getTypeTag() == BufferTypeTag &&
           userdata->getCapability() == BufferCapability;
}

[[nodiscard]] inline luax::Span<std::byte> mutableBufferBytes(Userdata& userdata) {
    if (!isBuffer(&userdata)) {
        throw RuntimeError("buffer expected");
    }
    return {static_cast<std::byte*>(userdata.getData()), userdata.getDataSize()};
}

[[nodiscard]] inline luax::Span<const std::byte> bufferBytes(const Userdata& userdata) {
    if (!isBuffer(&userdata)) {
        throw RuntimeError("buffer expected");
    }
    return {static_cast<const std::byte*>(userdata.getData()), userdata.getDataSize()};
}

} // 命名空间 luax::core
