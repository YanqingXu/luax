/**
 * @file scope_manager.cpp
 * @brief 作用域管理器实现
 */

#include "compiler/codegen/scope_manager.hpp"
#include "compiler/codegen/codegen.hpp"

#include <stdexcept>

namespace luax::core {

ScopeManager::ScopeManager(CodegenState& state, JumpPatcher& jumps) noexcept : state_(state), jumps_(jumps) {}

i32 ScopeManager::addLocalVar(const OwnedStr& name) {
    return state_.localScope.declareLocal(name, state_.bytecode.instructionCount(), state_.registers);
}

i32 ScopeManager::findLocalVar(const OwnedStr& name) const {
    return state_.localScope.findLocal(name);
}

void ScopeManager::markLocalCaptured(i32 reg) {
    state_.localScope.markCaptured(reg);
}

void ScopeManager::adjustLocalVars(i32 count) {
    state_.localScope.activateLocals(count, state_.registers);
}

void ScopeManager::removeLocalVars(i32 toLevel) {
    closeScopeUpvalues(toLevel);
    i32 pc = state_.bytecode.instructionCount();
    state_.localScope.closeLocals(toLevel, pc, state_.registers);
}

void ScopeManager::closeScopeUpvalues(i32 level) {
    if (state_.localScope.activeCount() <= level) {
        return;
    }

    if (!state_.localScope.hasCapturedLocalsFrom(level)) {
        return;
    }

    if (state_.bytecode.hasInstructions() && state_.bytecode.lastOpcode() == OpCode::RETURN) {
        return;
    }

    emitClose(level);
}

i32 ScopeManager::activeLocalCount() const noexcept {
    return state_.localScope.activeCount();
}

const OwnedVec<LocalVar>& ScopeManager::localVars() const noexcept {
    return state_.localScope.locals();
}

i32 ScopeManager::findUpvalue(const OwnedStr& name) const {
    return state_.upvalueContext.find(name);
}

i32 ScopeManager::addUpvalue(const OwnedStr& name, bool inStack, i32 index) {
    return state_.upvalueContext.add(name, inStack, index);
}

i32 ScopeManager::resolveUpvalue(const OwnedStr& name) {
    if (state_.parent == nullptr) {
        return -1;
    }

    i32 local = state_.parent->scopes_.findLocalVar(name);
    if (local >= 0) {
        state_.parent->scopes_.markLocalCaptured(local);
        return addUpvalue(name, true, local);
    }

    i32 parentUp = state_.parent->scopes_.resolveUpvalue(name);
    if (parentUp >= 0) {
        return addUpvalue(name, false, parentUp);
    }

    return -1;
}

const OwnedVec<UpvalueCapture>& ScopeManager::upvalues() const noexcept {
    return state_.upvalueContext.upvalues_;
}

void ScopeManager::enterBlock(bool isBreakable) {
    state_.blockManager.enterBlock(isBreakable, state_.localScope.activeCount());
}

void ScopeManager::leaveBlock() {
    LuaOwnedPtr<BlockInfo> block = state_.blockManager.takeCurrentBlock();

    removeLocalVars(block->activeVarCount);
    jumps_.patchList(block->breaklist, jumps_.getLabel());
}

BlockInfo* ScopeManager::currentBlock() const noexcept {
    return state_.blockManager.currentBlock();
}

BlockInfo* ScopeManager::findBreakableBlock() const noexcept {
    BlockInfo* block = state_.blockManager.currentBlock();
    while (block != nullptr && !block->isbreakable) {
        block = block->previousBlock();
    }
    return block;
}

void ScopeManager::appendBreakJump(BlockInfo& block, i32 jumpPc) {
    jumps_.concatJumpList(block.breaklist, jumpPc);
}

void ScopeManager::emitClose(i32 level) {
    jumps_.flushPendingJumps();
    state_.bytecode.emitABC(state_.currentLine, OpCode::CLOSE, level, 0, 0);
}

} // 命名空间 luax::core
