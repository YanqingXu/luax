/**
 * @file luax_bounded_bytecode_verifier_contract.cpp
 * @brief 覆盖有界字节码验证器全部类别的 LUX-502 可执行合同。
 */

#include "bytecode/opcode.hpp"
#include "core/function.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/lua_allocator.hpp"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <string>

namespace {

using luax::i32;
using luax::u8;
using namespace luax::core;

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "LUX-502 contract failure: " << message << '\n';
    std::exit(1);
}

void initialize(Proto& proto, u8 maxStack = 4) {
    proto.setLanguageVersion(currentLanguageVersion);
    proto.setMaxStackSize(maxStack);
}

void addReturn(Proto& proto) {
    proto.addInstruction(CREATE_ABC(OpCode::RETURN, 0, 1, 0));
}

void requireAccept(const Proto& proto, const std::string& label, const BytecodeVerifierLimits& limits = {}) {
    const auto result = BytecodeVerifier::verify(proto, limits);
    if (!result.has_value()) {
        fail(label + " was rejected: " + result.error().c_str());
    }
}

void requireReject(const Proto& proto, const std::string& needle, const std::string& label,
                   const BytecodeVerifierLimits& limits = {}) {
    const auto result = BytecodeVerifier::verify(proto, limits);
    if (result.has_value()) {
        fail(label + " was accepted");
    }
    const std::string error(result.error().c_str());
    if (error.find(needle) == std::string::npos) {
        fail(label + " reported an unexpected error: " + error);
    }
}

void appendOpcodeFixture(Proto& proto, OpCode opcode) {
    switch (opcode) {
    case OpCode::MOVE:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 0));
        break;
    case OpCode::LOADK:
    case OpCode::GETGLOBAL:
    case OpCode::CLOSURE:
        proto.addInstruction(CREATE_ABx(opcode, 0, 0));
        break;
    case OpCode::SETGLOBAL:
        proto.addInstruction(CREATE_ABx(OpCode::CLOSURE, 0, 0));
        proto.addInstruction(CREATE_ABx(opcode, 0, 0));
        break;
    case OpCode::LOADBOOL:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 0));
        break;
    case OpCode::LOADNIL:
        proto.addInstruction(CREATE_ABC(opcode, 0, 2, 0));
        break;
    case OpCode::GETUPVAL:
    case OpCode::SETUPVAL:
        proto.addInstruction(CREATE_ABC(opcode, 0, 0, 0));
        break;
    case OpCode::GETTABLE:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, RKASK(0)));
        break;
    case OpCode::SETTABLE:
        proto.addInstruction(CREATE_ABC(opcode, 0, RKASK(0), RKASK(0)));
        break;
    case OpCode::NEWTABLE:
        proto.addInstruction(CREATE_ABC(opcode, 0, 0, 0));
        break;
    case OpCode::SELF:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, RKASK(0)));
        break;
    case OpCode::ADD:
    case OpCode::SUB:
    case OpCode::MUL:
    case OpCode::DIV:
    case OpCode::MOD:
    case OpCode::POW:
    case OpCode::IDIV:
        proto.addInstruction(CREATE_ABC(opcode, 0, RKASK(0), 1));
        break;
    case OpCode::UNM:
    case OpCode::NOT:
    case OpCode::LEN:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 0));
        break;
    case OpCode::CONCAT:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 2));
        break;
    case OpCode::JMP:
    case OpCode::FORLOOP:
    case OpCode::FORPREP:
        proto.addInstruction(CREATE_AsBx(opcode, 0, 0));
        break;
    case OpCode::EQ:
    case OpCode::LT:
    case OpCode::LE:
        proto.addInstruction(CREATE_ABC(opcode, 0, RKASK(0), 1));
        addReturn(proto);
        break;
    case OpCode::TEST:
        proto.addInstruction(CREATE_ABC(opcode, 0, 0, 0));
        proto.addInstruction(CREATE_AsBx(OpCode::JMP, 0, 0));
        break;
    case OpCode::TESTSET:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 0));
        proto.addInstruction(CREATE_AsBx(OpCode::JMP, 0, 0));
        break;
    case OpCode::CALL:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 1));
        break;
    case OpCode::TAILCALL:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 0));
        break;
    case OpCode::RETURN:
        addReturn(proto);
        return;
    case OpCode::TFORLOOP:
        proto.addInstruction(CREATE_ABC(opcode, 0, 0, 1));
        proto.addInstruction(CREATE_AsBx(OpCode::JMP, 0, 0));
        break;
    case OpCode::SETLIST:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 1));
        break;
    case OpCode::CLOSE:
        proto.addInstruction(CREATE_ABC(opcode, 0, 0, 0));
        break;
    case OpCode::VARARG:
        proto.addInstruction(CREATE_ABC(opcode, 0, 1, 0));
        break;
    }
    addReturn(proto);
}

