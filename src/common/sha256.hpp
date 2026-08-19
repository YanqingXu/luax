#pragma once

/** @file sha256.hpp @brief Small deterministic SHA-256 implementation for Luax artifacts. */

#include <array>
#include <cstddef>
#include <span>

namespace Lua {

using Sha256Digest = std::array<std::byte, 32>;

[[nodiscard]] Sha256Digest sha256(std::span<const std::byte> input) noexcept;

} // namespace Lua
