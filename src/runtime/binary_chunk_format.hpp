#pragma once

/**
 * @file binary_chunk_format.hpp
 * @brief Luax 私有二进制 chunk 的稳定格式常量
 */

#include "common/lua_types.hpp"

#include <luax/ByteIo.hpp>

#include <limits>

namespace luax::core::BinaryChunkFormat {

inline constexpr u8 Lua51Version = 0x51;
inline constexpr u8 LuaxPortableV3 = static_cast<u8>(luax::BytecodeFormatVersion::lux3);
inline constexpr u8 LittleEndian = static_cast<u8>(luax::BytecodeEndianness::little);
inline constexpr u8 IntegerBytes = luax::bytecodeIntegerBytes;
inline constexpr u8 WordBytes = luax::bytecodeWordBytes;
inline constexpr u8 InstructionBytes = luax::bytecodeInstructionBytes;
inline constexpr u8 NumberBytes = luax::bytecodeNumberBytes;
inline constexpr u8 RequiredFeatures = luax::bytecodeRequiredFeatures;
inline constexpr StrView PortableV3Marker = luax::bytecodeFormatMarker;

inline constexpr u8 NilConstantTag = 0;
inline constexpr u8 BooleanConstantTag = 1;
inline constexpr u8 NumberConstantTag = 3;
inline constexpr u8 StringConstantTag = 4;
inline constexpr u8 IntegerConstantTag = luax::bytecodeIntegerConstantTag;
inline constexpr u8 BufferConstantTag = luax::bytecodeBufferConstantTag;

static_assert(sizeof(i32) == WordBytes);
static_assert(sizeof(Instruction) == InstructionBytes);
static_assert(sizeof(LuaInteger) == IntegerBytes);
static_assert(sizeof(LuaNumber) == NumberBytes);
static_assert(std::numeric_limits<LuaInteger>::is_signed && std::numeric_limits<LuaInteger>::digits == 63);
static_assert(std::numeric_limits<LuaNumber>::is_iec559 && std::numeric_limits<LuaNumber>::digits == 53 &&
              std::numeric_limits<LuaNumber>::max_exponent == 1024);

} // 命名空间 luax::core::BinaryChunkFormat