void verifyEveryOpcode() {
    GCString globalName("global");
    for (i32 rawOpcode = 0; rawOpcode < NUM_OPCODES; ++rawOpcode) {
        Proto child;
        initialize(child, 2);
        addReturn(child);

        Proto proto;
        initialize(proto, 20);
        proto.setNumUpvalues(2);
        proto.setVararg(true);
        proto.addConstant(Value(&globalName));
        proto.addProto(&child);
        const OpCode opcode = static_cast<OpCode>(rawOpcode);
        appendOpcodeFixture(proto, opcode);
        requireAccept(proto, std::string("valid opcode ") + getOpName(opcode));
    }
}

void verifyOpcodeRegistersAndConstants() {
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(static_cast<Instruction>(63));
        requireReject(proto, "unknown opcode", "unknown opcode");
    }
    {
        Proto proto;
        initialize(proto, 2);
        proto.addInstruction(CREATE_ABC(OpCode::MOVE, 0, 7, 0));
        requireReject(proto, "register out of range", "register overflow");
    }
    {
        Proto proto;
        initialize(proto, 2);
        proto.addInstruction(CREATE_ABC(OpCode::LOADNIL, 1, 2, 0));
        requireReject(proto, "register range out of bounds", "register range overflow");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABx(OpCode::LOADK, 0, 0));
        requireReject(proto, "constant index out of range", "constant index overflow");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addConstant(Value(42.0));
        proto.addInstruction(CREATE_ABx(OpCode::GETGLOBAL, 0, 0));
        requireReject(proto, "global name constant is not a string", "non-string global name");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addConstant(Value(static_cast<Table*>(nullptr)));
        addReturn(proto);
        requireReject(proto, "unsupported constant type", "executable object constant");
    }
}

void verifyUpvaluesAndControlFlow() {
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::GETUPVAL, 0, 0, 0));
        requireReject(proto, "upvalue index out of range", "upvalue index overflow");
    }
    {
        Proto child;
        initialize(child, 2);
        child.setNumUpvalues(2);
        addReturn(child);
        Proto proto;
        initialize(proto);
        proto.setNumUpvalues(1);
        proto.addProto(&child);
        proto.addInstruction(CREATE_ABx(OpCode::CLOSURE, 0, 0));
        proto.addInstruction(CREATE_ABC(OpCode::MOVE, 0, 1, 0));
        proto.addInstruction(CREATE_ABC(OpCode::GETUPVAL, 0, 0, 0));
        addReturn(proto);
        requireAccept(proto, "valid closure pseudo words");
    }
    {
        Proto child;
        initialize(child, 2);
        child.setNumUpvalues(1);
        addReturn(child);
        Proto proto;
        initialize(proto);
        proto.addProto(&child);
        proto.addInstruction(CREATE_ABx(OpCode::CLOSURE, 0, 0));
        proto.addInstruction(CREATE_ABC(OpCode::ADD, 0, 0, 0));
        addReturn(proto);
        requireReject(proto, "invalid upvalue pseudo instruction", "invalid closure pseudo word");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_AsBx(OpCode::JMP, 0, 1));
        addReturn(proto);
        requireReject(proto, "control-flow target out of range", "jump past code");
    }
    {
        Proto child;
        initialize(child, 2);
        child.setNumUpvalues(1);
        addReturn(child);
        Proto proto;
        initialize(proto);
        proto.addProto(&child);
        proto.addInstruction(CREATE_ABx(OpCode::CLOSURE, 0, 0));
        proto.addInstruction(CREATE_ABC(OpCode::MOVE, 0, 0, 0));
        proto.addInstruction(CREATE_AsBx(OpCode::JMP, 0, -2));
        addReturn(proto);
        requireReject(proto, "control-flow target enters pseudo data", "jump into pseudo word");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::TEST, 0, 0, 0));
        addReturn(proto);
        requireReject(proto, "not followed by JMP", "test without jump");
    }
}

void verifyProtoAndStackBounds() {
    Proto child;
    initialize(child);
    addReturn(child);
    Proto root;
    initialize(root);
    root.addProto(&child);
    addReturn(root);

    BytecodeVerifierLimits depthLimits;
    depthLimits.maxProtoDepth = 1;
    requireReject(root, "Proto nesting limit exceeded", "Proto depth limit", depthLimits);
    BytecodeVerifierLimits countLimits;
    countLimits.maxProtoCount = 1;
    requireReject(root, "Proto count limit exceeded", "Proto count limit", countLimits);

    {
        Proto proto;
        initialize(proto);
        proto.addProto(nullptr);
        addReturn(proto);
        requireReject(proto, "null child Proto", "null child Proto");
    }

    {
        Proto proto;
        initialize(proto, 0);
        addReturn(proto);
        requireReject(proto, "invalid function stack metadata", "zero stack");
    }
    {
        Proto proto;
        initialize(proto, 2);
        proto.setNumParams(3);
        addReturn(proto);
        requireReject(proto, "invalid function stack metadata", "parameters exceed stack");
    }
    {
        Proto proto;
        initialize(proto, 2);
        addReturn(proto);
        BytecodeVerifierLimits limits;
        limits.maxStackSlots = 1;
        requireReject(proto, "function stack slot limit exceeded", "configured stack limit", limits);
    }
}

