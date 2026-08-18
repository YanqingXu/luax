/**
 * @file lib_catalog.cpp
 * @brief Lua 标准库目录的静态定义与查询实现
 */

#include "lib/lib_catalog.hpp"

#include "lib/baselib.hpp"
#include "lib/bitlib.hpp"
#include "lib/coroutinelib.hpp"
#include "lib/debuglib.hpp"
#include "lib/iolib.hpp"
#include "lib/intlib.hpp"
#include "lib/mathlib.hpp"
#include "lib/oslib.hpp"
#include "lib/packagelib.hpp"
#include "lib/stringlib.hpp"
#include "lib/tablelib.hpp"

#include <array>
#include <functional>
#include <ranges>

namespace Lua {

namespace {

constexpr std::array<LibCatalogEntry, 11> kStandardLibraryCatalog = {
    {
        {"base", "Base Library", openBaseLib},
        {"math", "Math Library", openMathLib},
        {"integer", "Integer Library", openIntegerLib},
        {"bit32", "32-bit Operations Library", openBit32Lib},
        {"io", "IO Library", openIOLib},
        {"string", "String Library", openStringLib},
        {"table", "Table Library", openTableLib},
        {"os", "OS Library", openOSLib},
        {"coroutine", "Coroutine Library", openCoroutineLib},
        {"debug", "Debug Library", openDebugLib},
        {"package", "Package Library", openPackageLib},
    },
};

} // namespace

std::span<const LibCatalogEntry> getStandardLibraryCatalog() {
    return std::span<const LibCatalogEntry>(kStandardLibraryCatalog.data(), kStandardLibraryCatalog.size());
}

Opt<std::reference_wrapper<const LibCatalogEntry>> findStandardLibrary(StrView id) {
    const auto catalog = getStandardLibraryCatalog();
    const auto iter = std::ranges::find_if(catalog, [id](const LibCatalogEntry& entry) { return entry.id == id; });

    if (iter == catalog.end()) {
        return std::nullopt;
    }
    return std::cref(*iter);
}

} // namespace Lua
