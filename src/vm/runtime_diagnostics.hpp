#pragma once

/**
 * @file runtime_diagnostics.hpp
 * @brief VM-owned formatting for Lua source locations and runtime diagnostics.
 */

#include "common/types.hpp"
#include <array>

namespace Lua {

class LuaState;
class Table;

/** Detached, allocation-free diagnostic storage. No VM identities or values escape. */
struct RuntimeDiagnosticFrame {
    std::array<char, 128> source{};
    std::array<char, 64> function{};
    usize sourceSize = 0;
    usize functionSize = 0;
    u32 line = 0;
    [[nodiscard]] StrView sourceView() const noexcept {
        return {source.data(), sourceSize};
    }
    [[nodiscard]] StrView functionView() const noexcept {
        return {function.data(), functionSize};
    }
};

struct RuntimeDiagnosticSnapshot {
    static constexpr usize MaxFrames = 32;
    std::array<RuntimeDiagnosticFrame, MaxFrames> frames{};
    usize size = 0;
    usize logicalBytes = 0;
    usize inspectedFrames = 0;
    bool truncated = false;
    void clear() noexcept {
        size = logicalBytes = inspectedFrames = 0;
        truncated = false;
    }
};

/** Capture only the nearest script module, or the explicitly supplied module environment. */
void captureRuntimeDiagnostics(LuaState& state, Table* environment, RuntimeDiagnosticSnapshot& snapshot,
                               usize byteLimit, usize skip = 0,
                               usize maxFrames = RuntimeDiagnosticSnapshot::MaxFrames) noexcept;

/** Format a Lua chunk name for a human-readable diagnostic. */
[[nodiscard]] Str luaChunkId(StrView source);

/** Prefix a runtime message with the nearest active Lua source location. */
[[nodiscard]] Str runtimeErrorWithLocation(LuaState* state, StrView message);

/** Return `chunk:line: ` for the Lua caller at a relative error level. */
[[nodiscard]] Str errorSourcePrefix(LuaState* state, LuaInteger level);

} // namespace Lua
