#include <luax/Runtime.hpp>

#include "lauxlib.h"
#include "lua.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <string>

namespace {

struct LegacyLedger {
    std::size_t liveBytes = 0;
    std::size_t peakBytes = 0;
    std::uint64_t allocations = 0;
    std::uint64_t deallocations = 0;
    bool sizeMismatch = false;
};

void* legacyAllocator(void* userData, void* pointer, std::size_t oldSize, std::size_t newSize) {
    auto& ledger = *static_cast<LegacyLedger*>(userData);
    if (newSize == 0) {
        if (pointer != nullptr) {
            if (oldSize > ledger.liveBytes) {
                ledger.sizeMismatch = true;
            } else {
                ledger.liveBytes -= oldSize;
            }
            std::free(pointer);
            ++ledger.deallocations;
        }
        return nullptr;
    }

    void* replacement = std::realloc(pointer, newSize);
    if (replacement == nullptr) {
        return nullptr;
    }
    if (pointer != nullptr) {
        if (oldSize > ledger.liveBytes) {
            ledger.sizeMismatch = true;
        } else {
            ledger.liveBytes -= oldSize;
        }
    }
    ledger.liveBytes += newSize;
    ledger.peakBytes = std::max(ledger.peakBytes, ledger.liveBytes);
    ++ledger.allocations;
    return replacement;
}

class ProductResource final : public luax::MemoryResource {
public:
    [[nodiscard]] std::size_t liveBytes() const noexcept {
        return liveBytes_;
    }

    [[nodiscard]] std::size_t peakBytes() const noexcept {
        return peakBytes_;
    }

    [[nodiscard]] std::uint64_t allocations() const noexcept {
        return allocations_;
    }

private:
    [[nodiscard]] void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        void* result = std::pmr::new_delete_resource()->allocate(bytes, alignment);
        liveBytes_ += bytes;
        peakBytes_ = std::max(peakBytes_, liveBytes_);
        ++allocations_;
        return result;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        if (bytes > liveBytes_) {
            std::terminate();
        }
        std::pmr::new_delete_resource()->deallocate(pointer, bytes, alignment);
        liveBytes_ -= bytes;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == std::addressof(other);
    }

    std::size_t liveBytes_ = 0;
    std::size_t peakBytes_ = 0;
    std::uint64_t allocations_ = 0;
};

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax memory-resource differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

} // namespace

int main() {
    constexpr char source[] = "local total = 0 for i = 1, 100 do total = total + i end return total";

    LegacyLedger legacyLedger;
    lua_State* legacy = lua_newstate(legacyAllocator, &legacyLedger);
    require(legacy != nullptr, "legacy callback allocator creates a state");
    require(luaL_loadbuffer(legacy, source, sizeof(source) - 1, "=(memory-differential)") == LUA_OK,
            "legacy callback allocator compiles the corpus");
    require(lua_pcall(legacy, 0, 1, 0) == LUA_OK, "legacy callback allocator executes the corpus");
    const double legacyResult = lua_tonumber(legacy, -1);
    require(legacyLedger.allocations > 0 && legacyLedger.peakBytes > 0,
            "legacy callback allocator observes runtime allocation");
    lua_close(legacy);
    require(!legacyLedger.sizeMismatch && legacyLedger.liveBytes == 0 && legacyLedger.deallocations > 0,
            "legacy callback allocator closes with an exact zero ledger");

    auto productResource = std::make_shared<ProductResource>();
    luax::RuntimeConfig config;
    config.memoryResource = productResource;
    auto created = luax::Runtime::create(std::move(config));
    require(created.has_value(), "product memory resource runtime creation");
    std::unique_ptr<luax::Runtime> runtime = std::move(*created);
    auto isolate = runtime->createIsolate();
    require(isolate.has_value(), "product memory resource isolate creation");
    auto module = isolate->compile(source, "=(memory-differential)");
    require(module.has_value(), "product memory resource compiles the corpus");
    auto result = isolate->call(*module);
    require(result && result->values.size() == 1, "product memory resource executes the corpus");
    const auto* integerResult = result->values[0].integerIf();
    require(integerResult != nullptr && static_cast<double>(*integerResult) == legacyResult && legacyResult == 5050.0,
            "legacy callback and C++ memory-resource paths preserve the same result");
    auto snapshot = isolate->memorySnapshot();
    require(snapshot && snapshot->liveBytes == productResource->liveBytes() &&
                snapshot->peakBytes == productResource->peakBytes() &&
                snapshot->successfulAllocations == productResource->allocations(),
            "product ledger exactly reflects its C++ upstream resource");
    require(isolate->close().has_value() && productResource->liveBytes() == 0,
            "product C++ resource closes with an exact zero ledger");
    require(runtime->shutdown().has_value(), "product memory resource runtime shutdown");

    std::cout << "Luax memory-resource differential passed\n";
    return 0;
}
