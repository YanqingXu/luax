/**
 * @file runtime_diagnostics.cpp
 * @brief VM-owned formatting for Lua source locations and runtime diagnostics.
 */

#include "vm/runtime_diagnostics.hpp"

#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "vm/state/call_info.hpp"
#include "vm/state/lua_state.hpp"

#include <algorithm>

namespace Lua {
namespace {

Str stringChunkSnippet(StrView source) {
    constexpr usize ChunkSnippetLimit = 60;
    Str snippet;
    bool truncated = false;

    for (char ch : source) {
        if (ch == '\n' || ch == '\r' || snippet.size() >= ChunkSnippetLimit) {
            truncated = true;
            break;
        }
        if (ch == '"' || ch == '\\') {
            snippet.push_back('\\');
        }
        snippet.push_back(ch);
    }
    if (truncated) {
        snippet += "...";
    }
    return snippet;
}

Str sourcePrefixForFrame(LuaState& state, usize frameIndex) {
    LuaVector<CallInfo>& frames = state.getCallStack();
    if (frameIndex >= frames.size()) {
        return Str();
    }

    const CallInfo& frame = frames[frameIndex];
    Stack& stack = state.getStack();
    if (frame.func >= stack.size() || !stack[frame.func].isFunction()) {
        return Str();
    }

    Function* function = stack[frame.func].asFunction();
    if (function == nullptr || function->isNativeCallable()) {
        return Str();
    }
    Proto* proto = function->getProto();
    if (proto == nullptr) {
        return Str();
    }

    const auto code = proto->getInstructionSpan();
    usize pc = 0;
    if (!code.empty() && frame.savedpc != nullptr) {
        pc = static_cast<usize>(frame.savedpc - code.data());
        pc = pc > 0 ? pc - 1 : 0;
        pc = std::min(pc, code.size() - 1);
    }
    const i32 line = proto->getLine(pc);
    if (line <= 0) {
        return Str();
    }
    const StrView source = proto->getSource() != nullptr ? proto->getSource()->view() : StrView("=?");
    return luaChunkId(source) + ":" + std::to_string(line) + ": ";
}

} // namespace

Str luaChunkId(StrView source) {
    if (!source.empty()) {
        if (source.front() == '=') {
            return Str(source.substr(1));
        }
        if (source.front() == '@') {
            return Str(source.substr(1));
        }
    }
    return Str("[string \"") + stringChunkSnippet(source) + "\"]";
}

Str runtimeErrorWithLocation(LuaState* state, StrView message) {
    if (state != nullptr) {
        usize frameIndex = state->getCurrentCI();
        while (true) {
            const Str prefix = sourcePrefixForFrame(*state, frameIndex);
            if (!prefix.empty()) {
                return prefix + Str(message);
            }
            if (frameIndex == 0) {
                break;
            }
            --frameIndex;
        }
    }
    return Str(message);
}

Str errorSourcePrefix(LuaState* state, LuaInteger level) {
    if (state == nullptr || level <= 0) {
        return Str();
    }
    const usize currentIndex = state->getCurrentCI();
    if (static_cast<u64>(level) > static_cast<u64>(currentIndex)) {
        return Str();
    }
    return sourcePrefixForFrame(*state, currentIndex - static_cast<usize>(level));
}

} // namespace Lua
