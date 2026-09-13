#include "core/gc_string.hpp"
#include "core/string_pool.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include <iostream>
#include <memory>
#include <memory_resource>
#include <string>

namespace {

bool checkPublication(Lua::StringPool& pool, Lua::GarbageCollector& gc, Lua::LuaAllocator& tableAllocator,
                      const char* scenario) {
    const std::string text = "republished-string-during-incremental-sweep";
    (void)pool.intern(text);
    for (int i = 0; i < 40; ++i) {
        (void)pool.intern("unreferenced-filler-" + std::to_string(i));
    }
    // Table's array storage requires a configured allocator even for a legacy GC.
    auto* owner = gc.createRoot<Lua::Table>(&tableAllocator);
    (void)gc.setStepMultiplier(100);
    (void)gc.step(nullptr, 0);
    (void)gc.step(nullptr, 0);
    (void)gc.step(nullptr, 0);
    (void)gc.step(nullptr, 0);
    if (!owner->isWhite() || pool.find(text) == nullptr) {
        std::cerr << scenario << ": expected a swept owner and an interned string awaiting sweep\n";
        return false;
    }
    owner->set(Lua::Value(Lua::LuaInteger{1}), Lua::Value(pool.intern(text)));
    bool finished = false;
    for (int i = 0; i < 100 && !finished; ++i) {
        finished = gc.step(nullptr, 0);
    }
    auto* retained = pool.find(text);
    if (!finished || retained == nullptr || retained->view() != text ||
        owner->get(Lua::Value(Lua::LuaInteger{1})).asString() != retained) {
        std::cerr << scenario << ": republished string was not preserved through the active cycle\n";
        return false;
    }
    gc.removeRoot(owner);
    return true;
}

} // namespace

int main() {
    auto resource =
        std::shared_ptr<std::pmr::memory_resource>(std::pmr::new_delete_resource(), [](std::pmr::memory_resource*) {});
    Lua::LuaAllocator allocator(resource);
    bool configuredPassed = false;
    {
        Lua::StringPool pool(&allocator);
        Lua::GarbageCollector gc(&allocator);
        pool.setGarbageCollector(&gc);
        configuredPassed = checkPublication(pool, gc, allocator, "configured pool");
    }

    // Construct the pool first so the legacy collector also dies before its pool.
    auto& legacyPool = Lua::StringPool::getInstance();
    auto& legacyGc = Lua::GarbageCollector::getInstance();
    if (legacyPool.getGarbageCollector() != nullptr) {
        std::cerr << "Expected an unconfigured legacy pool\n";
        return 1;
    }
    const bool legacyPassed = checkPublication(legacyPool, legacyGc, allocator, "legacy pool");
    legacyGc.clearAll();
    if (!configuredPassed || !legacyPassed) {
        return 1;
    }
    std::cout << "Incremental string publication contract passed for configured and legacy pools\n";
    return 0;
}
