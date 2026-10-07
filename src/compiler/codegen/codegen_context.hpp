#pragma once

/**
 * @file codegen_context.hpp
 * @brief 代码生成器的局部变量、作用域与上值上下文类型
 */

#include "common/types.hpp"
#include "compiler/codegen/codegen_types.hpp"
#include "compiler/register_allocator.hpp"
#include <stdexcept>

namespace Lua {

class Proto;

// 前向声明
class GCString;

// =============================================================================
// LocalVar — 局部变量信息（从 codegen.hpp 移出）
// =============================================================================

/** @brief 代码生成期间跟踪的局部变量信息。 */
struct LocalVar {
    Str name;
    i32 reg;
    i32 startpc;
    i32 endpc;
    bool captured;

    LocalVar(const Str& n, i32 r, i32 start) : name(n), reg(r), startpc(start), endpc(-1), captured(false) {}
};

// =============================================================================
// LocalVarScope — 局部变量作用域管理器
// =============================================================================

/**
 * @brief 局部变量作用域管理器
 *
 * 从代码生成器中提取的局部变量管理子系统。
 * 局部变量声明和活动寄存器窗口分别维护；例如 local function 必须在编译函数体前
 * 注册名称，而普通 local 的初始化表达式必须先于名称声明发射。
 */
class LocalVarScope {
public:
    LocalVarScope() = default;

    i32 declareLocal(const Str& name, i32 currentPc, RegisterAllocator& registers) {
        const i32 reg = registers.current();
        localVars_.emplace_back(name, reg, currentPc);
        try {
            bindings_.push_back(localVars_.size() - 1);
        } catch (...) {
            localVars_.pop_back();
            throw;
        }
        registers.reserve(1);
        registers.checkStack(0);
        return reg;
    }

    void activateLocals(i32 count, RegisterAllocator& registers) {
        activeVarCount_ += count;
        resetRegistersToLocals(registers);
    }

    [[nodiscard]] i32 activeCount() const noexcept {
        return activeVarCount_;
    }

    [[nodiscard]] const Vec<LocalVar>& locals() const noexcept {
        return localVars_;
    }

    i32 findLocal(const Str& name) const {
        for (auto binding = bindings_.rbegin(); binding != bindings_.rend(); ++binding) {
            const LocalVar& local = localVars_[*binding];
            if (local.name == name) {
                return local.reg;
            }
        }
        return -1;
    }

    void markCaptured(i32 reg) {
        for (auto binding = bindings_.rbegin(); binding != bindings_.rend(); ++binding) {
            LocalVar& local = localVars_[*binding];
            if (local.reg == reg) {
                local.captured = true;
                return;
            }
        }
    }

    bool hasCapturedLocalsFrom(i32 level) const {
        for (usize binding : bindings_) {
            const LocalVar& local = localVars_[binding];
            if (local.reg >= level && local.captured) {
                return true;
            }
        }
        return false;
    }

    /** @brief 关闭离开作用域的局部变量并设置 endpc。 */
    void closeLocals(i32 tolevel, i32 currentPc, RegisterAllocator& registers) {
        while (activeVarCount_ > tolevel) {
            activeVarCount_--;
            localVars_[bindings_.back()].endpc = currentPc;
            bindings_.pop_back();
        }
        resetRegistersToLocals(registers);
    }

    void clear() noexcept {
        localVars_.clear();
        bindings_.clear();
        activeVarCount_ = 0;
    }

private:
    void resetRegistersToLocals(RegisterAllocator& registers) const {
        registers.resetToLocals(activeVarCount_);
        registers.checkStack(0);
    }

    Vec<LocalVar> localVars_;
    // Open declarations only; includes names declared before register-window activation.
    // Indices stay valid when the complete debug history grows or reallocates.
    Vec<usize> bindings_;
    i32 activeVarCount_ = 0;
};

// =============================================================================
/** @brief 上值捕获信息与上值上下文。 */
// =============================================================================

/**
 * @brief 上值捕获信息
 */
struct UpvalueCapture {
    Str name;
    bool inStack;
    i32 index;

