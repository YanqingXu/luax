#pragma once

/** @file sha256.hpp @brief 用于 Luax 产物的小型确定性 SHA-256 实现。 */

#include <array>
#include <cstddef>
#include <span>

namespace Lua {

using Sha256Digest = std::array<std::byte, 32>;

[[nodiscard]] Sha256Digest sha256(std::span<const std::byte> input) noexcept;

} // 命名空间 Lua
