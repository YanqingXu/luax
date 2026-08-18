#pragma once

/**
 * @file binary_chunk_format.hpp
 * @brief Luax 私有二进制 chunk 的稳定格式常量
 */

#include "common/types.hpp"

namespace Lua::BinaryChunkFormat {

inline constexpr u8 Lua51Version = 0x51;
inline constexpr u8 Lua51Format = 0;
inline constexpr u8 LuaxExactIntegerV1 = 1;
inline constexpr u8 LuaxProfiledV2 = 2;

inline constexpr StrView LegacyProjectMarker = "LC++";
inline constexpr StrView ExactIntegerV1Marker = "LUX1";
inline constexpr StrView ProfiledV2Marker = "LUX2";

inline constexpr u8 NilConstantTag = 0;
inline constexpr u8 BooleanConstantTag = 1;
inline constexpr u8 NumberConstantTag = 3;
inline constexpr u8 StringConstantTag = 4;
inline constexpr u8 IntegerConstantTag = 9;

} // namespace Lua::BinaryChunkFormat
