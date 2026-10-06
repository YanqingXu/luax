#pragma once

#include <luax/Types.hpp>
#include <luax/Error.hpp>
#include <luax/Memory.hpp>
#include <luax/MoveOnlyFunction.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <memory_resource>
#include <limits>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace luax {

class Isolate;
namespace detail {
class DebuggerState;
class DebuggerAccess;
}

/** Snapshot payload allocator. MSVC iterator proxies follow the SDK's symmetric metadata allocation exception. */
template <typename T>
class DebugAllocator {
public:
    using value_type = T;
    using is_always_equal = std::false_type;
    DebugAllocator() = delete;
    DebugAllocator(MemoryResource* resource) noexcept : resource_(resource) {}
    template <typename U>
    DebugAllocator(const DebugAllocator<U>& other) noexcept : resource_(other.resource()) {}
    [[nodiscard]] T* allocate(usize count) {
        if (count > std::numeric_limits<usize>::max() / sizeof(T)) throw std::bad_array_new_length();
        if constexpr (implementationMetadata())
            return static_cast<T*>(std::pmr::new_delete_resource()->allocate(count * sizeof(T), alignof(T)));
        else return static_cast<T*>(resource_->allocate(count * sizeof(T), alignof(T)));
    }
    void deallocate(T* pointer, usize count) noexcept {
        if constexpr (implementationMetadata())
            std::pmr::new_delete_resource()->deallocate(pointer, count * sizeof(T), alignof(T));
        else resource_->deallocate(pointer, count * sizeof(T), alignof(T));
    }
    [[nodiscard]] MemoryResource* resource() const noexcept { return resource_; }
    template <typename U>
    bool operator==(const DebugAllocator<U>& other) const noexcept { return resource_ == other.resource(); }
private:
    static constexpr bool implementationMetadata() noexcept {
#ifdef _MSC_VER
        return std::is_same_v<std::remove_cv_t<T>, std::_Container_proxy>;
#else
        return false;
#endif
    }
    MemoryResource* resource_;
};
using DebugString = std::basic_string<char, std::char_traits<char>, DebugAllocator<char>>;
template <typename T>
using DebugVector = std::vector<T, DebugAllocator<T>>;

enum class DebugStopReason : u8 { entry, breakpoint, step, pause };
enum class DebugResumeAction : u8 {
    continue_execution, step_in, step_over, step_out, cancel_execution,
};
enum class DebugValueKind : u8 {
    nil, boolean, integer, number, string, table, function, userdata, thread, tagged_scalar,
};

struct DebuggerConfig {
    bool stopOnEntry = false;
    usize maxBreakpoints = 1024;
    usize maxFrames = 64;
    usize maxVariables = 4096;
    usize maxTableEntries = 4096;
    usize maxSnapshotBytes = 1024 * 1024;
    usize maxStringBytes = 4096;
    usize maxSourceBytes = 4096;
    usize maxTableDepth = 4;
};

/** An owned value description. reference is a snapshot table ID, never a VM pointer. */
struct DebugValue {
    explicit DebugValue(Ptr<MemoryResource> owner)
        : memoryOwner(std::move(owner)), display(memoryOwner.get()), stringValue(memoryOwner.get()) {}
    DebugValue(const DebugValue& other) : DebugValue(other.memoryOwner) { *this = other; }
    DebugValue(DebugValue&& other) noexcept
        : memoryOwner(other.memoryOwner), kind(other.kind), display(std::move(other.display)),
          stringValue(std::move(other.stringValue)), integerValue(other.integerValue),
          numberValue(other.numberValue), booleanValue(other.booleanValue), reference(other.reference),
          truncated(other.truncated) {}
    DebugValue& operator=(const DebugValue& other) {
        // Keep the allocator and its owner together even when assigning a value from another snapshot.
        display = other.display;
        stringValue = other.stringValue;
        kind = other.kind;
        integerValue = other.integerValue;
        numberValue = other.numberValue;
        booleanValue = other.booleanValue;
        reference = other.reference;
        truncated = other.truncated;
        return *this;
    }
    DebugValue& operator=(DebugValue&& other) {
        if (memoryOwner.get() != other.memoryOwner.get()) return *this = other;
        display = std::move(other.display);
        stringValue = std::move(other.stringValue);
        kind = other.kind;
        integerValue = other.integerValue;
        numberValue = other.numberValue;
        booleanValue = other.booleanValue;
        reference = other.reference;
        truncated = other.truncated;
        return *this;
    }
    Ptr<MemoryResource> memoryOwner;
    DebugValueKind kind = DebugValueKind::nil;
    DebugString display;
    DebugString stringValue;
    i64 integerValue = 0;
    f64 numberValue = 0;
    bool booleanValue = false;
    u32 reference = 0;
    bool truncated = false;
};

