#pragma once

#include <luax/Error.hpp>
#include <luax/Host.hpp>
#include <luax/MoveOnlyFunction.hpp>
#include <luax/Value.hpp>

#include <chrono>
#include <concepts>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace luax {

class Debugger;

namespace detail {
class CancellationRequest;
class DebugInterruptRequest;
class ExecutionObserverAccess;
class ContinuationAccess;
} // 命名空间 detail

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
 * 仅可移动的观察器，在 Isolate 所有者线程上按有界指令间隔调用。
 * Safepoint 及其可达数据均只在回调期间借用。
 */
class ExecutionObserver {
public:
    using Callback = MoveOnlyFunction<Result<SafepointAction>(const Safepoint&)>;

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
    /** 交互式调试仅在可信开发 Runtime 中可用。 */
    Debugger* debugger = nullptr;
};

/**
 * 唯一可以在非所有者线程使用的 Luax 执行对象。
 * 不拥有 Isolate 状态或无类型上下文指针；Isolate 销毁后的请求安全地不执行任何操作。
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
 * 供调试器或采样服务使用的可合并中断信号。
 * 请求可来自其他线程，但只有 Isolate 所有者线程会调用观察器。
 */
class DebugInterruptHandle {
public:
    DebugInterruptHandle() noexcept = default;

    void requestInterrupt() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept;

private:
    friend class Isolate;
    friend class Debugger;

    explicit DebugInterruptHandle(std::shared_ptr<detail::DebugInterruptRequest> request) noexcept
        : request_(std::move(request)) {}

    std::shared_ptr<detail::DebugInterruptRequest> request_;
};

/** 代表一次已挂起 Luax 执行轮次的所有者线程操作权限。 */
class ContinuationHandle {
public:
    ContinuationHandle() noexcept = default;

    [[nodiscard]] bool valid() const noexcept {
        return runtimeIdentity_ != 0 && isolateGeneration_ != 0 && moduleGeneration_ != 0 &&
               continuationGeneration_ != 0;
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return valid();
    }

private:
    friend class Isolate;
    friend class detail::ContinuationAccess;

    ContinuationHandle(std::uint64_t runtimeIdentity, std::uint32_t isolateSlot,
                       std::uint32_t isolateGeneration, std::uint32_t moduleSlot,
                       std::uint32_t moduleGeneration, std::uint32_t continuationGeneration) noexcept
        : runtimeIdentity_(runtimeIdentity), isolateSlot_(isolateSlot), isolateGeneration_(isolateGeneration),
          moduleSlot_(moduleSlot), moduleGeneration_(moduleGeneration),
          continuationGeneration_(continuationGeneration) {}

    std::uint64_t runtimeIdentity_ = 0;
    std::uint32_t isolateSlot_ = 0;
    std::uint32_t isolateGeneration_ = 0;
    std::uint32_t moduleSlot_ = 0;
    std::uint32_t moduleGeneration_ = 0;
    std::uint32_t continuationGeneration_ = 0;
};

struct CallResult {
    std::vector<OwnedValue> values;
    HostBoundarySnapshot hostBoundary;
};

struct ExecutionCompleted {
    CallResult result;
};

struct ExecutionSuspended {
    ContinuationHandle continuation;
    AwaitRequest request;
    std::uint64_t retainedBytes = 0;
    HostBoundarySnapshot hostBoundary;
};

using ExecutionStep = std::variant<ExecutionCompleted, ExecutionSuspended>;

} // 命名空间 luax
