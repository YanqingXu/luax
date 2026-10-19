#pragma once

/**
 * @file runtime_diagnostics.hpp
 * @brief 由 VM 负责的 Lua 源码位置及运行时诊断格式化。
 */

#include "common/lua_types.hpp"
#include <array>

namespace luax::core {

class LuaState;
class Table;

/** 独立且无需分配的诊断存储，不泄露任何 VM 标识或值。 */
struct RuntimeDiagnosticFrame {
    luax::Arr<char, 128> source{};
    luax::Arr<char, 64> function{};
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
    luax::Arr<RuntimeDiagnosticFrame, MaxFrames> frames{};
    usize size = 0;
    usize logicalBytes = 0;
    usize inspectedFrames = 0;
    bool truncated = false;
    void clear() noexcept {
        size = logicalBytes = inspectedFrames = 0;
        truncated = false;
    }
};

/** 仅捕获最近的脚本模块或显式提供的模块环境。 */
void captureRuntimeDiagnostics(LuaState& state, Table* environment, RuntimeDiagnosticSnapshot& snapshot,
                               usize byteLimit, usize skip = 0,
                               usize maxFrames = RuntimeDiagnosticSnapshot::MaxFrames) noexcept;

/** 将 Lua 块名格式化为便于阅读的诊断文本。 */
[[nodiscard]] OwnedStr luaChunkId(StrView source);

/** 在运行时消息前添加最近的活跃 Lua 源码位置。 */
[[nodiscard]] OwnedStr runtimeErrorWithLocation(LuaState* state, StrView message);

/** 为相对错误层级处的 Lua 调用方返回 `chunk:line: `。 */
[[nodiscard]] OwnedStr errorSourcePrefix(LuaState* state, LuaInteger level);

} // 命名空间 luax::core
