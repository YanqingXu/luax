#pragma once

/**
 * @file lua_allocator.hpp
 * @brief Luax 内部 PMR 所有权与容器分配器适配
 */

#include "runtime/allocation_domain.hpp"

#include <cstddef>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <cstring>
#include <concepts>
#include <exception>
#include <iterator>
#include <limits>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace Lua {

namespace AllocatorDetail {

#ifdef _MSC_VER
/** @brief 调试构建中记录实现元数据分配的注册表。 */
struct ImplementationAllocationRegistry {
    std::mutex mutex;
    std::vector<void*> allocations;
};

inline ImplementationAllocationRegistry& implementationAllocationRegistry() {
    static auto* registry = new ImplementationAllocationRegistry();
    return *registry;
}

inline void trackImplementationAllocation(void* pointer) {
    auto& registry = implementationAllocationRegistry();
    std::scoped_lock lock(registry.mutex);
    registry.allocations.push_back(pointer);
}

inline bool releaseImplementationAllocation(void* pointer) noexcept {
    try {
        auto& registry = implementationAllocationRegistry();
        std::scoped_lock lock(registry.mutex);
        for (auto it = registry.allocations.begin(); it != registry.allocations.end(); ++it) {
            if (*it == pointer) {
                registry.allocations.erase(it);
                return true;
            }
        }
    } catch (...) {
        return false;
    }
    return false;
}
#else
inline void trackImplementationAllocation(void*) {}

inline bool releaseImplementationAllocation(void*) noexcept {
    return false;
}
#endif

} // namespace AllocatorDetail

/** @brief 封装由宿主共享拥有的 C++ memory_resource。 */
class LuaAllocator {
public:
    LuaAllocator() = default;

    explicit LuaAllocator(std::shared_ptr<std::pmr::memory_resource> resource,
                          AllocationDomain domain = AllocationDomain::Runtime) noexcept
        : resource_(std::move(resource)), domain_(domain) {}

    [[nodiscard]] LuaAllocator inDomain(AllocationDomain domain) const noexcept {
        return LuaAllocator(resource_, domain);
    }

    [[nodiscard]] AllocationDomain domain() const noexcept {
        return domain_;
    }

    [[nodiscard]] bool isConfigured() const noexcept {
        return resource_ != nullptr;
    }

    [[nodiscard]] bool usesMemoryResource() const noexcept {
        return resource_ != nullptr;
    }

    [[nodiscard]] void* allocate(std::size_t size, std::size_t alignment = alignof(std::max_align_t)) const noexcept {
        try {
            if (resource_ != nullptr) {
                return resource_->allocate(size, alignment);
            }
            return nullptr;
        } catch (...) {
            return nullptr;
        }
    }

    [[nodiscard]] void* reallocate(void* pointer, std::size_t oldSize, std::size_t newSize,
                                   std::size_t alignment = alignof(std::max_align_t)) const noexcept {
        try {
            if (resource_ != nullptr) {
                if (newSize == 0) {
                    deallocate(pointer, oldSize, alignment);
                    return nullptr;
                }
                if (pointer != nullptr && oldSize == newSize) {
                    return pointer;
                }
                void* replacement = resource_->allocate(newSize, alignment);
                if (pointer != nullptr) {
                    std::memcpy(replacement, pointer, std::min(oldSize, newSize));
                    resource_->deallocate(pointer, oldSize, alignment);
                }
                return replacement;
            }
            return nullptr;
        } catch (...) {
            return nullptr;
        }
    }

    void deallocate(void* pointer, std::size_t oldSize,
                    std::size_t alignment = alignof(std::max_align_t)) const noexcept {
        if (AllocatorDetail::releaseImplementationAllocation(pointer)) {
            ::operator delete(pointer);
            return;
        }
        if (resource_ != nullptr && pointer != nullptr) {
            try {
                resource_->deallocate(pointer, oldSize, alignment);
            } catch (...) {
                std::terminate();
            }
            return;
        }
    }

    void setMemoryResource(std::shared_ptr<std::pmr::memory_resource> resource) noexcept {
        resource_ = std::move(resource);
    }

    [[nodiscard]] const std::shared_ptr<std::pmr::memory_resource>& getMemoryResource() const noexcept {
        return resource_;
    }

private:
    std::shared_ptr<std::pmr::memory_resource> resource_;
    AllocationDomain domain_ = AllocationDomain::Runtime;
};

