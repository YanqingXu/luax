/**
 * @file ast.cpp
 * @brief AST节点实现
 */

#include "ast.hpp"

#include <algorithm>

namespace luax::core {

// =====================================================================
// 辅助函数：从variant中获取行号和列号
// =====================================================================

namespace {

// 只访问直接孩子。构造时读取缓存，入口验证时遍历实际结构，保持两者的节点覆盖一致。
template <typename Visitor> struct AstChildren {
    Visitor& visitor;

    template <typename Node> void each(const LuaOwnedPtr<Node>& node) const {
        if (node)
            visitor(*node);
    }
    template <typename Node> void each(const OwnedVec<LuaOwnedPtr<Node>>& nodes) const {
        for (const auto& node : nodes)
            each(node);
    }

    void operator()(const NilExpr&) const {}
    void operator()(const BoolExpr&) const {}
    void operator()(const NumberExpr&) const {}
    void operator()(const StringExpr&) const {}
    void operator()(const VarargExpr&) const {}
    void operator()(const NameExpr&) const {}
    void operator()(const BinaryExpr& node) const {
        each(node.left);
        each(node.right);
    }
    void operator()(const UnaryExpr& node) const {
        each(node.operand);
    }
    void operator()(const TableExpr& node) const {
        for (const auto& field : node.fields) {
            each(field.key);
            each(field.value);
        }
    }
    void operator()(const CallExpr& node) const {
        each(node.func);
        each(node.args);
    }
    void operator()(const IndexExpr& node) const {
        each(node.table);
        each(node.index);
    }
    void operator()(const MemberExpr& node) const {
        each(node.table);
    }
    void operator()(const FunctionExpr& node) const {
        each(node.body);
    }
    void operator()(const ParenExpr& node) const {
        each(node.expression);
    }

    void operator()(const EmptyStmt&) const {}
    void operator()(const BreakStmt&) const {}
    void operator()(const AssignStmt& node) const {
        each(node.targets);
        each(node.values);
    }
    void operator()(const LocalStmt& node) const {
        each(node.values);
    }
    void operator()(const CallStmt& node) const {
        each(node.call);
    }
    void operator()(const IfStmt& node) const {
        for (const auto& branch : node.branches) {
            each(branch.condition);
            each(branch.body);
        }
        each(node.elseBranch);
    }
    void operator()(const WhileStmt& node) const {
        each(node.condition);
        each(node.body);
    }
    void operator()(const RepeatStmt& node) const {
        each(node.body);
        each(node.condition);
    }
    void operator()(const ForNumStmt& node) const {
        each(node.init);
        each(node.limit);
        each(node.step);
        each(node.body);
    }
    void operator()(const ForInStmt& node) const {
        each(node.iterators);
        each(node.body);
    }
    void operator()(const FunctionStmt& node) const {
        each(node.body);
    }
    void operator()(const ReturnStmt& node) const {
        each(node.values);
    }
    void operator()(const DoStmt& node) const {
        each(node.body);
    }
};

template <typename Variant> usize cachedDepth(const Variant& variant) noexcept {
    usize childDepth = 0;
    auto collect = [&](const auto& child) { childDepth = std::max(childDepth, child.getDepth()); };
    std::visit(AstChildren{collect}, variant);
    return childDepth + 1;
}

struct AstDepthValidator {
    usize limit;
    usize depth = 0;
    luax::Opt<SourceLocation> violation;

