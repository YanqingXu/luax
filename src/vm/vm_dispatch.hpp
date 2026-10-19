#pragma once

/**
 * @file vm_dispatch.hpp
 * @brief VM 调度重构所使用的操作码分组辅助函数
 */

#include "bytecode/opcode.hpp"

namespace luax::core::VM {

inline constexpr OpcodeGroup opcodeGroup(OpCode op) noexcept {
    return opcodeMetadata(op).group;
}

inline constexpr bool isDataMoveOpcode(OpCode op) noexcept {
    return opcodeGroup(op) == OpcodeGroup::DataMove;
}

inline constexpr bool isTableOpcode(OpCode op) noexcept {
    return opcodeGroup(op) == OpcodeGroup::Table;
}

inline constexpr bool isArithmeticOpcode(OpCode op) noexcept {
    return opcodeGroup(op) == OpcodeGroup::Arithmetic;
}

inline constexpr bool isComparisonOpcode(OpCode op) noexcept {
    return opcodeGroup(op) == OpcodeGroup::Comparison;
}

inline constexpr bool isCallOpcode(OpCode op) noexcept {
    return opcodeGroup(op) == OpcodeGroup::Call;
}

inline constexpr bool mayInvokeMetamethod(OpCode op) noexcept {
    return opcodeMetadata(op).mayInvokeMetamethod;
}

} // 命名空间 luax::core::VM