namespace AllocatorDetail {

inline thread_local const LuaAllocator* activeAllocator = nullptr;

} // namespace AllocatorDetail

/**
 * @brief 在当前 owner thread 上为默认内部容器建立可嵌套的分配域。
 *
 * scope 按值保存 LuaAllocator，因此由默认容器捕获的 resource/domain 不依赖调用方
 * 临时对象的生命周期。分配器本身仍是 owner-thread 状态；跨线程只允许销毁已经
 * 持有独立 snapshot 的容器。
 */
class ScopedLuaAllocator final {
public:
    explicit ScopedLuaAllocator(LuaAllocator allocator) noexcept
        : allocator_(std::move(allocator)), previous_(AllocatorDetail::activeAllocator) {
        AllocatorDetail::activeAllocator = &allocator_;
    }

    ScopedLuaAllocator(const ScopedLuaAllocator&) = delete;
    ScopedLuaAllocator& operator=(const ScopedLuaAllocator&) = delete;
    ScopedLuaAllocator(ScopedLuaAllocator&&) = delete;
    ScopedLuaAllocator& operator=(ScopedLuaAllocator&&) = delete;

    ~ScopedLuaAllocator() {
        AllocatorDetail::activeAllocator = previous_;
    }

private:
    LuaAllocator allocator_;
    const LuaAllocator* previous_ = nullptr;
};

[[nodiscard]] inline const LuaAllocator* currentLuaAllocator() noexcept {
    return AllocatorDetail::activeAllocator;
}

namespace AllocatorDetail {

struct alignas(std::max_align_t) SnapshotAllocationHeader final {
    static constexpr std::uint64_t liveCookie = 0x4c5558534e415000ULL;

    std::uint64_t cookie = liveCookie;
    void* upstream = nullptr;
    std::size_t bytes = 0;
    std::size_t alignment = 0;
    LuaAllocator allocator;
};

} // namespace AllocatorDetail

/** @brief 将 Lua 分配器适配到标准容器分配器接口。 */
template <typename T> class LuaStdAllocator {
public:
    using value_type = T;
    using propagate_on_container_move_assignment = std::true_type;
    using is_always_equal = std::false_type;

    LuaStdAllocator() noexcept = default;
    explicit LuaStdAllocator(LuaAllocator* allocator) noexcept : allocator_(allocator) {}

    template <typename U>
    LuaStdAllocator(const LuaStdAllocator<U>& other) noexcept : allocator_(other.getLuaAllocator()) {}

    [[nodiscard]] T* allocate(std::size_t count) {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        if (count == 0) {
            /** @brief 标准容器允许请求零大小分配。 */
            return std::allocator<T>{}.allocate(count);
        }
        if (isImplementationMetadata() && (allocator_ == nullptr || !allocator_->usesMemoryResource())) {
            /**
             * @brief 将 MSVC 调试模式的容器代理元数据排除在 Lua 失败约定之外。
             *
             * MSVC 调试模式会为 _Container_proxy 重绑定用户分配器。该内存块仅服务于实现，
             * 但仍需跟踪，因为析构可能通过另一种重绑定的分配器特化到达。
             */
            T* memory = static_cast<T*>(::operator new(count * sizeof(T)));
            if (allocator_ != nullptr && allocator_->isConfigured()) {
                try {
                    AllocatorDetail::trackImplementationAllocation(memory);
                } catch (...) {
                    ::operator delete(memory);
                    throw;
                }
            }
            return memory;
        }

        if (allocator_ == nullptr || !allocator_->isConfigured()) {
            return std::allocator<T>{}.allocate(count);
        }

        void* memory = allocator_->allocate(count * sizeof(T), alignof(T));
        if (memory == nullptr) {
            throw std::bad_alloc();
        }
        return static_cast<T*>(memory);
    }

    void deallocate(T* pointer, std::size_t count) noexcept {
        if (pointer == nullptr) {
            return;
        }
        const bool implementationAllocation = AllocatorDetail::releaseImplementationAllocation(pointer);
        if (implementationAllocation) {
            ::operator delete(pointer);
            return;
        }
        if (count == 0 ||
            (isImplementationMetadata() && (allocator_ == nullptr || !allocator_->usesMemoryResource()))) {
            std::allocator<T>{}.deallocate(pointer, count);
            return;
        }
        if (allocator_ == nullptr || !allocator_->isConfigured()) {
            std::allocator<T>{}.deallocate(pointer, count);
            return;
        }
        allocator_->deallocate(pointer, count * sizeof(T), alignof(T));
    }

    [[nodiscard]] LuaAllocator* getLuaAllocator() const noexcept {
        return allocator_;
    }

    template <typename U> bool operator==(const LuaStdAllocator<U>& other) const noexcept {
        return allocator_ == other.getLuaAllocator();
    }

    template <typename U> bool operator!=(const LuaStdAllocator<U>& other) const noexcept {
        return !(*this == other);
    }

private:
    static constexpr bool isImplementationMetadata() noexcept {
#ifdef _MSC_VER
        return std::is_same_v<std::remove_cv_t<T>, std::_Container_proxy>;
#else
        return false;
#endif
    }

    LuaAllocator* allocator_ = nullptr;
};

