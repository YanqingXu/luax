#pragma once
#include "tools/tool_support.hpp"
#include <set>
namespace Lua::ToolSupport {
struct LintDiagnostic {
    std::size_t line = 1, column = 1;
    std::string code, message;
};
[[nodiscard]] std::vector<LintDiagnostic> lintAst(std::string_view source, const HostApiSchema& schema,
                                                  const std::set<std::string, std::less<>>& capabilities);
} // namespace Lua::ToolSupport
