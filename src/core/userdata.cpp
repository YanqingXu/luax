/**
 * @file userdata.cpp
 * @brief Lua用户数据类型实现
 */

#include "userdata.hpp"
#include "table.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/lua_allocator.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>

namespace Lua {

namespace {

constexpr usize kUserdataAlignment = 8;

usize checkedUserdataBufferSize(usize size) {
    if (size > std::numeric_limits<usize>::max() - sizeof(Userdata)) {
        throw std::bad_alloc();
    }

    const usize allocationSize = std::max(size, kUserdataAlignment);
    if (allocationSize > std::numeric_limits<usize>::max() - (kUserdataAlignment - 1)) {
        throw std::bad_alloc();
    }
    return allocationSize;
}

std::unique_ptr<std::byte, UserdataBufferDeleter> makeUserdataBuffer(LuaAllocator* allocator, usize size) {
    const usize allocationSize = checkedUserdataBufferSize(size);
    LuaAllocator snapshot = allocator != nullptr ? *allocator : LuaAllocator{};
    LuaSnapshotStdAllocator<std::byte> storage(&snapshot);
    std::byte* data = storage.allocate(allocationSize);
    return std::unique_ptr<std::byte, UserdataBufferDeleter>(
        data, UserdataBufferDeleter{std::move(snapshot), allocationSize});
}

} // namespace

void UserdataBufferDeleter::operator()(std::byte* data) const noexcept {
    if (data == nullptr) {
        return;
    }

    LuaSnapshotStdAllocator<std::byte>(&allocator).deallocate(data, allocationSize);
}

usize Userdata::getGCAllocationSize(usize size) {
    return sizeof(Userdata) + checkedUserdataBufferSize(size);
}

// =====================================================================
// 构造函数和析构函数
// =====================================================================

Userdata::Userdata(usize size) : Userdata(nullptr, size) {}

Userdata::Userdata(LuaAllocator* allocator, usize size)
    : GCObject(GCObjectType::Userdata), size_(size), data_(makeUserdataBuffer(allocator, size)),
      metatable_(nullptr), environment_(nullptr), dataDestructor_(nullptr) {
    // 零初始化用户数据
    std::memset(data_.get(), 0, size);
}

Userdata::~Userdata() {
    if (GarbageCollector* owner = getOwnerCollector()) {
        owner->unregisterObject(this);
    }
    if (dataDestructor_ != nullptr) {
        dataDestructor_(data_.get());
    }
}

void Userdata::setMetatable(Table* mt) {
    if (GarbageCollector* gc = getOwnerCollector()) {
        gc->writeBarrier(this, mt);
    }

    metatable_ = mt;
}

void Userdata::setEnvironment(Table* environment) {
    if (GarbageCollector* gc = getOwnerCollector()) {
        gc->writeBarrier(this, environment);
    }

    environment_ = environment;
}

// =====================================================================
// GCObject接口实现
// =====================================================================

void Userdata::mark(GarbageCollector& gc) {
    // 标记元表(如果存在)
    gc.markObject(metatable_);
    gc.markObject(environment_);

    // 注意: 我们不标记用户数据内容,因为我们不知道它是否包含GC引用
    // 如果用户数据包含GC对象,用户应该通过元表的__gc方法或子类化来处理
}

usize Userdata::getSize() const {
    // 返回对象本身的大小 + 用户数据大小
    return getGCAllocationSize(size_);
}

} // namespace Lua
