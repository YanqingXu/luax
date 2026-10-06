#pragma once

#include <luax/Error.hpp>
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
template <typename T> class DebugAllocator {
public:
    using value_type = T;
    using is_always_equal = std::false_type;
    DebugAllocator() = delete;
    DebugAllocator(std::pmr::memory_resource* resource) noexcept : resource_(resource) {}
    template <typename U> DebugAllocator(const DebugAllocator<U>& other) noexcept : resource_(other.resource()) {}
    [[nodiscard]] T* allocate(std::size_t count) {
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) throw std::bad_array_new_length();
        if constexpr (implementationMetadata())
            return static_cast<T*>(std::pmr::new_delete_resource()->allocate(count * sizeof(T), alignof(T)));
        else return static_cast<T*>(resource_->allocate(count * sizeof(T), alignof(T)));
    }
    void deallocate(T* pointer, std::size_t count) noexcept {
        if constexpr (implementationMetadata())
            std::pmr::new_delete_resource()->deallocate(pointer, count * sizeof(T), alignof(T));
        else resource_->deallocate(pointer, count * sizeof(T), alignof(T));
    }
    [[nodiscard]] std::pmr::memory_resource* resource() const noexcept { return resource_; }
    template <typename U> bool operator==(const DebugAllocator<U>& other) const noexcept { return resource_ == other.resource(); }
private:
    static constexpr bool implementationMetadata() noexcept {
#ifdef _MSC_VER
        return std::is_same_v<std::remove_cv_t<T>, std::_Container_proxy>;
#else
        return false;
#endif
    }
    std::pmr::memory_resource* resource_;
};
using DebugString = std::basic_string<char, std::char_traits<char>, DebugAllocator<char>>;
template <typename T> using DebugVector = std::vector<T, DebugAllocator<T>>;

enum class DebugStopReason : std::uint8_t { entry, breakpoint, step, pause };
enum class DebugResumeAction : std::uint8_t {
    continue_execution, step_in, step_over, step_out, cancel_execution,
};
enum class DebugValueKind : std::uint8_t {
    nil, boolean, integer, number, string, table, function, userdata, thread, tagged_scalar,
};

struct DebuggerConfig {
    bool stopOnEntry = false;
    std::size_t maxBreakpoints = 1024;
    std::size_t maxFrames = 64;
    std::size_t maxVariables = 4096;
    std::size_t maxTableEntries = 4096;
    std::size_t maxSnapshotBytes = 1024 * 1024;
    std::size_t maxStringBytes = 4096;
    std::size_t maxSourceBytes = 4096;
    std::size_t maxTableDepth = 4;
};

/** An owned value description. reference is a snapshot table ID, never a VM pointer. */
struct DebugValue {
    explicit DebugValue(std::shared_ptr<std::pmr::memory_resource> owner)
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
    std::shared_ptr<std::pmr::memory_resource> memoryOwner;
    DebugValueKind kind = DebugValueKind::nil;
    DebugString display;
    DebugString stringValue;
    std::int64_t integerValue = 0;
    double numberValue = 0;
    bool booleanValue = false;
    std::uint32_t reference = 0;
    bool truncated = false;
};

struct DebugVariable {
    explicit DebugVariable(const std::shared_ptr<std::pmr::memory_resource>& owner)
        : value(owner), name(owner.get()) {}
    DebugValue value;
    DebugString name;
};

struct DebugTableEntry {
    explicit DebugTableEntry(const std::shared_ptr<std::pmr::memory_resource>& owner) : key(owner), value(owner) {}
    DebugValue key;
    DebugValue value;
};

struct DebugTable {
    explicit DebugTable(std::pmr::memory_resource* memory) : entries(memory) {}
    DebugTable(const DebugTable&) = delete;
    DebugTable& operator=(const DebugTable&) = delete;
    DebugTable(DebugTable&&) noexcept = default;
    DebugTable& operator=(DebugTable&&) = default;
    std::uint32_t id = 0;
    DebugVector<DebugTableEntry> entries;
    bool truncated = false;
};

struct DebugFrame {
    explicit DebugFrame(std::pmr::memory_resource* memory)
        : source(memory), function(memory), locals(memory), upvalues(memory), globals(memory) {}
    DebugFrame(const DebugFrame&) = delete;
    DebugFrame& operator=(const DebugFrame&) = delete;
    DebugFrame(DebugFrame&&) noexcept = default;
    DebugFrame& operator=(DebugFrame&&) = default;
    std::uint32_t id = 0;
    DebugString source;
    DebugString function;
    std::uint32_t line = 0;
    DebugVector<DebugVariable> locals;
    DebugVector<DebugVariable> upvalues;
    DebugVector<DebugVariable> globals;
};

/** A bounded, immutable copy of paused execution. May be retained after resume or Isolate teardown. */
struct DebugSnapshot {
    explicit DebugSnapshot(std::shared_ptr<std::pmr::memory_resource> owner)
        : memoryOwner(std::move(owner)), frames(memoryOwner.get()), tables(memoryOwner.get()) {}
    DebugSnapshot(const DebugSnapshot&) = delete;
    DebugSnapshot& operator=(const DebugSnapshot&) = delete;
    std::shared_ptr<std::pmr::memory_resource> memoryOwner;
    DebugVector<DebugFrame> frames;
    DebugVector<DebugTable> tables;
    bool truncated = false;
};

struct DebugPause {
    DebugStopReason reason = DebugStopReason::pause;
    std::shared_ptr<const DebugSnapshot> snapshot;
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
    [[nodiscard]] Status setBreakpoints(std::string_view source, std::span<const std::uint32_t> lines) noexcept;
    [[nodiscard]] Status setPauseHandler(PauseHandler handler) noexcept;
    /** The only Debugger command allowed on a foreign thread. Coalesces through DebugInterruptHandle. */
    void requestPause() const noexcept;
    /** Evaluate on the snapshot's Isolate owner thread; supports literals, lookup, and scalar arithmetic only. */
    [[nodiscard]] static Result<DebugValue> evaluate(const DebugSnapshot& snapshot, std::uint32_t frameId,
                                                    std::string_view expression) noexcept;

private:
    friend class detail::DebuggerAccess;
    explicit Debugger(std::shared_ptr<detail::DebuggerState> state) noexcept : state_(std::move(state)) {}
    std::shared_ptr<detail::DebuggerState> state_;
};

} // namespace luax
