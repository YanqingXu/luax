/**
 * @file vm_handlers_loop.cpp
 * @brief 循环与关闭操作码处理器
 */

#include "vm/vm_handlers/vm_handler_utils.hpp"
#include "vm/state/call_info.hpp"
#include "vm/numeric_semantics.hpp"

namespace Lua::VM::handlers {

namespace {

bool coerceNumber(LuaState* state, Value& value) {
    if (value.isNumber()) {
        return true;
    }

    if (value.isInteger()) {
        value = Value(numeric::exactNumber(value.asInteger(), "mixed numeric for loop"));
        return true;
    }

    LuaNumber number;
    if (!detail::tryToNumber(state, value, number)) {
        return false;
    }

    value = Value(number);
    return true;
}

HandlerStatus handleClose(OpExecutionContext& context, Instruction inst) {
    LuaState* state = requireState(context);

    i32 a = GETARG_A(inst);

    const CallInfo& ci = state->getCurrentCallInfo();
    state->closeUpvalues(ci.base + static_cast<usize>(a));
    return HandlerStatus::Continue;
}

HandlerStatus handleForLoop(OpExecutionContext& context, Instruction inst) {
    i32 a = GETARG_A(inst);

    if (context.base[a].isInteger() && context.base[a + 1].isInteger() && context.base[a + 2].isInteger()) {
        const LuaInteger step = context.base[a + 2].asInteger();
        LuaInteger index = context.base[a].asInteger();
        const bool firstIteration = context.base[a + 3].isBoolean() && !context.base[a + 3].asBoolean();
        if (!firstIteration) {
            try {
                index = numeric::checkedAdd(index, step, "integer numeric for advancement");
            } catch (const RuntimeError& error) {
                if (error.kind() == RuntimeFaultKind::IntegerOverflow) {
                    return HandlerStatus::Continue;
                }
                throw;
            }
        }

        const LuaInteger limit = context.base[a + 1].asInteger();
        const bool cont = step > 0 ? index <= limit : index >= limit;
        if (cont) {
            context.pc += GETARG_sBx(inst);
            context.base[a] = Value(index);
            context.base[a + 3] = Value(index);
        }
        return HandlerStatus::Continue;
    }

    if (!context.base[a].isNumber() || !context.base[a + 1].isNumber() || !context.base[a + 2].isNumber()) {
        throw RuntimeError("VM: FORLOOP requires numeric values");
    }

    f64 step = context.base[a + 2].asNumber();
    f64 idx = context.base[a].asNumber() + step;
    f64 limit = context.base[a + 1].asNumber();

    bool cont = (step > 0) ? (idx <= limit) : (idx >= limit);
    if (cont) {
        context.pc += GETARG_sBx(inst);
        context.base[a] = Value(idx);
        context.base[a + 3] = Value(idx);
    }
    return HandlerStatus::Continue;
}

HandlerStatus handleForPrep(OpExecutionContext& context, Instruction inst) {
    LuaState* state = requireState(context);
    i32 a = GETARG_A(inst);

    if (context.base[a].isInteger() && context.base[a + 1].isInteger() && context.base[a + 2].isInteger()) {
        context.base[a + 3] = Value(false);
        context.pc += GETARG_sBx(inst);
        return HandlerStatus::Continue;
    }

    if (!coerceNumber(state, context.base[a]) || !coerceNumber(state, context.base[a + 1]) ||
        !coerceNumber(state, context.base[a + 2])) {
        throw RuntimeError("VM: FORPREP requires numeric values");
    }

    f64 init = context.base[a].asNumber();
    f64 step = context.base[a + 2].asNumber();
    context.base[a] = Value(init - step);
    context.pc += GETARG_sBx(inst);
    return HandlerStatus::Continue;
}

HandlerStatus handleTForLoop(OpExecutionContext& context, Instruction inst) {
    LuaState* state = requireState(context);
    Proto* proto = requireProto(context);

    i32 a = GETARG_A(inst);
    i32 c = GETARG_C(inst);

    detail::tforLoop(state, context.base, proto, context.pc, a, c);
    return HandlerStatus::Continue;
}

} // 命名空间

void registerLoopHandlers(HandlerTable& table) noexcept {
    table[opcodeIndex(OpCode::CLOSE)].handler = handleClose;
    table[opcodeIndex(OpCode::FORLOOP)].handler = handleForLoop;
    table[opcodeIndex(OpCode::FORPREP)].handler = handleForPrep;
    table[opcodeIndex(OpCode::TFORLOOP)].handler = handleTForLoop;
}

} // 命名空间 Lua::VM::handlers