/**
 * @brief 按值保存回调与用户数据快照的标准分配器
 *
 * 供可能被复制或移出其创建对象的编译器临时值使用。每个重绑定分配器均可自行释放存储，
 * 无需依赖 LuaAllocator 对象的生命周期。
 */
template <typename T> class LuaSnapshotStdAllocator {
public:
    using value_type = T;
    using propagate_on_container_copy_assignment = std::true_type;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;
    using is_always_equal = std::false_type;

    LuaSnapshotStdAllocator() noexcept
        : allocator_(currentLuaAllocator() != nullptr ? *currentLuaAllocator() : LuaAllocator{}) {}
    explicit LuaSnapshotStdAllocator(const LuaAllocator* allocator) noexcept
        : allocator_(allocator != nullptr ? *allocator : LuaAllocator{}) {}

    template <typename U>
    LuaSnapshotStdAllocator(const LuaSnapshotStdAllocator<U>& other) noexcept : allocator_(other.getLuaAllocator()) {}

    [[nodiscard]] T* allocate(std::size_t count) {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_array_new_length();
        }
        const std::size_t payloadBytes = std::max<std::size_t>(count * sizeof(T), 1);
        const std::size_t effectiveAlignment = std::max(alignof(T), alignof(AllocatorDetail::SnapshotAllocationHeader));
        if (payloadBytes > std::numeric_limits<std::size_t>::max() -
                               sizeof(AllocatorDetail::SnapshotAllocationHeader) - (effectiveAlignment - 1)) {
            throw std::bad_array_new_length();
        }
        const std::size_t upstreamBytes =
            sizeof(AllocatorDetail::SnapshotAllocationHeader) + payloadBytes + (effectiveAlignment - 1);
        void* upstream = allocator_.isConfigured()
                             ? allocator_.allocate(upstreamBytes, effectiveAlignment)
                             : std::pmr::new_delete_resource()->allocate(upstreamBytes, effectiveAlignment);
        if (upstream == nullptr) {
            throw std::bad_alloc();
        }

        void* aligned = static_cast<std::byte*>(upstream) + sizeof(AllocatorDetail::SnapshotAllocationHeader);
        std::size_t space = upstreamBytes - sizeof(AllocatorDetail::SnapshotAllocationHeader);
        if (std::align(effectiveAlignment, payloadBytes, aligned, space) == nullptr) {
            if (allocator_.isConfigured()) {
                allocator_.deallocate(upstream, upstreamBytes, effectiveAlignment);
            } else {
                std::pmr::new_delete_resource()->deallocate(upstream, upstreamBytes, effectiveAlignment);
            }
            throw std::bad_alloc();
        }

        auto* header = reinterpret_cast<AllocatorDetail::SnapshotAllocationHeader*>(
            static_cast<std::byte*>(aligned) - sizeof(AllocatorDetail::SnapshotAllocationHeader));
        std::construct_at(header, AllocatorDetail::SnapshotAllocationHeader{
                                      AllocatorDetail::SnapshotAllocationHeader::liveCookie, upstream, upstreamBytes,
                                      effectiveAlignment, allocator_});
        return static_cast<T*>(aligned);
    }

    void deallocate(T* pointer, std::size_t) noexcept {
        if (pointer == nullptr) {
            return;
        }
        auto* header = reinterpret_cast<AllocatorDetail::SnapshotAllocationHeader*>(
            reinterpret_cast<std::byte*>(pointer) - sizeof(AllocatorDetail::SnapshotAllocationHeader));
        if (header->cookie != AllocatorDetail::SnapshotAllocationHeader::liveCookie) {
            std::terminate();
        }
        void* upstream = header->upstream;
        const std::size_t upstreamBytes = header->bytes;
        const std::size_t upstreamAlignment = header->alignment;
        LuaAllocator allocator = header->allocator;
        header->cookie = 0;
        std::destroy_at(header);
        if (allocator.isConfigured()) {
            allocator.deallocate(upstream, upstreamBytes, upstreamAlignment);
        } else {
            std::pmr::new_delete_resource()->deallocate(upstream, upstreamBytes, upstreamAlignment);
        }
    }

    [[nodiscard]] const LuaAllocator& getLuaAllocator() const noexcept {
        return allocator_;
    }

    template <typename U> bool operator==(const LuaSnapshotStdAllocator<U>& other) const noexcept {
        const LuaAllocator& rhs = other.getLuaAllocator();
        return allocator_.getMemoryResource() == rhs.getMemoryResource() && allocator_.domain() == rhs.domain();
    }

    template <typename U> bool operator!=(const LuaSnapshotStdAllocator<U>& other) const noexcept {
        return !(*this == other);
    }

