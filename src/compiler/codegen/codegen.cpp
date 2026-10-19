/**
 * @file codegen.cpp
 * @brief Lua字节码生成器实现
 */

#include "compiler/codegen/codegen.hpp"
#include "compiler/codegen/gc_allocation_guard.hpp"
#include "core/gc_string.hpp"
#include "core/string_pool.hpp"
#include "core/value.hpp"
#include "gc/garbage_collector.hpp"
#include <expected>
#include <memory>
#include <new>
#include <stdexcept>

namespace luax::core {

namespace {

// 绑定只在本轮编译中有效；未提交对象的销毁由 GCAllocationGuard 独占。
class CodegenBindingGuard final {
public:
    explicit CodegenBindingGuard(CodegenState& state) noexcept : state_(state) {}
    CodegenBindingGuard(const CodegenBindingGuard&) = delete;
    CodegenBindingGuard& operator=(const CodegenBindingGuard&) = delete;

    ~CodegenBindingGuard() noexcept {
        state_.proto = nullptr;
        state_.bytecode = BytecodeBuilder();
        state_.registers.bind(nullptr);
    }

private:
    CodegenState& state_;
};

} // 命名空间

// =====================================================================
// 构造和析构
// =====================================================================

CodeGenerator::CodeGenerator(StringPool* pool)
    : state_(RuntimeServices::fromSingletons(), pool), jumps_(state_), ops_(state_, jumps_), scopes_(state_, jumps_),
      binder_(state_, scopes_), expressions_(*this), statements_(*this), functions_(*this) {
    if (pool == nullptr) {
        throw std::invalid_argument("StringPool cannot be null");
    }
}

CodeGenerator::CodeGenerator(RuntimeServices& services)
    : state_(services), jumps_(state_), ops_(state_, jumps_), scopes_(state_, jumps_), binder_(state_, scopes_),
      expressions_(*this), statements_(*this), functions_(*this) {}

CodeGenerator::~CodeGenerator() {
    // Proto由GC管理
}

// =====================================================================
// 主生成函数
// =====================================================================

Proto* CodeGenerator::generate(const Chunk& chunk, StrView sourceName) {
    auto generated = tryGenerate(chunk, sourceName);
    if (!generated) {
        throw generated.error();
    }
    return *generated;
}

luax::Expect<Proto*, CodegenError> CodeGenerator::tryGenerate(const Chunk& chunk, StrView sourceName) {
    CodegenBindingGuard binding(state_);
    try {
        const auto& policy = state_.services.globalState.getCompilationPolicy();
        if (const auto location = findAstDepthViolation(chunk, policy.maxNesting)) {
            return luax::Unexpect<CodegenError>(
                CodegenError(OwnedStr("chunk has too many syntax levels (AST depth limit exceeded) at line ") +
                             integerToStr(location->line) + ", column " + integerToStr(location->column)));
        }
        return generateUnchecked(chunk, sourceName);
    } catch (const std::bad_alloc&) {
        throw;
    } catch (const CodegenError& error) {
        return luax::Unexpect<CodegenError>(error);
    } catch (const LuaError& error) {
        return luax::Unexpect<CodegenError>(CodegenError(error.what()));
    } catch (const std::exception& error) {
        return luax::Unexpect<CodegenError>(CodegenError(error.what()));
    }
}

Proto* CodeGenerator::generateUnchecked(const Chunk& chunk, StrView sourceName) {
    // 创建新的Proto对象
    if (state_.parent == nullptr) {
        state_.compilationBudget = std::allocate_shared<CompilationBudget>(
            LuaSnapshotStdAllocator<CompilationBudget>(&state_.services.compilerAllocator),
            state_.services.globalState.getCompilationPolicy(), &state_.services.globalState.getExecutionPolicy());
    }
    state_.compilationBudget->consumeFunction();
    GCAllocationGuard<Proto> protoGuard(state_.services.gc, state_.proto);
    state_.resetForProto(*state_.proto, true);
    state_.bytecode.setSource(sourceName);
    state_.proto->setDebugName(state_.pool->intern("<chunk>"));

    // 生成语句块
    statements_.block(chunk.statements);

    // 保留一个兜底 RETURN，覆盖条件分支 return 后仍可落出的路径。
    i32 finalLine = chunk.statements.empty() ? state_.currentLine : chunk.statements.back()->getEndLine();
    {
        LineGuard line(state_, finalLine);
        codeABC(OpCode::RETURN, 0, 1, 0); // 无返回值的 return
    }

    attachDebugMetadata();

    return protoGuard.commit();
}

// =====================================================================
// 指令生成
// =====================================================================

i32 CodeGenerator::codeABC(OpCode op, i32 a, i32 b, i32 c) {
    return ops_.codeABC(op, a, b, c);
}

i32 CodeGenerator::codeABx(OpCode op, i32 a, i32 bx) {
    return ops_.codeABx(op, a, bx);
}

i32 CodeGenerator::codeAsBx(OpCode op, i32 a, i32 sbx) {
    return ops_.codeAsBx(op, a, sbx);
}

} // 命名空间 luax::core
