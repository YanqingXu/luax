#pragma once

/**
 * @file allocation_domain.hpp
 * @brief Internal ownership identity for Luax allocation paths.
 */

#include <cstdint>
#include <string_view>

namespace Lua {

/**
 * Allocation domains identify the subsystem responsible for an allocation.
 * They do not create independent limits yet; LUX-401 layers ledgers and limits
 * over these identities, and LUX-403 publishes category metrics.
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

} // namespace Lua
