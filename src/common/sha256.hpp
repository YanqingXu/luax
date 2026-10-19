#pragma once

#include <luax/Types.hpp>

/** @file sha256.hpp @brief 用于 Luax 产物的小型确定性 SHA-256 实现。 */

#include <array>
#include <cstddef>
#include <span>

namespace luax::core {

using Sha256Digest = luax::Arr<std::byte, 32>;

[[nodiscard]] Sha256Digest sha256(luax::Span<const std::byte> input) noexcept;

} // 命名空间 luax::core