void verifyReturnsAndOpenResults() {
    {
        Proto proto;
        initialize(proto, 2);
        proto.addInstruction(CREATE_ABC(OpCode::RETURN, 1, 3, 0));
        requireReject(proto, "register range out of bounds", "fixed return range overflow");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::RETURN, 0, 0, 0));
        requireReject(proto, "open result consumer has no adjacent producer", "orphan open return");
    }
    {
        Proto proto;
        initialize(proto, 3);
        proto.setVararg(true);
        proto.addInstruction(CREATE_ABC(OpCode::VARARG, 2, 0, 0));
        proto.addInstruction(CREATE_ABC(OpCode::RETURN, 2, 0, 0));
        requireAccept(proto, "adjacent open VARARG/RETURN");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::CALL, 0, 1, 0));
        proto.addInstruction(CREATE_ABC(OpCode::RETURN, 0, 0, 0));
        requireAccept(proto, "adjacent open CALL/RETURN");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::TAILCALL, 0, 1, 0));
        proto.addInstruction(CREATE_ABC(OpCode::RETURN, 0, 0, 0));
        requireAccept(proto, "compiler TAILCALL/RETURN sequence");
    }
    {
        Proto proto;
        initialize(proto);
        proto.setVararg(true);
        proto.addInstruction(CREATE_ABC(OpCode::NEWTABLE, 0, 0, 0));
        proto.addInstruction(CREATE_ABC(OpCode::VARARG, 1, 0, 0));
        proto.addInstruction(CREATE_ABC(OpCode::SETLIST, 0, 0, 1));
        addReturn(proto);
        requireAccept(proto, "adjacent open VARARG/SETLIST");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::TAILCALL, 0, 1, 1));
        addReturn(proto);
        requireReject(proto, "pc 0", "non-canonical TAILCALL result field");
    }
}

void verifyDebugSections() {
    GCString first("first");
    GCString second("second");
    {
        Proto proto;
        initialize(proto);
        addReturn(proto);
        proto.addLineInfo(-1);
        requireReject(proto, "invalid line metadata", "negative line entry");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::MOVE, 0, 0, 0));
        addReturn(proto);
        proto.addLineInfo(1);
        requireReject(proto, "line metadata count does not match code", "line count mismatch");
    }
    {
        Proto proto;
        initialize(proto);
        addReturn(proto);
        proto.setLineDefined(9);
        proto.setLastLineDefined(8);
        requireReject(proto, "invalid function line metadata", "function line range");
    }
    {
        Proto proto;
        initialize(proto);
        addReturn(proto);
        proto.addLocVar(nullptr, 0, 1, 0);
        requireReject(proto, "invalid local-variable metadata", "null local name");
    }
    {
        Proto proto;
        initialize(proto);
        proto.addInstruction(CREATE_ABC(OpCode::MOVE, 0, 0, 0));
        addReturn(proto);
        proto.addLocVar(&first, 1, 2, 0);
        proto.addLocVar(&second, 0, 1, 0);
        requireReject(proto, "invalid local-variable metadata", "unsorted local metadata");
    }
    {
        Proto proto;
        initialize(proto);
        addReturn(proto);
        proto.setNumUpvalues(1);
        proto.addUpvalueName(nullptr);
        requireReject(proto, "invalid upvalue-name metadata", "null upvalue name");
    }
}

void verifyAggregateAndWorkBounds() {
    Proto proto;
    initialize(proto);
    addReturn(proto);

    BytecodeVerifierLimits exact;
    exact.maxVerificationWork = 3;
    requireAccept(proto, "exact three-unit verifier work budget", exact);
    exact.maxVerificationWork = 2;
    requireReject(proto, "verification work limit exceeded", "total verifier work limit", exact);

    BytecodeVerifierLimits instructions;
    instructions.maxInstructionCount = 0;
    requireReject(proto, "instruction count limit exceeded", "instruction aggregate", instructions);

    GCString constant("constant");
    Proto withConstant;
    initialize(withConstant);
    withConstant.addConstant(Value(&constant));
    addReturn(withConstant);
    BytecodeVerifierLimits constants;
    constants.maxConstantCount = 0;
    requireReject(withConstant, "constant count limit exceeded", "constant aggregate", constants);

    Proto withDebug;
    initialize(withDebug);
    addReturn(withDebug);
    withDebug.addLineInfo(1);
    BytecodeVerifierLimits debug;
    debug.maxDebugEntries = 0;
    requireReject(withDebug, "debug entry limit exceeded", "debug aggregate", debug);
}

} // 命名空间

int main() {
    auto resource = std::make_shared<std::pmr::unsynchronized_pool_resource>();
    LuaAllocator allocator(resource);
    ScopedLuaAllocator allocationScope(allocator);

    verifyEveryOpcode();
    verifyOpcodeRegistersAndConstants();
    verifyUpvaluesAndControlFlow();
    verifyProtoAndStackBounds();
    verifyReturnsAndOpenResults();
    verifyDebugSections();
    verifyAggregateAndWorkBounds();
    std::cout << "Luax LUX-502 bounded bytecode verifier contract passed.\n";
    return 0;
}