struct DebugVariable {
    explicit DebugVariable(const Ptr<MemoryResource>& owner)
        : value(owner), name(owner.get()) {}
    DebugValue value;
    DebugString name;
};

struct DebugTableEntry {
    explicit DebugTableEntry(const Ptr<MemoryResource>& owner) : key(owner), value(owner) {}
    DebugValue key;
    DebugValue value;
};

struct DebugTable {
    explicit DebugTable(MemoryResource* memory) : entries(memory) {}
    DebugTable(const DebugTable&) = delete;
    DebugTable& operator=(const DebugTable&) = delete;
    DebugTable(DebugTable&&) noexcept = default;
    DebugTable& operator=(DebugTable&&) = default;
    u32 id = 0;
    DebugVector<DebugTableEntry> entries;
    bool truncated = false;
};

struct DebugFrame {
    explicit DebugFrame(MemoryResource* memory)
        : source(memory), function(memory), locals(memory), upvalues(memory), globals(memory) {}
    DebugFrame(const DebugFrame&) = delete;
    DebugFrame& operator=(const DebugFrame&) = delete;
    DebugFrame(DebugFrame&&) noexcept = default;
    DebugFrame& operator=(DebugFrame&&) = default;
    u32 id = 0;
    DebugString source;
    DebugString function;
    u32 line = 0;
    DebugVector<DebugVariable> locals;
    DebugVector<DebugVariable> upvalues;
    DebugVector<DebugVariable> globals;
};

/** A bounded, immutable copy of paused execution. May be retained after resume or Isolate teardown. */
struct DebugSnapshot {
    explicit DebugSnapshot(Ptr<MemoryResource> owner)
        : memoryOwner(std::move(owner)), frames(memoryOwner.get()), tables(memoryOwner.get()) {}
    DebugSnapshot(const DebugSnapshot&) = delete;
    DebugSnapshot& operator=(const DebugSnapshot&) = delete;
    Ptr<MemoryResource> memoryOwner;
    DebugVector<DebugFrame> frames;
    DebugVector<DebugTable> tables;
    bool truncated = false;
};

struct DebugPause {
    DebugStopReason reason = DebugStopReason::pause;
    Ptr<const DebugSnapshot> snapshot;
};

/** Trusted development debugger. Commands run on the Isolate owner thread, including inside its pause handler. */
class Debugger final {
public:
    using PauseHandler = MoveOnlyFunction<Result<DebugResumeAction>(const DebugPause&)>;
    [[nodiscard]] static Result<Debugger> create(const Isolate& isolate, DebuggerConfig config = {}) noexcept;
    Debugger(Debugger&&) noexcept = default;
    Debugger& operator=(Debugger&&) noexcept = default;
    Debugger(const Debugger&) = delete;
    Debugger& operator=(const Debugger&) = delete;
    ~Debugger();

    /** Replace all breakpoints for one source; positive lines use Lua source numbering. */
    [[nodiscard]] Status setBreakpoints(StrView source, std::span<const u32> lines) noexcept;
    [[nodiscard]] Status setPauseHandler(PauseHandler handler) noexcept;
    /** The only Debugger command allowed on a foreign thread. Coalesces through DebugInterruptHandle. */
    void requestPause() const noexcept;
    /** Evaluate on the snapshot's Isolate owner thread; supports literals, lookup, and scalar arithmetic only. */
    [[nodiscard]] static Result<DebugValue> evaluate(const DebugSnapshot& snapshot, u32 frameId,
                                                    StrView expression) noexcept;

private:
    friend class detail::DebuggerAccess;
    explicit Debugger(Ptr<detail::DebuggerState> state) noexcept : state_(std::move(state)) {}
    Ptr<detail::DebuggerState> state_;
};

} // namespace luax
