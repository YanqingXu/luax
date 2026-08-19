#pragma once

/** @file binary_chunk.hpp @brief Typed Luax private-bytecode reader and writer. */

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

[[nodiscard]] LuaVector<std::byte> writeBinaryChunk(const Proto& root, GlobalState& global,
                                                    const BinaryChunkWriteLimits& limits = {});

/** Returns a GC-rooted Proto. The caller must remove the root after publishing an owning Function. */
[[nodiscard]] Proto* readBinaryChunk(std::span<const std::byte> input, GlobalState& global,
                                     LanguageProfile expectedLanguageProfile, const ChunkReaderLimits& limits = {});

} // namespace Lua