    template <typename Node> void operator()(const Node& node) noexcept {
        if (violation)
            return;
        if (depth >= limit) {
            violation.emplace(node.getLine(), node.getColumn());
            return;
        }
        ++depth;
        std::visit(AstChildren{*this}, node.variant);
        --depth;
    }
};

// 获取表达式的行号
struct GetExprLine {
    i32 operator()(const NilExpr& e) const {
        return e.line;
    }
    i32 operator()(const BoolExpr& e) const {
        return e.line;
    }
    i32 operator()(const NumberExpr& e) const {
        return e.line;
    }
    i32 operator()(const StringExpr& e) const {
        return e.line;
    }
    i32 operator()(const VarargExpr& e) const {
        return e.line;
    }
    i32 operator()(const NameExpr& e) const {
        return e.line;
    }
    i32 operator()(const BinaryExpr& e) const {
        return e.line;
    }
    i32 operator()(const UnaryExpr& e) const {
        return e.line;
    }
    i32 operator()(const TableExpr& e) const {
        return e.line;
    }
    i32 operator()(const CallExpr& e) const {
        return e.line;
    }
    i32 operator()(const IndexExpr& e) const {
        return e.line;
    }
    i32 operator()(const MemberExpr& e) const {
        return e.line;
    }
    i32 operator()(const FunctionExpr& e) const {
        return e.line;
    }
    i32 operator()(const ParenExpr& e) const {
        return e.line;
    }
};

// 获取表达式的列号
struct GetExprColumn {
    i32 operator()(const NilExpr& e) const {
        return e.column;
    }
    i32 operator()(const BoolExpr& e) const {
        return e.column;
    }
    i32 operator()(const NumberExpr& e) const {
        return e.column;
    }
    i32 operator()(const StringExpr& e) const {
        return e.column;
    }
    i32 operator()(const VarargExpr& e) const {
        return e.column;
    }
    i32 operator()(const NameExpr& e) const {
        return e.column;
    }
    i32 operator()(const BinaryExpr& e) const {
        return e.column;
    }
    i32 operator()(const UnaryExpr& e) const {
        return e.column;
    }
    i32 operator()(const TableExpr& e) const {
        return e.column;
    }
    i32 operator()(const CallExpr& e) const {
        return e.column;
    }
    i32 operator()(const IndexExpr& e) const {
        return e.column;
    }
    i32 operator()(const MemberExpr& e) const {
        return e.column;
    }
    i32 operator()(const FunctionExpr& e) const {
        return e.column;
    }
    i32 operator()(const ParenExpr& e) const {
        return e.column;
    }
};

// 获取语句的行号
struct GetStmtLine {
    i32 operator()(const EmptyStmt& s) const {
        return s.line;
    }
    i32 operator()(const AssignStmt& s) const {
        return s.line;
    }
    i32 operator()(const LocalStmt& s) const {
        return s.line;
    }
    i32 operator()(const CallStmt& s) const {
        return s.line;
    }
    i32 operator()(const IfStmt& s) const {
        return s.line;
    }
    i32 operator()(const WhileStmt& s) const {
        return s.line;
    }
    i32 operator()(const RepeatStmt& s) const {
        return s.line;
    }
    i32 operator()(const ForNumStmt& s) const {
        return s.line;
    }
    i32 operator()(const ForInStmt& s) const {
        return s.line;
    }
    i32 operator()(const FunctionStmt& s) const {
        return s.line;
    }
    i32 operator()(const ReturnStmt& s) const {
        return s.line;
    }
    i32 operator()(const BreakStmt& s) const {
        return s.line;
    }
    i32 operator()(const DoStmt& s) const {
        return s.line;
    }
};

// 获取语句覆盖的最后一行
struct GetStmtEndLine {
    i32 operator()(const EmptyStmt& s) const {
        return s.line;
    }
    i32 operator()(const AssignStmt& s) const {
        return s.line;
    }
    i32 operator()(const LocalStmt& s) const {
        return s.line;
    }
    i32 operator()(const CallStmt& s) const {
        return s.line;
    }
    i32 operator()(const IfStmt& s) const {
        return s.endLine > 0 ? s.endLine : s.line;
    }
    i32 operator()(const WhileStmt& s) const {
        return s.endLine > 0 ? s.endLine : s.line;
    }
    i32 operator()(const RepeatStmt& s) const {
        return s.endLine > 0 ? s.endLine : s.line;
    }
    i32 operator()(const ForNumStmt& s) const {
        return s.endLine > 0 ? s.endLine : s.line;
    }
    i32 operator()(const ForInStmt& s) const {
        return s.endLine > 0 ? s.endLine : s.line;
    }
    i32 operator()(const FunctionStmt& s) const {
        return s.endLine > 0 ? s.endLine : s.line;
    }
    i32 operator()(const ReturnStmt& s) const {
        return s.line;
    }
    i32 operator()(const BreakStmt& s) const {
        return s.line;
    }
    i32 operator()(const DoStmt& s) const {
        return s.endLine > 0 ? s.endLine : s.line;
    }
};

// 获取语句的列号
struct GetStmtColumn {
    i32 operator()(const EmptyStmt& s) const {
        return s.column;
    }
    i32 operator()(const AssignStmt& s) const {
        return s.column;
    }
    i32 operator()(const LocalStmt& s) const {
        return s.column;
    }
    i32 operator()(const CallStmt& s) const {
        return s.column;
    }
    i32 operator()(const IfStmt& s) const {
        return s.column;
    }
    i32 operator()(const WhileStmt& s) const {
        return s.column;
    }
    i32 operator()(const RepeatStmt& s) const {
        return s.column;
    }
    i32 operator()(const ForNumStmt& s) const {
        return s.column;
    }
    i32 operator()(const ForInStmt& s) const {
        return s.column;
    }
    i32 operator()(const FunctionStmt& s) const {
        return s.column;
    }
    i32 operator()(const ReturnStmt& s) const {
        return s.column;
    }
    i32 operator()(const BreakStmt& s) const {
        return s.column;
    }
    i32 operator()(const DoStmt& s) const {
        return s.column;
    }
};

} // namespace

usize astDepth(const ExprVariant& variant) noexcept {
    return cachedDepth(variant);
}

usize astDepth(const StmtVariant& variant) noexcept {
    return cachedDepth(variant);
}

luax::Opt<SourceLocation> findAstDepthViolation(const Chunk& chunk, usize maxDepth) noexcept {
    AstDepthValidator validator{std::min(maxDepth, kMaxAstDepth), 0, std::nullopt};
    for (const auto& statement : chunk.statements) {
        if (statement) validator(*statement);
        if (validator.violation) break;
    }
    return validator.violation;
}

// =====================================================================
// Expr实现
// =====================================================================

i32 Expr::getLine() const {
    return std::visit(GetExprLine{}, variant);
}

i32 Expr::getColumn() const {
    return std::visit(GetExprColumn{}, variant);
}

// =====================================================================
// Stmt实现
// =====================================================================

i32 Stmt::getLine() const {
    return std::visit(GetStmtLine{}, variant);
}

i32 Stmt::getColumn() const {
    return std::visit(GetStmtColumn{}, variant);
}

i32 Stmt::getEndLine() const {
    return std::visit(GetStmtEndLine{}, variant);
}

} // namespace luax::core
