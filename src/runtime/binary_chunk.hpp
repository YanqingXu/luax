#pragma once

/** @file binary_chunk.hpp @brief 类型化的 Luax 私有字节码读写器。 */

#include "common/types.hpp"
#include "runtime/chunk_reader_limits.hpp"
#include "runtime/language_profile.hpp"
#include "runtime/lua_allocator.hpp"

#include <cstddef>
#include <span>
#include <stdexcept>

namespace Lua {

class GlobalState;
class Proto;

class BinaryChunkError final : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct BinaryChunkWriteLimits {
    usize maxOutputBytes = ResourcePolicy::DefaultMaxBytes;
    usize maxBufferBytes = ResourcePolicy::DefaultMaxBytes;
    usize maxProtoDepth = 200;
};

/** 读取并验证稳定的 LUX3 头部，不分配 Proto 树。 */
[[nodiscard]] LanguageProfile inspectBinaryChunkLanguageProfile(std::span<const std::byte> input);

[[nodiscard]] LuaVector<std::byte> writeBinaryChunk(const Proto& root, GlobalState& global,
                                                    const BinaryChunkWriteLimits& limits = {});

/** 返回由 GC 根保护的 Proto；发布拥有它的 Function 后，调用方必须移除该根。 */
[[nodiscard]] Proto* readBinaryChunk(std::span<const std::byte> input, GlobalState& global,
                                     LanguageProfile expectedLanguageProfile, const ChunkReaderLimits& limits = {});

} // 命名空间 Lua
