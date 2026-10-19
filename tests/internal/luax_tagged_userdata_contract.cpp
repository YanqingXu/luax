#include "core/table.hpp"
#include "core/userdata.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/runtime_services.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax tagged-userdata contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition)
        fail(message);
}

struct Payload {
    luax::core::Table* child;
    int* destructions;

    ~Payload() {
        ++*destructions;
    }
};

void markPayload(void* data, luax::core::GarbageCollector& gc) noexcept {
    gc.markObject(static_cast<Payload*>(data)->child);
}

} // 命名空间

int main() {
    luax::core::EngineContext context;
    luax::core::GarbageCollector& gc = context.gc();
    const luax::usize baseline = gc.getObjectCount();
    int destructions = 0;

    luax::core::Table* child = gc.createRoot<luax::core::Table>();
    luax::core::Userdata* owner = gc.createRoot<luax::core::Userdata>(sizeof(Payload));
    constexpr luax::core::TypeTag tag{0x59474f42U, 7U};
    constexpr luax::u64 capability = 0x1020304050607080ULL;
    owner->constructTaggedData<Payload>(tag, capability, markPayload, child, &destructions);
    require(owner->getTypeTag() == tag && owner->getCapability() == capability,
            "stable type tag and capability ownership");

    gc.removeRoot(child);
    [[maybe_unused]] const luax::usize firstCollection = gc.collect(context.strings());
    require(gc.getObjectCount() == baseline + 2 && destructions == 0,
            "userdata mark callback retains its capability-owned GC child");

    gc.removeRoot(owner);
    [[maybe_unused]] const luax::usize secondCollection = gc.collect(context.strings());
    require(gc.getObjectCount() == baseline && destructions == 1,
            "userdata destructor runs exactly once after owner collection");

    std::cout << "Luax tagged-userdata mark/destructor contract passed\n";
    return 0;
}
