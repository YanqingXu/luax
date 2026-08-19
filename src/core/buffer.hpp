#pragma once

/** @file buffer.hpp @brief GC-owned deterministic binary buffer representation. */

#include "common/lua_error.hpp"
#include "core/userdata.hpp"

#include <cstddef>
#include <span>

namespace Lua {

inline constexpr TypeTag BufferTypeTag{0x4c555842U, 1U}; // "LUXB"
inline constexpr u64 BufferCapability = 0;

inline void initializeBuffer(Userdata& userdata) noexcept {
    userdata.tagRawData(BufferTypeTag, BufferCapability);
}

[[nodiscard]] inline bool isBuffer(const Userdata* userdata) noexcept {
    return userdata != nullptr && userdata->getTypeTag() == BufferTypeTag &&
           userdata->getCapability() == BufferCapability;
}

[[nodiscard]] inline std::span<std::byte> mutableBufferBytes(Userdata& userdata) {
    if (!isBuffer(&userdata)) {
        throw RuntimeError("buffer expected");
    }
    return {static_cast<std::byte*>(userdata.getData()), userdata.getDataSize()};
}

[[nodiscard]] inline std::span<const std::byte> bufferBytes(const Userdata& userdata) {
    if (!isBuffer(&userdata)) {
        throw RuntimeError("buffer expected");
    }
    return {static_cast<const std::byte*>(userdata.getData()), userdata.getDataSize()};
}

} // namespace Lua