private:
    LuaAllocator allocator_;
};

template <typename T> using LuaVector = std::vector<T, LuaStdAllocator<T>>;
template <typename T> using LuaOwnedVector = std::vector<T, LuaSnapshotStdAllocator<T>>;

/** @brief 销毁并释放由 Lua 分配器拥有的对象。 */
template <typename T> class LuaOwnedObjectDeleter {
public:
    LuaOwnedObjectDeleter() noexcept = default;
    explicit LuaOwnedObjectDeleter(const LuaAllocator* allocator) noexcept
        : allocator_(allocator != nullptr ? *allocator : LuaAllocator{}), destroy_(&destroyAllocation<T>) {}

    template <typename Concrete>
    [[nodiscard]] static LuaOwnedObjectDeleter forConcrete(const LuaAllocator* allocator,
                                                            std::ptrdiff_t baseOffset) noexcept {
        LuaOwnedObjectDeleter result;
        result.allocator_ = allocator != nullptr ? *allocator : LuaAllocator{};
        result.baseOffset_ = baseOffset;
        result.destroy_ = &destroyAllocation<Concrete>;
        return result;
    }

    void operator()(T* pointer) noexcept {
        if (pointer == nullptr) {
            return;
        }
        void* allocation = reinterpret_cast<std::byte*>(pointer) - baseOffset_;
        destroy_(allocation, allocator_);
    }

private:
    template <typename Concrete>
    static void destroyAllocation(void* allocation, const LuaAllocator& allocator) noexcept {
        Concrete* concrete = static_cast<Concrete*>(allocation);
        std::destroy_at(concrete);
        LuaSnapshotStdAllocator<Concrete>(&allocator).deallocate(concrete, 1);
    }

    using DestroyFunction = void (*)(void*, const LuaAllocator&) noexcept;

    LuaAllocator allocator_;
    std::ptrdiff_t baseOffset_ = 0;
    DestroyFunction destroy_ = &destroyAllocation<T>;
};

template <typename T> using LuaOwnedPtr = std::unique_ptr<T, LuaOwnedObjectDeleter<T>>;

template <typename T, typename... Args>
[[nodiscard]] LuaOwnedPtr<T> makeLuaOwned(const LuaAllocator* allocator, Args&&... args) {
    LuaSnapshotStdAllocator<T> storage(allocator);
    T* memory = storage.allocate(1);
    try {
        std::construct_at(memory, std::forward<Args>(args)...);
    } catch (...) {
        storage.deallocate(memory, 1);
        throw;
    }
    return LuaOwnedPtr<T>(memory, LuaOwnedObjectDeleter<T>(allocator));
}

/** @brief 分配 Concrete，但以可能具有非零子对象偏移的 Base 指针拥有它。 */
template <typename Base, typename Concrete, typename... Args>
    requires std::derived_from<Concrete, Base>
[[nodiscard]] LuaOwnedPtr<Base> makeLuaOwnedAs(const LuaAllocator* allocator, Args&&... args) {
    LuaSnapshotStdAllocator<Concrete> storage(allocator);
    Concrete* memory = storage.allocate(1);
    try {
        std::construct_at(memory, std::forward<Args>(args)...);
    } catch (...) {
        storage.deallocate(memory, 1);
        throw;
    }
    Base* base = memory;
    const std::ptrdiff_t baseOffset = reinterpret_cast<std::byte*>(base) - reinterpret_cast<std::byte*>(memory);
    return LuaOwnedPtr<Base>(base, LuaOwnedObjectDeleter<Base>::template forConcrete<Concrete>(allocator, baseOffset));
}

