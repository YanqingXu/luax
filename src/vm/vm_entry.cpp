/**
 * @file vm_entry.cpp
 * @brief VM 公共入口与 C 调用桥接
 */

#include "vm/vm.hpp"

#include "common/lua_error.hpp"
#include "core/function.hpp"
#include "core/value.hpp"
#include "runtime/runtime_services.hpp"
#include "vm/state/call_info.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm_internal.hpp"

#include <cassert>

namespace luax::core::VM {

namespace {

class HostCallGuard {
public:
    explicit HostCallGuard(LuaState* L) : state_(L) {
        if (state_) {
            state_->enterHostCall();
        }
    }

    ~HostCallGuard() {
        if (state_) {
            state_->leaveHostCall();
        }
    }

    HostCallGuard(const HostCallGuard&) = delete;
    HostCallGuard& operator=(const HostCallGuard&) = delete;

private:
    LuaState* state_;
};

} // 命名空间

void call(LuaState* L, i32 nargs, i32 nresults) {
    if (L == nullptr) {
        throw RuntimeError("VM::call: null state");
    }
    RuntimeServices services(L->getGlobalState());
    call(services, L, nargs, nresults);
}

void call(RuntimeServices& services, LuaState* L, i32 nargs, i32 nresults) {
    services.globalState.requireOwnerThread();
    assert(L != nullptr && &L->getGlobalState() == &services.globalState);
    if (L == nullptr || &L->getGlobalState() != &services.globalState) {
        throw RuntimeError("VM::call: runtime services do not own state");
    }
    HostCallGuard hostCall(L);

    usize absTop = L->getAbsoluteTop();
    usize funcPos = absTop - static_cast<usize>(nargs) - 1;

    CallInfo& ci = L->getCurrentCallInfo();
    i32 funcIndex = static_cast<i32>(funcPos - ci.base);

    bool isLua = detail::precall(L, funcIndex, nargs, nresults);
    if (isLua) {
        CallInfo& newCI = L->getCurrentCallInfo();
        Proto* proto = L->getStack()[newCI.func].asFunction()->getProto();
        i32 fpos = static_cast<i32>(newCI.func);
        i32 wantedResults = newCI.nresults;

        const ExecResult result = executeProto(services, L, proto, 1);
        if (result == ExecResult::Yielded) {
            return;
        }

        L->popCallInfo();
        detail::postcall(L, fpos, wantedResults);
    }
}

ExecResult resumeSuspendedCall(RuntimeServices& services, LuaState* L, i32 nargs) {
    services.globalState.requireOwnerThread();
    assert(L != nullptr && &L->getGlobalState() == &services.globalState);
    if (L == nullptr || &L->getGlobalState() != &services.globalState) {
        throw RuntimeError("VM::resumeSuspendedCall: runtime services do not own state");
    }
    if (L->getStatus() != ThreadStatus::Yield || L->getCurrentCI() == 0 || nargs < 0 ||
        static_cast<usize>(nargs) > L->getAbsoluteTop()) {
        throw RuntimeError("VM::resumeSuspendedCall: state is not suspended");
    }
    HostCallGuard hostCall(L);

    CallInfo& yieldCallInfo = L->getCurrentCallInfo();
    const usize functionPosition = yieldCallInfo.func;
    const i32 wantedResults = yieldCallInfo.nresults;

    Stack& stack = L->getStack();
    const usize sourceTop = L->getAbsoluteTop();
    const usize argumentCount = static_cast<usize>(nargs);
    const usize argumentStart = sourceTop - argumentCount;
    if (functionPosition > argumentStart && functionPosition < sourceTop) {
        for (usize index = argumentCount; index > 0; --index) {
            stack.at(functionPosition + index - 1) = stack.at(argumentStart + index - 1);
        }
    } else {
        for (usize index = 0; index < argumentCount; ++index) {
            stack.at(functionPosition + index) = stack.at(argumentStart + index);
        }
    }

    const bool fixedResults = wantedResults >= 0;
    if (fixedResults) {
        for (usize index = argumentCount; index < static_cast<usize>(wantedResults); ++index) {
            stack.at(functionPosition + index) = Value();
        }
    }
    const usize logicalResultTop =
        functionPosition + (fixedResults ? static_cast<usize>(wantedResults) : argumentCount);
    const usize copiedResultTop = functionPosition + argumentCount;
    for (usize slot = logicalResultTop; slot < copiedResultTop; ++slot) {
        stack[slot] = Value();
    }
    for (usize slot = logicalResultTop; slot < argumentStart; ++slot) {
        stack[slot] = Value();
    }
    for (usize slot = argumentStart; slot < sourceTop; ++slot) {
        if (slot < functionPosition || slot >= logicalResultTop) {
            stack[slot] = Value();
        }
    }
    L->setAbsoluteTop(logicalResultTop);
    L->setStatus(ThreadStatus::OK);
    detail::dispatchReturnHook(L);
    L->popCallInfo();

    if (L->getCurrentCI() == 0) {
        if (stack.size() > logicalResultTop) {
            stack.setTop(logicalResultTop);
        }
        return ExecResult::Returned;
    }

    CallInfo& caller = L->getCurrentCallInfo();
    const usize physicalTop = std::max(caller.top, logicalResultTop);
    if (stack.size() > physicalTop) {
        stack.setTop(physicalTop);
    }
    if (fixedResults) {
        L->setAbsoluteTop(caller.top);
    }
    Function* function = stack.at(caller.func).asFunction();
    Proto* proto = function != nullptr ? function->getProto() : nullptr;
    if (proto == nullptr) {
        throw RuntimeError("VM::resumeSuspendedCall: suspended state has no Lua caller");
    }

    LuaVector<CallInfo>& callStack = L->getCallStack();
    if (callStack.size() < 2) {
        throw RuntimeError("VM::resumeSuspendedCall: suspended root frame is missing");
    }
    const i32 rootFunctionPosition = static_cast<i32>(callStack[1].func);
    const i32 rootWantedResults = callStack[1].nresults;
    const ExecResult result = executeProto(services, L, proto, L->getSavedNexeccalls());
    if (result == ExecResult::Yielded) {
        return result;
    }
    if (L->getCurrentCI() != 1) {
        throw RuntimeError("VM::resumeSuspendedCall: execution returned with an invalid root frame");
    }
    L->popCallInfo();
    detail::postcall(L, rootFunctionPosition, rootWantedResults);
    return ExecResult::Returned;
}

void abortSuspendedCall(LuaState* L) noexcept {
    if (L == nullptr) {
        return;
    }
    while (L->getCurrentCI() > 0) {
        L->closeUpvalues(L->getCurrentCallInfo().base);
        L->popCallInfo();
    }
    try {
        L->setTop(0);
    } catch (...) {
        L->setAbsoluteTop(0);
    }
    L->setYieldResults(0);
    L->setSavedNexeccalls(1);
    L->setStatus(ThreadStatus::OK);
}

void execute(LuaState* L, Function* func) {
    if (L == nullptr) {
        throw RuntimeError("VM::execute: null state");
    }
    RuntimeServices services(L->getGlobalState());
    execute(services, L, func);
}

void execute(RuntimeServices& services, LuaState* L, Function* func) {
    services.globalState.requireOwnerThread();
    assert(L != nullptr && &L->getGlobalState() == &services.globalState);
    if (L == nullptr || &L->getGlobalState() != &services.globalState) {
        throw RuntimeError("VM::execute: runtime services do not own state");
    }
    if (!func) {
        throw RuntimeError("VM::execute: null function");
    }
    if (func->isNativeCallable()) {
        throw RuntimeError("VM::execute: native callables require VM::call");
    }

    Stack& stack = L->getStack();

    stack.push(Value(func));
    usize funcIndex = stack.size() - 1;

    CallInfo& ci = L->pushCallInfo();
    ci.func = funcIndex;
    ci.base = funcIndex + 1;
    ci.top = ci.base;
    ci.savedpc = nullptr;
    ci.nresults = -1;
    ci.tailcalls = 0;

    Proto* proto = func->getProto();
    usize requiredTop = ci.base + proto->getMaxStackSize();
    if (stack.capacity() < requiredTop) {
        stack.checkSpace(requiredTop - stack.size());
    }
    while (stack.size() < requiredTop) {
        stack.push(Value());
    }

    ci.top = requiredTop;
    L->setAbsoluteTop(requiredTop);

    detail::dispatchCallHook(L);

    executeProto(services, L, proto, 1);

    L->popCallInfo();
}

} // 命名空间 luax::core::VM