    UpvalueCapture(const Str& n, bool inStackVar, i32 idx) : name(n), inStack(inStackVar), index(idx) {}
};

/**
 * @brief 上值上下文
 *
 * 管理当前函数捕获的上值列表。
 * parent 指针保留在代码生成状态中，用于跨函数解析上值。
 *
 * @note 第 7 次拉取请求的迁移说明：
 * - upvalues_ 现在由 CodegenState::upvalueContext.upvalues_ 持有（公开字段）
 */
class UpvalueContext {
public:
    UpvalueContext() = default;

    i32 find(const Str& name) const {
        for (i32 i = 0; i < static_cast<i32>(upvalues_.size()); i++) {
            if (upvalues_[i].name == name) {
                return i;
            }
        }
        return -1;
    }

    i32 add(const Str& name, bool inStack, i32 index) {
        i32 existing = find(name);
        if (existing >= 0) {
            return existing;
        }
        upvalues_.emplace_back(name, inStack, index);
        return static_cast<i32>(upvalues_.size()) - 1;
    }

    void clear() noexcept {
        upvalues_.clear();
    }

    // === 公开字段（兼容旧代码的直接读写） ===
    Vec<UpvalueCapture> upvalues_;
};

// =============================================================================
/** @brief 代码块信息与代码块管理器。 */
// =============================================================================

/**
 * @brief 代码块信息
 */
struct BlockInfo {
    i32 breaklist;
    i32 activeVarCount;
    bool isbreakable;

    BlockInfo(LuaOwnedPtr<BlockInfo> prev, i32 activeCount, bool breakable)
        : breaklist(NO_JUMP), activeVarCount(activeCount), isbreakable(breakable), previousOwner_(std::move(prev)) {}

    [[nodiscard]] BlockInfo* previousBlock() const noexcept {
        return previousOwner_.get();
    }

private:
    friend class BlockManager;
    LuaOwnedPtr<BlockInfo> previousOwner_;
};

/** @brief 已编译子函数原型及其上值捕获信息。 */
struct CompiledFunction {
    Proto* proto = nullptr;
    i32 protoIndex = -1;
    Vec<UpvalueCapture> upvalues;
};

/**
 * @brief 代码块与跳转管理器
 *
 * 从代码生成器中提取的代码块嵌套和跳转链管理子系统。
 *
 * 当前块及父块链接直接从所有权链读取，避免指针和所有者状态需要同步更新。
 */
class BlockManager {
public:
    explicit BlockManager(const LuaAllocator* allocator = nullptr) noexcept
        : allocator_(allocator != nullptr ? *allocator : LuaAllocator{}) {}

    void enterBlock(bool isBreakable, i32 activeVarCount) {
        currentBlockOwner_ =
            makeLuaOwned<BlockInfo>(&allocator_, std::move(currentBlockOwner_), activeVarCount, isBreakable);
    }

    [[nodiscard]] LuaOwnedPtr<BlockInfo> takeCurrentBlock() {
        if (currentBlockOwner_ == nullptr) {
            throw std::runtime_error("No block to leave");
        }

        LuaOwnedPtr<BlockInfo> block = std::move(currentBlockOwner_);
        currentBlockOwner_ = std::move(block->previousOwner_);
        return block;
    }

    void reset() {
        currentBlockOwner_.reset();
        jpc_ = NO_JUMP;
    }

    [[nodiscard]] BlockInfo* currentBlock() const noexcept {
        return currentBlockOwner_.get();
    }

    [[nodiscard]] i32 pendingJumps() const noexcept {
        return jpc_;
    }

    [[nodiscard]] i32 takePendingJumps() noexcept {
        const i32 pending = jpc_;
        jpc_ = NO_JUMP;
        return pending;
    }

    void setPendingJumps(i32 list) noexcept {
        jpc_ = list;
    }

private:
    LuaAllocator allocator_;
    LuaOwnedPtr<BlockInfo> currentBlockOwner_;
    i32 jpc_ = NO_JUMP;
};

} // namespace Lua
