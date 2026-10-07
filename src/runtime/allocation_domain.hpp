#pragma once

/**
 * @file allocation_domain.hpp
 * @brief Luax 分配路径的内部所有权标识。
 */

#include <cstdint>
#include <string_view>

namespace Lua {

/**
 * 分配域标识负责此次分配的子系统。
 * 目前不会建立独立上限；LUX-401 在这些标识之上
 * 叠加账本和上限，LUX-403 则发布分类指标。
 */
enum class AllocationDomain : std::uint8_t {
    Runtime,
    Compiler,
    Debugger,
    Host,
};

[[nodiscard]] constexpr std::string_view allocationDomainName(AllocationDomain domain) noexcept {
    switch (domain) {
    case AllocationDomain::Runtime:
        return "runtime";
    case AllocationDomain::Compiler:
        return "compiler";
    case AllocationDomain::Debugger:
        return "debugger";
    case AllocationDomain::Host:
        return "host";
    }
    return "unknown";
}

} // 命名空间 Lua
