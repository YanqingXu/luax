#pragma once
#include "tools/tool_support.hpp"
#include <set>
namespace luax::core::ToolSupport {
struct LintDiagnostic {
    luax::usize line = 1, column = 1;
    luax::Str code, message;
};
[[nodiscard]] luax::Vec<LintDiagnostic> lintAst(luax::StrView source, const HostApiSchema& schema,
                                                  const luax::Set<luax::Str, std::less<>>& capabilities);
} // 命名空间 luax::core::ToolSupport
