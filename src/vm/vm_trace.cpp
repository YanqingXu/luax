/**
 * @file vm_trace.cpp
 * @brief 虚拟机追踪输出端状态与调试钩子调度辅助函数
 */

#include "vm/vm_internal.hpp"

#include "common/features.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "debug/trace_sink.hpp"
#include "debug/trace_types.hpp"
#include "debug/value_serializer.hpp"
#if LUA_CPP_ENABLE_DEBUGGER
#include "debugger/debug_runtime.hpp"
#endif
#include "vm/state/call_info.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/state/stack.hpp"
#include "vm/vm.hpp"


namespace Lua {

namespace {

const char* sourceName(Proto* proto) {
    return proto != nullptr && proto->getSource() != nullptr ? proto->getSource()->c_str() : "?";
}

Str protoFunctionName(Proto* proto) {
    if (proto == nullptr) {
        return "?";
    }

    const char* source = sourceName(proto);
    const i32 lineDefined = proto->getLineDefined();
    if (lineDefined > 0) {
        return Str(source) + ":" + integerToStr(lineDefined);
    }

    return source;
}

Str functionNameFromValue(const Value& value) {
    if (!value.isFunction()) {
        return "?";
    }

    Function* function = value.asFunction();
    if (function == nullptr) {
        return "?";
    }

    if (function->isNativeCallable()) {
        return "native function";
    }

    return protoFunctionName(function->getProto());
}

LuaAllocator debuggerAllocator(LuaState& state) {
    LuaAllocator* allocator = state.getGlobalState().getAllocator();
    return (allocator != nullptr ? *allocator : LuaAllocator{}).inDomain(AllocationDomain::Debugger);
}

Value registerValueAt(LuaState* L, usize frameBase, i32 slot) {
    if (L == nullptr || slot < 0) {
        return Value();
    }

    Stack& stack = L->getStack();
    usize index = frameBase + static_cast<usize>(slot);
    if (index >= stack.size()) {
        return Value();
    }
    return stack[index];
}

TraceEvent makeInstructionEvent(TraceRuntime& runtime, Proto* proto, Value* base, usize instructionPc, Instruction inst,
                                i32 callDepth) {
    TraceEvent event;
    event.seq = runtime.nextSequence();
    event.kind = TraceEventKind::Instruction;
    event.pc = static_cast<i32>(instructionPc);
    event.op = GET_OPCODE(inst);
    event.a = GETARG_A(inst);
    event.b = GETARG_B(inst);
    event.c = GETARG_C(inst);
    event.bx = GETARG_Bx(inst);
    event.sbx = GETARG_sBx(inst);
    event.line = proto->getLine(instructionPc);
    event.source = sourceName(proto);
    event.callDepth = callDepth;
    event.funcName = protoFunctionName(proto);
    event.base = base;
    event.maxStack = proto->getMaxStackSize();
    event.proto = proto;
    return event;
}

} // namespace

namespace VM {

void setTraceSink(ITraceSink* sink) {
    GlobalState::getInstance().getTraceRuntime().setSink(sink);
}

void setTraceSink(RuntimeServices& services, ITraceSink* sink) {
    services.globalState.getTraceRuntime().setSink(sink);
}

ITraceSink* getTraceSink() {
    return GlobalState::getInstance().getTraceRuntime().sink();
}

ITraceSink* getTraceSink(RuntimeServices& services) {
    return services.globalState.getTraceRuntime().sink();
}

void setTraceDiffEnabled(bool enabled) {
    GlobalState::getInstance().getTraceRuntime().setDiffEnabled(enabled);
}

void setTraceDiffEnabled(RuntimeServices& services, bool enabled) {
    services.globalState.getTraceRuntime().setDiffEnabled(enabled);
}

bool isTraceDiffEnabled() {
    return GlobalState::getInstance().getTraceRuntime().diffEnabled();
}

bool isTraceDiffEnabled(RuntimeServices& services) {
    return services.globalState.getTraceRuntime().diffEnabled();
}

} // namespace VM

namespace VM::detail {

void dispatchCallHook(LuaState* L) {
#if LUA_CPP_ENABLE_DEBUGGER
    Debugger::DebugController* debugger = L->getGlobalState().getDebugController();
    if (debugger != nullptr && debugger->semanticSafepoint(*L, Debugger::DebugSemanticEvent::FunctionEnter) ==
                                   Debugger::DebugSafepointResult::TerminateExecution) [[unlikely]] {
        throw RuntimeError("debugger requested execution termination");
    }
#endif
    if (L->hasDebugHookMask(HookMaskCall)) {
        L->callDebugHook(DebugHookEvent::Call);
    }
}

void dispatchReturnHook(LuaState* L) {
#if LUA_CPP_ENABLE_DEBUGGER
    Debugger::DebugController* debugger = L->getGlobalState().getDebugController();
    if (debugger != nullptr && debugger->semanticSafepoint(*L, Debugger::DebugSemanticEvent::FunctionReturn) ==
                                   Debugger::DebugSafepointResult::TerminateExecution) [[unlikely]] {
        throw RuntimeError("debugger requested execution termination");
    }
#endif
    if (L->hasDebugHookMask(HookMaskReturn)) {
        i32 tailcalls = 0;
        if (L->getCurrentCI() < L->getCallStack().size()) {
            tailcalls = L->getCurrentCallInfo().tailcalls;
        }
        L->callDebugHook(DebugHookEvent::Return);
        while (tailcalls-- > 0) {
            L->callDebugHook(DebugHookEvent::TailReturn);
        }
    }
}

void dispatchCountHook(LuaState* L) {
    if (L->consumeDebugHookCount()) {
        L->callDebugHook(DebugHookEvent::Count);
    }
}

void dispatchLineHook(LuaState* L, Proto* proto, usize pc) {
    if (!L->hasDebugHookMask(HookMaskLine) || L->isDebugHookActive() || proto == nullptr) {
        return;
    }

    i32 line = proto->getLine(pc);
    if (line <= 0) {
        return;
    }

    i32 currentPc = static_cast<i32>(pc);

    CallInfo& ci = L->getCurrentCallInfo();
    if (ci.hookLine == line && ci.hookPc >= 0 && currentPc > ci.hookPc) {
        ci.hookPc = currentPc;
        return;
    }

    ci.hookLine = line;
    ci.hookPc = currentPc;
    L->callDebugHook(DebugHookEvent::Line, line);
}

bool shouldDumpBytecode(LuaState* L) {
    return L != nullptr && L->getGlobalState().getTraceRuntime().dumpBytecode();
}

void emitInstructionTrace(LuaState* L, Proto* proto, Value* base, usize instructionPc, Instruction inst,
                          i32 callDepth) {
    if (L == nullptr || proto == nullptr) {
        return;
    }
    TraceRuntime& runtime = L->getGlobalState().getTraceRuntime();
    ITraceSink* sink = runtime.sink();
    if (sink == nullptr) {
        return;
    }

    ScopedLuaAllocator allocationScope(debuggerAllocator(*L));
    TraceEvent event = makeInstructionEvent(runtime, proto, base, instructionPc, inst, callDepth);

    sink->onInstruction(event);
}

Vec<Value> captureTraceRegisters(LuaState* L, usize frameBase, i32 maxStack) {
    if (L == nullptr || maxStack <= 0) {
        return {};
    }

    ScopedLuaAllocator allocationScope(debuggerAllocator(*L));
    Vec<Value> snapshot;
    snapshot.reserve(static_cast<usize>(maxStack));
    for (i32 slot = 0; slot < maxStack; ++slot) {
        snapshot.push_back(registerValueAt(L, frameBase, slot));
    }
    return snapshot;
}

void emitInstructionTraceDiff(Proto* proto, LuaState* L, usize frameBase, usize instructionPc, Instruction inst,
                              i32 callDepth, const Vec<Value>& before) {
    if (proto == nullptr || L == nullptr) {
        return;
    }
    TraceRuntime& runtime = L->getGlobalState().getTraceRuntime();
    ITraceSink* sink = runtime.sink();
    if (sink == nullptr) {
        return;
    }

    ScopedLuaAllocator allocationScope(debuggerAllocator(*L));
    TraceEvent event = makeInstructionEvent(runtime, proto, nullptr, instructionPc, inst, callDepth);
    event.includeChangedRegisters = true;

    i32 maxStack = proto->getMaxStackSize();
    i32 slots = static_cast<i32>(before.size());
    if (maxStack < slots) {
        slots = maxStack;
    }

    for (i32 slot = 0; slot < slots; ++slot) {
        Value after = registerValueAt(L, frameBase, slot);
        const Value& old = before[static_cast<usize>(slot)];
        if (old == after) {
            continue;
        }

        TraceRegisterChange change;
        change.slot = slot;
        if (const char* name = proto->getLocalName(slot + 1, static_cast<i32>(instructionPc))) {
            change.hasName = true;
            change.name = name;
        }
        change.oldValue = Trace::serializeValue(old);
        change.newValue = Trace::serializeValue(after);
        change.oldType = Trace::getValueTypeName(old.getType());
        change.newType = Trace::getValueTypeName(after.getType());
        event.changedRegisters.push_back(std::move(change));
    }

    sink->onInstruction(event);
}

void emitCallTrace(LuaState* L, Proto* proto, Value* base, usize instructionPc, i32 registerIndex, i32 callDepth) {
    if (L == nullptr || proto == nullptr || base == nullptr) {
        return;
    }
    TraceRuntime& runtime = L->getGlobalState().getTraceRuntime();
    ITraceSink* sink = runtime.sink();
    if (sink == nullptr) {
        return;
    }

    ScopedLuaAllocator allocationScope(debuggerAllocator(*L));
    TraceEvent event;
    event.seq = runtime.nextSequence();
    event.kind = TraceEventKind::Call;
    event.line = proto->getLine(instructionPc);
    event.source = sourceName(proto);
    event.callDepth = callDepth;

    Value& callee = base[registerIndex];
    event.funcName = functionNameFromValue(callee);

    sink->onCall(event);
}

void emitReturnTrace(LuaState* L, Proto* proto, usize instructionPc, i32 callDepth) {
    if (L == nullptr || proto == nullptr) {
        return;
    }
    TraceRuntime& runtime = L->getGlobalState().getTraceRuntime();
    ITraceSink* sink = runtime.sink();
    if (sink == nullptr) {
        return;
    }

    ScopedLuaAllocator allocationScope(debuggerAllocator(*L));
    TraceEvent event;
    event.seq = runtime.nextSequence();
    event.kind = TraceEventKind::Return;
    event.line = proto->getLine(instructionPc);
    event.source = sourceName(proto);
    event.callDepth = callDepth;
    event.funcName = protoFunctionName(proto);

    sink->onReturn(event);
}

} // namespace VM::detail

} // namespace Lua
