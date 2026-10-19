#pragma once

/**
 * @file allocation_domain_resource.hpp
 * @brief 用于通过 PMR 保留分配域归属的内部扩展。
 */

#include "runtime/allocation_domain.hpp"

#include <cstddef>

namespace luax::core {

/**
 * 能够统计分配域的 MemoryResource 可实现此可选扩展。
 * LuaAllocator 捕获资源时只检测一次；普通宿主 PMR 资源仍接收
 * 标准 allocate/deallocate 调用。
 */
class AllocationDomainResource {
public:
    AllocationDomainResource() = default;
    AllocationDomainResource(const AllocationDomainResource&) = delete;
    AllocationDomainResource& operator=(const AllocationDomainResource&) = delete;
    virtual ~AllocationDomainResource() = default;

    [[nodiscard]] virtual void* allocateInDomain(luax::usize bytes, luax::usize alignment, AllocationDomain domain) = 0;
    virtual void deallocateInDomain(void* pointer, luax::usize bytes, luax::usize alignment,
                                    AllocationDomain domain) = 0;
};

} // 命名空间 luax::core
