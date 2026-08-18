#include "common/types.hpp"

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <new>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax domain-owned allocator contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

class TrackingResource final : public std::pmr::memory_resource {
public:
    void failNextAllocation() noexcept {
        failNext_ = true;
    }

    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return liveBytes_;
    }

    [[nodiscard]] std::size_t allocations() const noexcept {
        return allocations_;
    }

    [[nodiscard]] std::size_t deallocations() const noexcept {
        return deallocations_;
    }

private:
    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        if (failNext_) {
            failNext_ = false;
            throw std::bad_alloc();
        }
        void* pointer = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        ++allocations_;
        return pointer;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        if (bytes > liveBytes_) {
            fail("upstream live-byte accounting underflow");
        }
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
        ++deallocations_;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    bool failNext_ = false;
    std::size_t liveBytes_ = 0;
    std::size_t allocations_ = 0;
    std::size_t deallocations_ = 0;
};

struct LeadingInterface {
    virtual ~LeadingInterface() = default;
    virtual void leading() = 0;
    std::size_t padding = 0;
};

struct OwnedInterface {
    virtual ~OwnedInterface() = default;
    [[nodiscard]] virtual int value() const noexcept = 0;
};

struct MultiOwned final : LeadingInterface, OwnedInterface {
    explicit MultiOwned(int* destructions) noexcept : destructions_(destructions) {}

    ~MultiOwned() override {
        ++*destructions_;
    }

    void leading() override {}

    [[nodiscard]] int value() const noexcept override {
        return 41;
    }

    int* destructions_ = nullptr;
};

} // namespace

int main() {
    require(Lua::currentLuaAllocator() == nullptr, "allocator scope starts empty");

    auto upstream = std::make_shared<TrackingResource>();
    Lua::LuaAllocator runtimeAllocator(upstream, Lua::AllocationDomain::Runtime);
    Lua::LuaAllocator compilerAllocator = runtimeAllocator.inDomain(Lua::AllocationDomain::Compiler);

    {
        Lua::Str delayedText;
        Lua::Vec<int> delayedValues;
        Lua::HashMap<int, int> delayedMap;
        Lua::HashSet<int> delayedSet;
        std::shared_ptr<int> delayedShared;

        {
            Lua::ScopedLuaAllocator runtimeScope(runtimeAllocator);
            require(Lua::currentLuaAllocator() != nullptr &&
                        Lua::currentLuaAllocator()->domain() == Lua::AllocationDomain::Runtime,
                    "runtime scope publishes its domain on the owner thread");

            delayedText = Lua::Str(256, 'r');
            Lua::HashMap<int, int> runtimeMap;
            runtimeMap.emplace(1, 2);
            delayedMap = std::move(runtimeMap);
            Lua::HashSet<int> runtimeSet;
            runtimeSet.emplace(3);
            delayedSet = std::move(runtimeSet);
            delayedShared = Lua::makePtr<int>(17);
            require(delayedText.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Runtime &&
                        delayedMap.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Runtime &&
                        delayedSet.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Runtime,
                    "default owned aliases snapshot the active runtime domain");

            int concreteDestructions = 0;
            {
                Lua::LuaOwnedPtr<OwnedInterface> polymorphic =
                    Lua::makeLuaOwnedAs<OwnedInterface, MultiOwned>(&runtimeAllocator, &concreteDestructions);
                require(polymorphic->value() == 41,
                        "allocator-owned concrete objects preserve their base interface view");
            }
            require(concreteDestructions == 1,
                    "type-erased owned deleter destroys the concrete allocation exactly once");

            {
                Lua::ScopedLuaAllocator compilerScope(compilerAllocator);
                Lua::Vec<int> values(32, 7);
                require(values.get_allocator().getLuaAllocator().domain() == Lua::AllocationDomain::Compiler,
                        "nested compiler scope overrides the runtime domain");
                delayedValues = std::move(values);
            }
            require(Lua::currentLuaAllocator() != nullptr &&
                        Lua::currentLuaAllocator()->domain() == Lua::AllocationDomain::Runtime,
                    "nested scope restores its parent domain");

            Lua::Vec<int> stable(8, 11);
            const std::size_t oldSize = stable.size();
            const std::size_t oldCapacity = stable.capacity();
            const std::size_t oldLiveBytes = upstream->liveBytes();
            upstream->failNextAllocation();
            bool rejected = false;
            try {
                stable.reserve(oldCapacity + 128);
            } catch (const std::bad_alloc&) {
                rejected = true;
            }
            require(rejected && stable.size() == oldSize && stable.capacity() == oldCapacity &&
                        stable.front() == 11 && stable.back() == 11 && upstream->liveBytes() == oldLiveBytes,
                    "failed owned-vector growth preserves the old block and logical state");

            Lua::LuaSnapshotStdAllocator<int> exactAllocator;
            int* exact = exactAllocator.allocate(8);
            exactAllocator.deallocate(exact, 7);
            require(upstream->liveBytes() == oldLiveBytes,
                    "snapshot allocation header returns the exact upstream block despite a differing size hint");
        }

        require(Lua::currentLuaAllocator() == nullptr, "outer scope restores the empty thread context");
        require(upstream->liveBytes() > 0 && delayedValues.size() == 32 && delayedValues.front() == 7 &&
                    delayedText.size() == 256 && *delayedShared == 17,
                "owned values remain valid and charged after their creation scopes end");
    }

    require(upstream->liveBytes() == 0 && upstream->allocations() == upstream->deallocations(),
            "delayed destruction returns every domain-owned byte to the original resource");

    std::cout << "Luax domain-owned allocator contract passed\n";
    return 0;
}
