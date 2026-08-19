#pragma once

/**
 * @file allocation_domain_resource.hpp
 * @brief Internal extension used to preserve allocation-domain attribution through PMR.
 */

#include "runtime/allocation_domain.hpp"

#include <cstddef>

namespace Lua {

/**
 * Optional extension implemented by a MemoryResource that can account allocation domains.
 * LuaAllocator detects it once when capturing the resource; ordinary host PMR resources keep
 * receiving the standard allocate/deallocate calls.
 */
class AllocationDomainResource {
public:
    AllocationDomainResource() = default;
    AllocationDomainResource(const AllocationDomainResource&) = delete;
    AllocationDomainResource& operator=(const AllocationDomainResource&) = delete;
    virtual ~AllocationDomainResource() = default;

    [[nodiscard]] virtual void* allocateInDomain(std::size_t bytes, std::size_t alignment, AllocationDomain domain) = 0;
    virtual void deallocateInDomain(void* pointer, std::size_t bytes, std::size_t alignment,
                                    AllocationDomain domain) = 0;
};

} // namespace Lua