/**
 * @brief 具有固定内联缓冲区和精确分配字节数的可变字符串
 *
 * 某些标准库 basic_string 实现会向用户分配器请求 N 字节，随后却以 N-1 释放该内存块。
 * 底层 memory resource 要求提供原始块大小，因此运行时与编译器字符串使用此轻量封装，避免继承依赖
 * 具体实现的小字符串优化或容量计量行为。
 */
template <typename Allocator> class LuaBasicString {
public:
    using value_type = char;
    using allocator_type = Allocator;
    using size_type = std::size_t;
    using iterator = char*;
    using const_iterator = const char*;

    LuaBasicString() noexcept(std::is_nothrow_default_constructible_v<allocator_type>) = default;

    explicit LuaBasicString(const allocator_type& allocator) noexcept : allocator_(allocator) {}

    template <typename InputIt>
    LuaBasicString(InputIt first, InputIt last, const allocator_type& allocator = allocator_type())
        : allocator_(allocator) {
        assignRange(first, last);
    }

    LuaBasicString(const LuaBasicString& other) : allocator_(other.allocator_) {
        assignRange(other.begin(), other.end());
    }

    LuaBasicString(LuaBasicString&& other) noexcept(std::is_nothrow_move_constructible_v<allocator_type>)
        : allocator_(std::move(other.allocator_)) {
        takeStorage(other);
    }

    LuaBasicString& operator=(const LuaBasicString& other) {
        if (this != &other) {
            LuaBasicString replacement(other);
            *this = std::move(replacement);
        }
        return *this;
    }

    LuaBasicString& operator=(LuaBasicString&& other) noexcept(std::is_nothrow_move_assignable_v<allocator_type>) {
        if (this != &other) {
            releaseExternal();
            allocator_ = std::move(other.allocator_);
            resetInline();
            takeStorage(other);
        }
        return *this;
    }

    ~LuaBasicString() {
        releaseExternal();
    }

    [[nodiscard]] allocator_type get_allocator() const noexcept {
        return allocator_;
    }

    [[nodiscard]] bool empty() const noexcept {
        return size_ == 0;
    }

    [[nodiscard]] size_type size() const noexcept {
        return size_;
    }

    [[nodiscard]] size_type capacity() const noexcept {
        return capacity_;
    }

    [[nodiscard]] char* data() noexcept {
        return data_;
    }

    [[nodiscard]] const char* data() const noexcept {
        return data_;
    }

    [[nodiscard]] const char* c_str() const noexcept {
        return data_;
    }

    [[nodiscard]] iterator begin() noexcept {
        return data_;
    }

    [[nodiscard]] const_iterator begin() const noexcept {
        return data_;
    }

    [[nodiscard]] iterator end() noexcept {
        return data_ + size_;
    }

    [[nodiscard]] const_iterator end() const noexcept {
        return data_ + size_;
    }

    char& operator[](size_type index) noexcept {
        return data_[index];
    }

    const char& operator[](size_type index) const noexcept {
        return data_[index];
    }

    void clear() noexcept {
        size_ = 0;
        data_[0] = '\0';
    }

    void reserve(size_type requestedCapacity) {
        ensureCapacity(requestedCapacity);
    }

    void resize(size_type requestedSize, char fill = '\0') {
        if (requestedSize <= size_) {
            size_ = requestedSize;
            data_[size_] = '\0';
            return;
        }
        ensureCapacity(requestedSize);
        std::memset(data_ + size_, static_cast<unsigned char>(fill), requestedSize - size_);
        size_ = requestedSize;
        data_[size_] = '\0';
    }

    void push_back(char value) {
        ensureCapacity(size_ + 1);
        data_[size_++] = value;
        data_[size_] = '\0';
    }

    LuaBasicString& operator+=(char value) {
        push_back(value);
        return *this;
    }

    void append(const char* text, size_type count) {
        if (count == 0) {
            return;
        }
        if (text == nullptr || size_ > std::numeric_limits<size_type>::max() - count) {
            throw std::bad_array_new_length();
        }
        ensureCapacity(size_ + count);
        std::memcpy(data_ + size_, text, count);
        size_ += count;
        data_[size_] = '\0';
    }

    void append(size_type count, char value) {
        if (count == 0) {
            return;
        }
        if (size_ > std::numeric_limits<size_type>::max() - count) {
            throw std::bad_array_new_length();
        }
        ensureCapacity(size_ + count);
        std::memset(data_ + size_, static_cast<unsigned char>(value), count);
        size_ += count;
        data_[size_] = '\0';
    }

    template <typename InputIt> void assign(InputIt first, InputIt last) {
        LuaBasicString replacement(first, last, allocator_);
        *this = std::move(replacement);
    }

    friend bool operator==(const LuaBasicString& lhs, const LuaBasicString& rhs) noexcept {
        return lhs.size_ == rhs.size_ && (lhs.size_ == 0 || std::memcmp(lhs.data_, rhs.data_, lhs.size_) == 0);
    }

    friend bool operator!=(const LuaBasicString& lhs, const LuaBasicString& rhs) noexcept {
        return !(lhs == rhs);
    }

private:
    static constexpr size_type kInlineCapacity = 23;

    [[nodiscard]] bool usesExternalStorage() const noexcept {
        return data_ != inlineData_.data();
    }

    void ensureCapacity(size_type requestedCapacity) {
        if (requestedCapacity <= capacity_) {
            return;
        }
        size_type nextCapacity = capacity_;
        while (nextCapacity < requestedCapacity) {
            if (nextCapacity > (std::numeric_limits<size_type>::max() - 1) / 2) {
                nextCapacity = requestedCapacity;
                break;
            }
            nextCapacity *= 2;
        }
        replaceStorage(nextCapacity);
    }

    void replaceStorage(size_type requestedCapacity) {
        if (requestedCapacity >= std::numeric_limits<size_type>::max()) {
            throw std::bad_array_new_length();
        }
        char* replacement = allocator_.allocate(requestedCapacity + 1);
        if (replacement == nullptr) {
            throw std::bad_alloc();
        }
        std::memcpy(replacement, data_, size_ + 1);
        releaseExternal();
        data_ = replacement;
        capacity_ = requestedCapacity;
    }

    template <typename InputIt> void assignRange(InputIt first, InputIt last) {
        const auto distance = std::distance(first, last);
        if (distance < 0) {
            throw std::bad_array_new_length();
        }
        const size_type count = static_cast<size_type>(distance);
        if (count > kInlineCapacity) {
            replaceStorage(count);
        }
        for (; first != last; ++first) {
            data_[size_++] = static_cast<char>(*first);
        }
        data_[size_] = '\0';
    }

    void releaseExternal() noexcept {
        if (usesExternalStorage()) {
            allocator_.deallocate(data_, capacity_ + 1);
        }
    }

    void resetInline() noexcept {
        data_ = inlineData_.data();
        size_ = 0;
        capacity_ = kInlineCapacity;
        inlineData_[0] = '\0';
    }

    void takeStorage(LuaBasicString& other) noexcept {
        if (other.usesExternalStorage()) {
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.resetInline();
            return;
        }
        size_ = other.size_;
        std::memcpy(inlineData_.data(), other.inlineData_.data(), size_ + 1);
        data_ = inlineData_.data();
        capacity_ = kInlineCapacity;
        other.resetInline();
    }

    allocator_type allocator_{};
    std::array<char, kInlineCapacity + 1> inlineData_{};
    char* data_ = inlineData_.data();
    size_type size_ = 0;
    size_type capacity_ = kInlineCapacity;
};

