#pragma once

#include <luax/Error.hpp>
#include <luax/Host.hpp>
#include <luax/Value.hpp>

#include <chrono>
#include <concepts>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace luax {

namespace detail {
class CancellationRequest;
class DebugInterruptRequest;
class ExecutionObserverAccess;
} // namespace detail

struct ExecutionLimits {
    static constexpr std::uint64_t unlimited = std::numeric_limits<std::uint64_t>::max();

    std::uint64_t instructionBudget = unlimited;
    std::uint64_t nativeWorkBudget = unlimited;
    std::uint64_t finalizerBudgetPerDrain = unlimited;
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
};

struct ExecutionSnapshot {
    std::uint64_t initialInstructionBudget = ExecutionLimits::unlimited;
    std::uint64_t remainingInstructionBudget = ExecutionLimits::unlimited;
    std::uint64_t consumedInstructions = 0;
    std::uint64_t initialNativeWorkBudget = ExecutionLimits::unlimited;
    std::uint64_t remainingNativeWorkBudget = ExecutionLimits::unlimited;
    std::uint64_t consumedNativeWork = 0;
    std::uint64_t consumedGcWork = 0;
    std::uint64_t reachedSafepoints = 0;
    std::uint64_t nativeWorkSafepoints = 0;
    std::uint64_t gcAssistSafepoints = 0;
    std::uint64_t debugInterruptSafepoints = 0;
    std::uint64_t observerNotifications = 0;
    bool deadlineConfigured = false;
    bool cancellationRequested = false;
    bool debugInterruptRequested = false;
    StopReason stopReason = StopReason::none;
};

enum class SafepointKind : std::uint8_t {
    instruction,
    native_work,
    gc_assist,
    debug_interrupt,
};

struct Safepoint {
    SafepointKind kind = SafepointKind::instruction;
    std::uint64_t workUnits = 0;
    ExecutionSnapshot execution;
};

enum class SafepointAction : std::uint8_t {
    continue_execution,
    cancel_execution,
};

/**
 * A move-only observer invoked on the Isolate owner thread at bounded instruction intervals.
 * The Safepoint and all data reachable from it are borrowed only for the callback duration.
 */
class ExecutionObserver {
public:
    using Callback = std::move_only_function<Result<SafepointAction>(const Safepoint&)>;

    ExecutionObserver() noexcept = default;

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, ExecutionObserver> &&
                 std::same_as<std::invoke_result_t<Function&, const Safepoint&>, Result<SafepointAction>>)
    ExecutionObserver(Function&& function) : callback_(std::forward<Function>(function)) {}

    ExecutionObserver(const ExecutionObserver&) = delete;
    ExecutionObserver& operator=(const ExecutionObserver&) = delete;
    ExecutionObserver(ExecutionObserver&&) noexcept = default;
    ExecutionObserver& operator=(ExecutionObserver&&) noexcept = default;

    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(callback_);
    }

private:
    friend class detail::ExecutionObserverAccess;

    Callback callback_;
};

struct ExecutionOptions {
    ExecutionLimits limits;
    std::uint64_t observerInterval = 1024;
    ExecutionObserver observer;
};

/**
 * The only Luax execution object that may be used from a non-owner thread.
 * It owns no Isolate state or untyped context pointer; requests after Isolate teardown safely become no-ops.
 */
class CancellationHandle {
public:
    CancellationHandle() noexcept = default;

    void requestCancellation() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept;

private:
    friend class Isolate;

    explicit CancellationHandle(std::shared_ptr<detail::CancellationRequest> request) noexcept
        : request_(std::move(request)) {}

    std::shared_ptr<detail::CancellationRequest> request_;
};

/**
 * A coalescing interrupt signal for a debugger or sampling service.
 * Requests may originate on another thread, but only the Isolate owner thread invokes the observer.
 */
class DebugInterruptHandle {
public:
    DebugInterruptHandle() noexcept = default;

    void requestInterrupt() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept;

private:
    friend class Isolate;

    explicit DebugInterruptHandle(std::shared_ptr<detail::DebugInterruptRequest> request) noexcept
        : request_(std::move(request)) {}

    std::shared_ptr<detail::DebugInterruptRequest> request_;
};

struct CallResult {
    std::vector<OwnedValue> values;
    HostBoundarySnapshot hostBoundary;
};

} // namespace luax
