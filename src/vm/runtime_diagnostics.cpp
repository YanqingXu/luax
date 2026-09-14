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
#include <cstdint>

namespace Lua {
namespace {

StrView logicalDiagnosticSource(StrView source) noexcept {
    const bool fileSource = !source.empty() && source.front() == '@';
    if (!source.empty() && (source.front() == '@' || source.front() == '='))
        source.remove_prefix(1);
    else
        return "[chunk]";
    const bool absolute = !source.empty() &&
                          (source.front() == '/' || source.front() == '\\' || (source.size() >= 2 && source[1] == ':'));
    if (fileSource || absolute) {
        const usize separator = source.find_last_of("/\\");
        if (separator != StrView::npos)
            source.remove_prefix(separator + 1);
        if (source.size() >= 2 && source[1] == ':')
            source.remove_prefix(2);
    }
    return source.empty() ? StrView("[chunk]") : source;
}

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
    const Str label = state.getGlobalState().getLanguageProfile() == LanguageProfile::YanGameStrictV1
                          ? Str(logicalDiagnosticSource(source))
                          : luaChunkId(source);
    return label + ":" + integerToStr(line) + ": ";
}

} // namespace

void captureRuntimeDiagnostics(LuaState& state, Table* environment, RuntimeDiagnosticSnapshot& snapshot,
                               usize byteLimit, usize skip, usize maxFrames) noexcept {
    snapshot.clear();
    maxFrames = std::min(maxFrames, RuntimeDiagnosticSnapshot::MaxFrames);
    if (skip >= RuntimeDiagnosticSnapshot::MaxFrames || maxFrames == 0) {
        return;
    }
    const auto& frames = state.getCallStack();
    const auto& stack = state.getStack();
    if (frames.empty())
        return;
    usize index = std::min(state.getCurrentCI(), frames.size() - 1);
    if (index == 0)
        return; // CallInfo zero is the VM sentinel, not an executing script frame.
    usize scriptFrames = 0;
    // Native frames also count towards work: malformed or native-heavy stacks cannot cause an unbounded walk.
    constexpr usize InspectionLimit = RuntimeDiagnosticSnapshot::MaxFrames * 4;
    while (true) {
        if (snapshot.inspectedFrames == InspectionLimit) {
            snapshot.truncated = true;
            break;
        }
        ++snapshot.inspectedFrames;
        const CallInfo& call = frames[index];
        Function* function =
            call.func < stack.size() && stack[call.func].isFunction() ? stack[call.func].asFunction() : nullptr;
        if (function != nullptr && !function->isNativeCallable() && function->getProto() != nullptr) {
            if (environment == nullptr)
                environment = function->getEnv();
            if (function->getEnv() != environment) {
                snapshot.truncated = true;
                break;
            }
            if (scriptFrames++ >= RuntimeDiagnosticSnapshot::MaxFrames || snapshot.size == maxFrames) {
                snapshot.truncated = true;
                break;
            }
            if (scriptFrames > skip) {
                constexpr usize FrameOverhead = 16;
                if (snapshot.logicalBytes > byteLimit || FrameOverhead > byteLimit - snapshot.logicalBytes) {
                    snapshot.truncated = true;
                    break;
                }
                const Proto& proto = *function->getProto();
                RuntimeDiagnosticFrame& output = snapshot.frames[snapshot.size];
                output = {};
                snapshot.logicalBytes += FrameOverhead;
                const StrView source =
                    logicalDiagnosticSource(proto.getSource() ? proto.getSource()->view() : StrView{});
                auto copyText = [&](StrView text, auto& destination, usize& size) {
                    size = std::min({text.size(), destination.size(), byteLimit - snapshot.logicalBytes});
                    for (usize n = 0; n < size; ++n) {
                        const unsigned char character = static_cast<unsigned char>(text[n]);
                        destination[n] = character < 32 || character == 127 ? '?' : text[n];
                    }
                    snapshot.logicalBytes += size;
                    snapshot.truncated = snapshot.truncated || size < text.size();
                };
                copyText(source, output.source, output.sourceSize);
                const StrView name = proto.getDebugName() ? proto.getDebugName()->view() : StrView("?");
                copyText(name, output.function, output.functionSize);
                const auto code = proto.getInstructionSpan();
                usize pc = 0;
                if (!code.empty() && call.savedpc != nullptr) {
                    const auto begin = reinterpret_cast<std::uintptr_t>(code.data());
                    const auto saved = reinterpret_cast<std::uintptr_t>(call.savedpc);
                    if (saved >= begin && saved - begin <= code.size_bytes()) {
                        pc = (saved - begin) / sizeof(Instruction);
                        pc = pc > 0 ? pc - 1 : 0;
                        pc = std::min(pc, code.size() - 1);
                    }
                }
                const i32 line = proto.getLine(pc);
                output.line = line > 0 ? static_cast<u32>(line) : 0;
                ++snapshot.size;
            }
        }
        if (index == 1)
            break;
        --index;
    }
}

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
