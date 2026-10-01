#include "tools/ast_lint.hpp"
#include "compiler/parser/parser.hpp"
#include <map>
#include <type_traits>

namespace Lua::ToolSupport {
namespace {
struct Info {
    std::string type = "Dynamic", target;
    bool operator==(const Info&) const = default;
};
using Infos = std::vector<Info>;
struct FunctionInfo {
    Infos arguments, results;
};
class Analyzer {
public:
    Analyzer(const HostApiSchema& schema, const std::set<std::string, std::less<>>& capabilities)
        : schema_(schema), capabilities_(capabilities) {
        scopes_.emplace_back();
    }
    std::vector<LintDiagnostic> run(const Chunk& chunk) {
        block(chunk.statements);
        return std::move(diagnostics_);
    }

private:
    void diagnose(const SourceLocation& node, std::string code, std::string message) {
        if (diagnostics_.size() < 256)
            diagnostics_.push_back({static_cast<std::size_t>(std::max(1, node.line)),
                                    static_cast<std::size_t>(std::max(1, node.column)), std::move(code),
                                    std::move(message)});
    }
    Info* local(std::string_view name) {
        for (auto scope = scopes_.rbegin(); scope != scopes_.rend(); ++scope) {
            auto found = scope->find(std::string(name));
            if (found != scope->end())
                return &found->second;
        }
        return nullptr;
    }
    std::string qualified(const Expr& expression) {
        return std::visit(
            [&](const auto& node) -> std::string {
                using N = std::decay_t<decltype(node)>;
                if constexpr (std::is_same_v<N, NameExpr>) {
                    if (auto value = local(node.name))
                        return value->target;
                    return std::string(node.name);
                } else if constexpr (std::is_same_v<N, MemberExpr>) {
                    auto prefix = qualified(*node.table);
                    return prefix.empty() ? "" : prefix + "." + std::string(node.member);
                } else if constexpr (std::is_same_v<N, IndexExpr>) {
                    auto prefix = qualified(*node.table);
                    if (auto key = std::get_if<StringExpr>(&node.index->variant))
                        return prefix.empty() ? "" : prefix + "." + std::string(key->value);
                } else if constexpr (std::is_same_v<N, ParenExpr>)
                    return qualified(*node.expression);
                return "";
            },
            expression.variant);
    }
    bool domain(std::string name) const {
        if (name.ends_with('?'))
            name.pop_back();
        if (name.starts_with("TaggedScalar<") || name.starts_with("ObjectHandle<"))
            return true;
        for (const auto& type : schema_.types)
            if (type.name == name)
                return true;
        return name.ends_with("Id") && name != "Dynamic";
    }
    static bool compatible(std::string expected, std::string actual) {
        if (expected == "Dynamic" || actual == "Dynamic")
            return true;
        if (expected.ends_with('?')) {
            if (actual == "Nil")
                return true;
            expected.pop_back();
        }
        return expected == actual || (expected == "Number" && actual == "Integer");
    }
    Info scalar(const Expr& value) {
        auto result = expression(value);
        return result.empty() ? Info{"Nil", {}} : result[0];
    }
    Infos values(const Vec<ExprPtr>& expressions) {
        Infos result;
        for (std::size_t i = 0; i < expressions.size(); ++i) {
            auto types = expression(*expressions[i]);
            if (types.empty())
                types.push_back({"Nil", {}});
            if (i + 1 != expressions.size())
                types.resize(1);
            result.insert(result.end(), types.begin(), types.end());
        }
        return result;
    }
    void constrain(const Expr& argument, const Info& expected) {
        if (auto name = std::get_if<NameExpr>(&argument.variant))
            if (auto current = local(name->name); current && current->type == "Dynamic")
                current->type = expected.type;
    }
    Infos call(const CallExpr& node, bool used) {
        const auto name = qualified(*node.func);
        (void)expression(*node.func);
        auto arguments = values(node.args);
        if (name.starts_with("io.") || name.starts_with("os.") || name.starts_with("package.") ||
            (name.starts_with("debug.") && name != "debug.info" && name != "debug.traceback"))
            diagnose(node, "LX1002", "forbidden standard-library API: " + name);
        if (name == "math.randomseed")
            seeded_ = true;
        if ((name == "math.random" && !seeded_) || name == "host.wallClock" || name == "host.random")
            diagnose(node, "LX1003", "random source needs an explicit seed or replay-aware Host service");
        for (const auto& entry : schema_.entries) {
            if (entry.kind != HostApiKind::function || entry.name != name)
                continue;
            for (const auto& capability : entry.requiredCapabilities)
                if (!capabilities_.contains(capability))
                    diagnose(node, "LX1006", "Host API requires capability '" + capability + "'");
            if (entry.argumentTypes.empty()) {
                if (entry.modeOrType == "async" && !used)
                    diagnose(node, "LX1004", "async Host result is not handled");
                return {{"Dynamic", {}}};
            }
            std::vector<std::size_t> candidates;
            for (std::size_t signature = 0; signature < entry.argumentTypes.size(); ++signature) {
                const auto& expected = entry.argumentTypes[signature];
                bool matched = expected.size() == arguments.size();
                if (matched)
                    for (std::size_t i = 0; i < expected.size(); ++i)
                        if (!compatible(expected[i], arguments[i].type))
                            matched = false;
                if (matched)
                    candidates.push_back(signature);
            }
            if (candidates.empty()) {
                diagnose(node, "LX1007", "Host argument type/arity mismatch: " + name);
                return {{"Dynamic", {}}};
            }
            Infos result;
            const auto first = candidates.front();
            if (!used && std::all_of(candidates.begin(), candidates.end(), [&](auto candidate) {
                    return entry.asynchronous[candidate] && !entry.resultTypes[candidate].empty();
                }))
                diagnose(node, "LX1004", "async Host result is not handled");
            for (const auto& type : entry.resultTypes[first])
                result.push_back({type, {}});
            for (std::size_t argument = 0; argument < std::min(arguments.size(), node.args.size()); ++argument) {
                if (argument + 1 == node.args.size() && arguments.size() > node.args.size())
                    continue;
                const auto& expected = entry.argumentTypes[first][argument];
                bool common = true;
                for (auto candidate : candidates)
                    if (entry.argumentTypes[candidate][argument] != expected)
                        common = false;
                if (common)
                    constrain(*node.args[argument], {expected, {}});
            }
            for (auto candidate : candidates) {
                if (entry.resultTypes[candidate] != entry.resultTypes[first])
                    return {{"Dynamic", {}}};
            }
            return result;
        }
        if (auto function = functions_.find(name); function != functions_.end())
            return function->second.results;
        if (name.starts_with("integer.")) {
            for (const auto& argument : arguments)
                if (domain(argument.type))
                    diagnose(node, "LX1005", "domain ID used as an integer");
            if (name == "integer.tonumber")
                return {{"Number", {}}};
            if (name == "integer.create" || name == "integer.fromstring")
                return {{"Dynamic", {}}};
            const bool comparison = name == "integer.btest" || name == "integer.lt" || name == "integer.le" ||
                                    name == "integer.gt" || name == "integer.ge" || name == "integer.ult" ||
                                    name == "integer.ule" || name == "integer.ugt" || name == "integer.uge";
            return {{comparison ? "Boolean" : "Integer", {}}};
        }
        if (name == "random.new" || name == "random.clone")
            return {{"RandomStream", {}}};
        if (name == "random.integer" || name == "time.now_ms" || name == "time.parse_utc" || name == "utf8.len")
            return {{"Integer", {}}};
        if (name == "random.number")
            return {{"Number", {}}};
        if (name == "time.format_utc" || name == "debug.traceback" || name == "json.encode" ||
            (name.starts_with("codec.") && name.ends_with("encode")))
            return {{"String", {}}};
        return {{"Dynamic", {}}};
    }
    Infos expression(const Expr& value, bool used = true) {
        return std::visit(
            [&](const auto& node) -> Infos {
                using N = std::decay_t<decltype(node)>;
                if constexpr (std::is_same_v<N, NilExpr>)
                    return {{"Nil", {}}};
                else if constexpr (std::is_same_v<N, BoolExpr>)
                    return {{"Boolean", {}}};
                else if constexpr (std::is_same_v<N, NumberExpr>)
                    return {{std::holds_alternative<LuaInteger>(node.value) ? "Integer" : "Number", {}}};
                else if constexpr (std::is_same_v<N, StringExpr>)
                    return {{"String", {}}};
                else if constexpr (std::is_same_v<N, NameExpr>) {
                    if (auto result = local(node.name))
                        return {*result};
                    for (const auto& entry : schema_.entries)
                        if (entry.name == std::string_view(node.name) && entry.kind == HostApiKind::constant)
                            return {{entry.modeOrType, {}}};
                    return {{"Dynamic", std::string(node.name)}};
                } else if constexpr (std::is_same_v<N, BinaryExpr>) {
                    auto left = scalar(*node.left), right = scalar(*node.right);
                    const bool comparison = node.op >= BinaryExpr::Op::Eq && node.op <= BinaryExpr::Op::Ge;
                    const bool logical = node.op == BinaryExpr::Op::And || node.op == BinaryExpr::Op::Or;
                    if (!comparison && !logical && (domain(left.type) || domain(right.type)))
                        diagnose(node, "LX1005", "domain ID used in arithmetic");
                    if (comparison && domain(left.type) && domain(right.type) && left.type != right.type)
                        diagnose(node, "LX1007", "different domain ID types compared");
                    if (schema_.version == 1 && !comparison && !logical) {
                        for (const auto* operand : {node.left.get(), node.right.get()})
                            if (auto name = std::get_if<NameExpr>(&operand->variant);
                                name && (name->name.ends_with("Id") || name->name.ends_with("_id")))
                                diagnose(node, "LX1005", "opaque ID used in arithmetic (legacy schema)");
                    }
                    if (comparison)
                        return {{"Boolean", {}}};
                    if (logical)
                        return {left == right ? left : Info{}};
                    if (node.op == BinaryExpr::Op::Concat)
                        return {{"String", {}}};
                    if (left.type == "Dynamic" || right.type == "Dynamic")
                        return {{"Dynamic", {}}};
                    return {{node.op != BinaryExpr::Op::Div && node.op != BinaryExpr::Op::Pow &&
                                     left.type == "Integer" && right.type == "Integer"
                                 ? "Integer"
                                 : "Number",
                             {}}};
                } else if constexpr (std::is_same_v<N, UnaryExpr>) {
                    auto operand = scalar(*node.operand);
                    if (node.op == UnaryExpr::Op::Neg && domain(operand.type))
                        diagnose(node, "LX1005", "domain ID negated");
                    return {{node.op == UnaryExpr::Op::Not   ? "Boolean"
                             : node.op == UnaryExpr::Op::Len ? "Integer"
                                                             : operand.type,
                             {}}};
                } else if constexpr (std::is_same_v<N, CallExpr>)
                    return call(node, used);
                else if constexpr (std::is_same_v<N, MemberExpr> || std::is_same_v<N, IndexExpr>) {
                    (void)expression(*node.table);
                    if constexpr (std::is_same_v<N, IndexExpr>)
                        (void)expression(*node.index);
                    auto name = qualified(value);
                    for (const auto& entry : schema_.entries)
                        if (entry.name == name && entry.kind == HostApiKind::constant)
                            return {{entry.modeOrType, {}}};
                    return {{"Dynamic", std::move(name)}};
                } else if constexpr (std::is_same_v<N, TableExpr>) {
                    for (const auto& field : node.fields) {
                        if (field.key)
                            (void)expression(*field.key);
                        (void)expression(*field.value);
                    }
                    return {{"Table", {}}};
                } else if constexpr (std::is_same_v<N, FunctionExpr>) {
                    (void)function(node.params, node.body);
                    return {{"Function", {}}};
                } else if constexpr (std::is_same_v<N, ParenExpr>)
                    return {scalar(*node.expression)};
                else
                    return {{"Dynamic", {}}};
            },
            value.variant);
    }
    FunctionInfo function(const Vec<Str>& parameters, const Vec<StmtPtr>& body) {
        const bool previousSeed = seeded_;
        scopes_.emplace_back();
        returns_.emplace_back();
        for (const auto& name : parameters)
            scopes_.back()[std::string(name)] = {};
        block(body);
        FunctionInfo result;
        for (const auto& name : parameters)
            result.arguments.push_back(scopes_.back().at(std::string(name)));
        result.results = returns_.back();
        returns_.pop_back();
        scopes_.pop_back();
        seeded_ = previousSeed;
        return result;
    }
    void nested(const Vec<StmtPtr>& statements) {
        scopes_.emplace_back();
        block(statements);
        scopes_.pop_back();
    }
    void block(const Vec<StmtPtr>& statements) {
        for (const auto& statement : statements)
            std::visit(
                [&](const auto& node) {
                    using N = std::decay_t<decltype(node)>;
                    if constexpr (std::is_same_v<N, LocalStmt>) {
                        auto types = values(node.values);
                        for (std::size_t i = 0; i < node.names.size(); ++i)
                            scopes_.back()[std::string(node.names[i])] = i < types.size() ? types[i] : Info{"Nil", {}};
                    } else if constexpr (std::is_same_v<N, AssignStmt>) {
                        auto types = values(node.values);
                        for (std::size_t i = 0; i < node.targets.size(); ++i) {
                            const auto& target = *node.targets[i];
                            if (auto name = std::get_if<NameExpr>(&target.variant)) {
                                if (auto value = local(name->name))
                                    *value = i < types.size() ? types[i] : Info{"Nil", {}};
                                else
                                    diagnose(node, "LX1001", "implicit global assignment: " + std::string(name->name));
                            } else {
                                auto targetName = qualified(target);
                                if (targetName.starts_with("_G."))
                                    diagnose(node, "LX1001", "global mutation through _G");
                                (void)expression(target);
                            }
                        }
                    } else if constexpr (std::is_same_v<N, CallStmt>)
                        (void)expression(*node.call, false);
                    else if constexpr (std::is_same_v<N, FunctionStmt>) {
                        std::string name;
                        for (const auto& segment : node.tablePath) {
                            if (!name.empty())
                                name += '.';
                            name += segment;
                        }
                        if (!name.empty())
                            name += '.';
                        name += node.name;
                        if (node.isLocal) {
                            name = "#local" + std::to_string(functions_.size()) + ":" + name;
                            scopes_.back()[std::string(node.name)] = {"Function", name};
                        }
                        functions_[name] = {{}, {Info{}}};
                        functions_[name] = function(node.params, node.body);
                        // Top-level named functions are explicit strict-profile module exports.
                    } else if constexpr (std::is_same_v<N, ReturnStmt>) {
                        auto result = values(node.values);
                        if (!returns_.empty()) {
                            if (returns_.back().empty())
                                returns_.back() = result;
                            else if (returns_.back() != result)
                                returns_.back() = {Info{}};
                        }
                    } else if constexpr (std::is_same_v<N, IfStmt>) {
                        const auto before = scopes_;
                        const bool seedBefore = seeded_;
                        auto merged = before;
                        const auto merge = [&] {
                            for (std::size_t i = 0; i < merged.size(); ++i)
                                for (auto& [name, info] : merged[i])
                                    if (scopes_[i].at(name) != info)
                                        info = {};
                        };
                        for (const auto& branch : node.branches) {
                            scopes_ = before;
                            seeded_ = seedBefore;
                            (void)expression(*branch.condition);
                            nested(branch.body);
                            merge();
                        }
                        scopes_ = before;
                        seeded_ = seedBefore;
                        nested(node.elseBranch);
                        merge();
                        scopes_ = std::move(merged);
                        seeded_ = seedBefore;
                    } else if constexpr (std::is_same_v<N, WhileStmt>) {
                        (void)expression(*node.condition);
                        nested(node.body);
                    } else if constexpr (std::is_same_v<N, RepeatStmt>) {
                        scopes_.emplace_back();
                        block(node.body);
                        (void)expression(*node.condition);
                        scopes_.pop_back();
                    } else if constexpr (std::is_same_v<N, ForNumStmt>) {
                        auto init = scalar(*node.init);
                        (void)expression(*node.limit);
                        if (node.step)
                            (void)expression(*node.step);
                        scopes_.emplace_back();
                        scopes_.back()[std::string(node.var)] = init;
                        block(node.body);
                        scopes_.pop_back();
                    } else if constexpr (std::is_same_v<N, ForInStmt>) {
                        (void)values(node.iterators);
                        scopes_.emplace_back();
                        for (const auto& var : node.vars)
                            scopes_.back()[std::string(var)] = {};
                        block(node.body);
                        scopes_.pop_back();
                    } else if constexpr (std::is_same_v<N, DoStmt>)
                        nested(node.body);
                },
                statement->variant);
    }
    const HostApiSchema& schema_;
    const std::set<std::string, std::less<>>& capabilities_;
    std::vector<std::map<std::string, Info>> scopes_;
    std::map<std::string, FunctionInfo> functions_;
    std::vector<Infos> returns_;
    std::vector<LintDiagnostic> diagnostics_;
    bool seeded_ = false;
};
} // namespace
std::vector<LintDiagnostic> lintAst(std::string_view source, const HostApiSchema& schema,
                                    const std::set<std::string, std::less<>>& capabilities) {
    ParserOptions options;
    options.languageProfile = LanguageProfile::YanGameStrictV1;
    Parser parser(source, options);
    auto chunk = parser.parse();
    if (!chunk)
        return {{static_cast<std::size_t>(std::max(1, chunk.error().getLine())),
                 static_cast<std::size_t>(std::max(1, chunk.error().getColumn())), "LX1000", chunk.error().what()}};
    return Analyzer(schema, capabilities).run(*chunk);
}
} // namespace Lua::ToolSupport