using LuaString = LuaBasicString<LuaStdAllocator<char>>;
using LuaOwnedString = LuaBasicString<LuaSnapshotStdAllocator<char>>;

/**
 * @brief 为可平凡复制的运行时记录提供连续存储
 *
 * 与 std::vector 的分配器协议不同，扩容使用明确的 allocate-copy-deallocate 形式。因此扩容失败时
 * 旧内存块、容量、大小和元素均保持不变，符合 Lua 5.1 分配器约定。
 */
template <typename T> class LuaReallocVector {
    static_assert(std::is_trivially_copyable_v<T>,
                  "LuaReallocVector requires trivially copyable elements so realloc may relocate them");
    static_assert(std::is_trivially_destructible_v<T>, "LuaReallocVector requires trivially destructible elements");

public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    LuaReallocVector() noexcept = default;
    explicit LuaReallocVector(LuaAllocator* allocator) noexcept : allocator_(allocator) {}

    LuaReallocVector(const LuaReallocVector&) = delete;
    LuaReallocVector& operator=(const LuaReallocVector&) = delete;

    LuaReallocVector(LuaReallocVector&& other) noexcept
        : data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0)),
          capacity_(std::exchange(other.capacity_, 0)), allocator_(std::exchange(other.allocator_, nullptr)) {}

    LuaReallocVector& operator=(LuaReallocVector&& other) noexcept {
        if (this != &other) {
            release();
            data_ = std::exchange(other.data_, nullptr);
            size_ = std::exchange(other.size_, 0);
            capacity_ = std::exchange(other.capacity_, 0);
            allocator_ = std::exchange(other.allocator_, nullptr);
        }
        return *this;
    }

    ~LuaReallocVector() {
        release();
    }

    [[nodiscard]] bool empty() const noexcept {
        return size_ == 0;
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return size_;
    }

    [[nodiscard]] std::size_t capacity() const noexcept {
        return capacity_;
    }

    [[nodiscard]] T* data() noexcept {
        return data_;
    }

    [[nodiscard]] const T* data() const noexcept {
        return data_;
    }

    [[nodiscard]] iterator begin() noexcept {
        return data_;
    }

    [[nodiscard]] const_iterator begin() const noexcept {
        return data_;
    }

    [[nodiscard]] iterator end() noexcept {
        return data_ == nullptr ? nullptr : data_ + size_;
    }

    [[nodiscard]] const_iterator end() const noexcept {
        return data_ == nullptr ? nullptr : data_ + size_;
    }

    T& operator[](std::size_t index) noexcept {
        return data_[index];
    }

    const T& operator[](std::size_t index) const noexcept {
        return data_[index];
    }

    void reserve(std::size_t requestedCapacity) {
        if (requestedCapacity <= capacity_) {
            return;
        }
        if (requestedCapacity > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
            throw std::bad_array_new_length();
        }

        const std::size_t oldBytes = capacity_ * sizeof(T);
        const std::size_t newBytes = requestedCapacity * sizeof(T);
        void* replacement = nullptr;
        if (allocator_ != nullptr && allocator_->isConfigured()) {
            replacement = allocator_->reallocate(data_, oldBytes, newBytes, alignof(T));
        } else {
            replacement = std::realloc(data_, newBytes);
        }
        if (replacement == nullptr) {
            throw std::bad_alloc();
        }

        data_ = static_cast<T*>(replacement);
        capacity_ = requestedCapacity;
    }

    void resize(std::size_t requestedSize) {
        resize(requestedSize, T{});
    }

    void resize(std::size_t requestedSize, const T& fillValue) {
        if (requestedSize <= size_) {
            size_ = requestedSize;
            return;
        }

        T stableFill = fillValue;
        ensureCapacity(requestedSize);
        for (; size_ < requestedSize; ++size_) {
            std::construct_at(data_ + size_, stableFill);
        }
    }

    void push_back(const T& value) {
        T stableValue = value;
        ensureCapacity(size_ + 1);
        std::construct_at(data_ + size_, stableValue);
        ++size_;
    }

    template <typename... Args> T& emplace_back(Args&&... args) {
        T value(std::forward<Args>(args)...);
        push_back(value);
        return data_[size_ - 1];
    }

    void pop_back() noexcept {
        if (size_ != 0) {
            --size_;
        }
    }

    void clear() noexcept {
        size_ = 0;
    }

private:
    void ensureCapacity(std::size_t requestedSize) {
        if (requestedSize <= capacity_) {
            return;
        }
        std::size_t nextCapacity = capacity_ == 0 ? 1 : capacity_;
        while (nextCapacity < requestedSize) {
            if (nextCapacity > std::numeric_limits<std::size_t>::max() / 2) {
                nextCapacity = requestedSize;
                break;
            }
            nextCapacity *= 2;
        }
        reserve(nextCapacity);
    }

    void release() noexcept {
        if (data_ == nullptr) {
            return;
        }
        const std::size_t bytes = capacity_ * sizeof(T);
        if (allocator_ != nullptr && allocator_->isConfigured()) {
            allocator_->deallocate(data_, bytes, alignof(T));
        } else {
            std::free(data_);
        }
        data_ = nullptr;
        size_ = 0;
        capacity_ = 0;
    }

    T* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
    LuaAllocator* allocator_ = nullptr;
};

} // namespace Lua
