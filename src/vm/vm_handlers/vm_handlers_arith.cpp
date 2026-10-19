/**
 * @file vm_handlers_arith.cpp
 * @brief 算术操作码处理器
 */

#include "vm/vm_handlers/vm_handler_utils.hpp"
#include "common/lua_error.hpp"
#include "vm/vm_handlers/vm_diagnostics.hpp"

namespace luax::core::VM::handlers {

namespace {

OwnedStr describeArithmeticOperand(OpExecutionContext& context, i32 rk, const Value& value) {
    OwnedStr sourceName;
    if (!ISK(rk)) {
        sourceName = diagnostics::describeRegister(context.proto, rk, context.instructionPc).value_or(OwnedStr());
    }
    return diagnostics::formatTypeActionError("perform arithmetic on", value, sourceName);
}

HandlerStatus handleArithmetic(OpExecutionContext& context, Instruction inst) {
    LuaState* state = requireState(context);

    i32 a = GETARG_A(inst);
    i32 b = GETARG_B(inst);
    i32 c = GETARG_C(inst);

    try {
        detail::execArithmetic(state, context.proto, context.base, a, b, c, GET_OPCODE(inst));
    } catch (const OperandTypeError& error) {
        const i32 operand = error.operandIndex() == 0 ? b : c;
        throw RuntimeError(describeArithmeticOperand(context, operand, error.operand()));
    }
    return HandlerStatus::Continue;
}

} // 命名空间

void registerArithmeticHandlers(HandlerTable& table) noexcept {
    table[opcodeIndex(OpCode::ADD)].handler = handleArithmetic;
    table[opcodeIndex(OpCode::SUB)].handler = handleArithmetic;
    table[opcodeIndex(OpCode::MUL)].handler = handleArithmetic;
    table[opcodeIndex(OpCode::DIV)].handler = handleArithmetic;
    table[opcodeIndex(OpCode::MOD)].handler = handleArithmetic;
    table[opcodeIndex(OpCode::POW)].handler = handleArithmetic;
    table[opcodeIndex(OpCode::IDIV)].handler = handleArithmetic;
}

} // 命名空间 luax::core::VM::handlers
