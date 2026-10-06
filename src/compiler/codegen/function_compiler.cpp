/**
 * @file function_compiler.cpp
 * @brief 函数原型编译边界的实现
 */

#include "compiler/codegen/function_compiler.hpp"
#include "compiler/codegen/codegen.hpp"
#include "compiler/codegen/codegen_types.hpp"
#include "compiler/codegen/gc_allocation_guard.hpp"

namespace Lua {

namespace {

// Only inspect this function's body; nested functions own their varargs.
bool usesDirectVararg(const Expr& expr);
bool usesDirectVararg(const Stmt& stmt);

template <typename Node>
bool usesDirectVararg(const UPtr<Node>& node) {
    return node && usesDirectVararg(*node);
}

template <typename Node>
bool usesDirectVararg(const Vec<UPtr<Node>>& nodes) {
    for (const auto& node : nodes) {
        if (usesDirectVararg(node)) {
            return true;
        }
    }
    return false;
}

bool usesDirectVararg(const Vec<TableField>& fields) {
    for (const TableField& field : fields) {
        if (usesDirectVararg(field.key) || usesDirectVararg(field.value)) {
            return true;
        }
    }
    return false;
}

bool usesDirectVararg(const Expr& expr) {
    return std::visit(
        ValueResultVisitor{
            [](const VarargExpr&) { return true; },
            [](const NilExpr&) { return false; },
            [](const BoolExpr&) { return false; },
            [](const NumberExpr&) { return false; },
            [](const StringExpr&) { return false; },
            [](const NameExpr&) { return false; },
            [](const FunctionExpr&) { return false; },
            [](const BinaryExpr& e) { return usesDirectVararg(e.left) || usesDirectVararg(e.right); },
            [](const UnaryExpr& e) { return usesDirectVararg(e.operand); },
            [](const TableExpr& e) { return usesDirectVararg(e.fields); },
            [](const CallExpr& e) { return usesDirectVararg(e.func) || usesDirectVararg(e.args); },
            [](const IndexExpr& e) { return usesDirectVararg(e.table) || usesDirectVararg(e.index); },
            [](const MemberExpr& e) { return usesDirectVararg(e.table); },
            [](const ParenExpr& e) { return usesDirectVararg(e.expression); },
        },
        expr.variant);
}

bool usesDirectVararg(const Stmt& stmt) {
    return std::visit(
        ValueResultVisitor{
            [](const EmptyStmt&) { return false; },
            [](const BreakStmt&) { return false; },
            [](const FunctionStmt&) { return false; },
            [](const AssignStmt& s) { return usesDirectVararg(s.targets) || usesDirectVararg(s.values); },
            [](const LocalStmt& s) { return usesDirectVararg(s.values); },
            [](const CallStmt& s) { return usesDirectVararg(s.call); },
            [](const IfStmt& s) {
                for (const IfStmt::Branch& branch : s.branches) {
                    if (usesDirectVararg(branch.condition) || usesDirectVararg(branch.body)) {
                        return true;
                    }
                }
                return usesDirectVararg(s.elseBranch);
            },
            [](const WhileStmt& s) { return usesDirectVararg(s.condition) || usesDirectVararg(s.body); },
            [](const RepeatStmt& s) { return usesDirectVararg(s.body) || usesDirectVararg(s.condition); },
            [](const ForNumStmt& s) {
                return usesDirectVararg(s.init) || usesDirectVararg(s.limit) || usesDirectVararg(s.step) ||
                       usesDirectVararg(s.body);
            },
            [](const ForInStmt& s) { return usesDirectVararg(s.iterators) || usesDirectVararg(s.body); },
            [](const ReturnStmt& s) { return usesDirectVararg(s.values); },
            [](const DoStmt& s) { return usesDirectVararg(s.body); },
        },
        stmt.variant);
}

} // namespace

CompiledFunction FunctionCompiler::compile(const Vec<Str>& params, bool isVararg, const Vec<StmtPtr>& body,
                                           i32 linedefined, i32 lastlinedefined) {
    CodeGenerator child(owner_.state_.services);
    child.state_.parent = &owner_;
    child.state_.compilationBudget = owner_.state_.compilationBudget;

    const bool needsCompatArg = isVararg && !usesDirectVararg(body);
    u8 varargFlags = 0;
    if (isVararg) {
        varargFlags = VARARG_ISVARARG;
        if (needsCompatArg) {
            varargFlags |= VARARG_HASARG | VARARG_NEEDSARG;
        }
    }

    owner_.state_.compilationBudget->consumeFunction();
    GCAllocationGuard<Proto> protoGuard(owner_.state_.services.gc);
    Proto* newProto = protoGuard.get();
    newProto->setLanguageProfile(owner_.state_.services.globalState.getLanguageProfile());
    newProto->setNumParams(static_cast<u8>(params.size()));
    newProto->setLineDefined(linedefined);
    newProto->setLastLineDefined(lastlinedefined);

    if (owner_.state_.proto != nullptr) {
        newProto->setSource(owner_.state_.proto->getSource());
    }

    child.state_.resetForProto(*newProto, isVararg);
    newProto->setVarargFlags(varargFlags);
    child.state_.currentLine = linedefined;

    for (const Str& param : params) {
        child.scopes_.addLocalVar(param);
    }
    child.scopes_.adjustLocalVars(static_cast<i32>(params.size()));

    if (needsCompatArg) {
        child.scopes_.addLocalVar("arg");
        child.scopes_.adjustLocalVars(1);
    }

    child.statements_.block(body);

    {
        i32 savedLine = child.state_.currentLine;
        child.state_.currentLine = lastlinedefined > 0 ? lastlinedefined : linedefined;
        child.codeABC(OpCode::RETURN, 0, 1, 0);
        child.state_.currentLine = savedLine;
    }

    newProto->setNumUpvalues(static_cast<u8>(child.scopes_.upvalues().size()));
    for (const UpvalueCapture& uv : child.scopes_.upvalues()) {
        newProto->addUpvalueName(owner_.state_.pool->intern(uv.name));
    }

    child.functions_.attachDebugMetadata();

    if (static_cast<i32>(newProto->getMaxStackSize()) < child.state_.registers.current()) {
        newProto->setMaxStackSize(static_cast<u8>(child.state_.registers.current()));
    }

    CompiledFunction compiled;
    compiled.upvalues = child.scopes_.upvalues();
    compiled.protoIndex = owner_.state_.bytecode.addSubProto(newProto);
    compiled.proto = protoGuard.commit();
    return compiled;
}

void FunctionCompiler::emitClosureUpvalues(const Vec<UpvalueCapture>& upvalues) {
    for (const UpvalueCapture& uv : upvalues) {
        if (uv.inStack) {
            owner_.codeABC(OpCode::MOVE, 0, uv.index, 0);
        } else {
            owner_.codeABC(OpCode::GETUPVAL, 0, uv.index, 0);
        }
    }
}

void FunctionCompiler::attachDebugMetadata() {
    if (owner_.state_.proto == nullptr) {
        return;
    }

    for (const LocalVar& local : owner_.scopes_.localVars()) {
        i32 endpc = local.endpc >= 0 ? local.endpc : owner_.state_.bytecode.instructionCount();
        owner_.state_.bytecode.addLocalDebug(local.name, local.startpc, endpc, local.reg);
    }
}

} // namespace Lua
