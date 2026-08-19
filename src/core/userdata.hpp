#pragma once

/**
 * @file userdata.hpp
 * @brief Lua用户数据类型实现
 *
 * 设计说明:
 * Userdata类实现了Lua 5.1中的用户数据类型,允许将任意C++数据包装成Lua对象。
 * Lua支持两种用户数据:
 * 1. 轻量级用户数据(Light Userdata): 简单的void*指针,不受GC管理
 * 2. 完整用户数据(Full Userdata): GC管理的内存块,支持元表和终结器
 *
 * 核心特性:
 * - 内存管理: 完整用户数据由GC自动管理
 * - 元表支持: 完整用户数据可以设置元表实现自定义行为
 * - 类型安全: 提供类型化访问接口
 * - 对齐保证: 用户数据内存按8字节对齐
 */

#include "common/types.hpp"
#include "gc_object.hpp"
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>

namespace Lua {

// 前向声明
class Table;
class GarbageCollector;
class LuaAllocator;

/** @brief 使用 Lua 分配器释放用户数据缓冲区的删除器。 */
struct UserdataBufferDeleter {
    LuaAllocator allocator;
    usize allocationSize = 0;

    void operator()(std::byte* data) const noexcept;
};

/**
 * @brief Userdata类 - Lua用户数据对象
 *
 * 详细说明:
 * Userdata允许将C++数据结构包装成Lua对象,是Lua与C++交互的核心机制。
 *
 * 内存布局(完整用户数据):
 * [Userdata对象头部][用户数据块]
 *
 * 用户数据块紧跟在Userdata对象之后,保证8字节对齐。
 */
class Userdata : public GCObject {
public:
    using DataMarker = void (*)(void* data, GarbageCollector& gc) noexcept;
    /**
     * @brief 验证并返回垃圾回收可见对象及其载荷大小
     * @param size 请求的载荷大小
     * @return 对象与载荷合计大小
     * @throws std::bad_alloc 请求的载荷无法安全表示时抛出
     */
    [[nodiscard]] static usize getGCAllocationSize(usize size);

    // =====================================================================
    // 析构函数
    // =====================================================================

    /**
     * @brief 析构函数 - 释放用户数据内存
     */
    ~Userdata();

    // =====================================================================
    // 数据访问
    // =====================================================================

    /**
     * @brief 获取用户数据指针
     * @return void* 指向用户数据的指针
     */
    void* getData() const noexcept {
        return data_.get();
    }

    /**
     * @brief 获取类型化的用户数据指针
     * @tparam T 数据类型
     * @return T* 类型化指针,如果大小不匹配返回nullptr
     */
    template <typename T> T* getTypedData() const noexcept {
        if (sizeof(T) > size_) {
            return nullptr;
        }
        return static_cast<T*>(getData());
    }

    /**
     * @brief 在用户数据缓冲区内构造一个C++对象
     *
     * Userdata拥有的是原始字节缓冲区。对非平凡类型必须用placement
     * construction，并在Userdata析构时显式调用析构函数。
     */
    template <typename T, typename... Args> T* constructData(Args&&... args) {
        if (sizeof(T) > size_) {
            throw std::invalid_argument("Userdata buffer is too small for requested type");
        }
        if (dataDestructor_ != nullptr) {
            throw std::logic_error("Userdata already contains constructed data");
        }

        T* object = std::construct_at(reinterpret_cast<T*>(getData()), std::forward<Args>(args)...);
        dataDestructor_ = [](std::byte* data) noexcept { std::destroy_at(reinterpret_cast<T*>(data)); };
        return object;
    }

    /** Construct a capability-owned payload with stable type identity and GC tracing. */
    template <typename T, typename... Args>
    T* constructTaggedData(TypeTag type, u64 capability, DataMarker marker, Args&&... args) {
        T* object = constructData<T>(std::forward<Args>(args)...);
        typeTag_ = type;
        capability_ = capability;
        dataMarker_ = marker;
        return object;
    }

    /** Tag a raw-byte payload such as the built-in buffer representation. */
    void tagRawData(TypeTag type, u64 capability = 0, DataMarker marker = nullptr) noexcept {
        typeTag_ = type;
        capability_ = capability;
        dataMarker_ = marker;
    }

    [[nodiscard]] TypeTag getTypeTag() const noexcept {
        return typeTag_;
    }

    [[nodiscard]] u64 getCapability() const noexcept {
        return capability_;
    }

    /**
     * @brief 获取用户数据大小
     * @return usize 用户数据大小(字节)
     */
    usize getDataSize() const noexcept {
        return size_;
    }

    // =====================================================================
    // 元表操作
    // =====================================================================

    /**
     * @brief 获取元表
     * @return Table* 元表指针,如果没有元表返回nullptr
     */
    Table* getMetatable() const noexcept {
        return metatable_;
    }

    /**
     * @brief 设置元表
     * @param mt 元表指针
     */
    void setMetatable(Table* mt);

    Table* getEnvironment() const noexcept {
        return environment_;
    }

    void setEnvironment(Table* environment);

    /**
     * @brief 检查是否有元表
     * @return bool 如果有元表返回true
     */
    bool hasMetatable() const noexcept {
        return metatable_ != nullptr;
    }

    // =====================================================================
    // GCObject接口实现
    // =====================================================================

    /**
     * @brief 标记用户数据引用的对象
     *
     * 标记元表（如果存在）
     */
    void mark(GarbageCollector& gc) override;

    /**
     * @brief 获取用户数据占用的内存大小
     *
     * @return 对象大小 + 用户数据大小
     */
    usize getSize() const override;

public:
    // =====================================================================
    // 构造函数
    // =====================================================================

    /**
     * @brief 垃圾回收器使用的完整用户数据构造函数
     * @param size 用户数据大小
     */
    explicit Userdata(usize size);
    Userdata(LuaAllocator* allocator, usize size);

private:
    // 禁止拷贝和移动
    Userdata(const Userdata&) = delete;
    Userdata& operator=(const Userdata&) = delete;
    Userdata(Userdata&&) = delete;
    Userdata& operator=(Userdata&&) = delete;

    // =====================================================================
    // 成员变量
    // =====================================================================

    using BufferPtr = std::unique_ptr<std::byte, UserdataBufferDeleter>;
    using DataDestructor = void (*)(std::byte*) noexcept;

    /** @brief 用户数据大小（字节）。 */
    usize size_;
    /** @brief 用户数据指针。 */
    BufferPtr data_;
    /** @brief 元表指针。 */
    Table* metatable_;
    /** @brief Lua 5.1 用户数据环境。 */
    Table* environment_;
    DataDestructor dataDestructor_;
    DataMarker dataMarker_ = nullptr;
    TypeTag typeTag_{};
    u64 capability_ = 0;
};

} // namespace Lua
