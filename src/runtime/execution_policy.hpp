#pragma once

/**
 * @file execution_policy.hpp
 * @brief 运行时级 Lua 指令、截止时间、取消与终结器治理策略
 */

#include "common/types.hpp"

#include <atomic>
#include <chrono>
#include <limits>
#include <memory>

namespace Lua {

/**
 * @brief VM 执行策略检查点返回的稳定停止原因
 */
enum class ExecutionStopReason : u8 {
    None,
    InstructionBudgetExceeded,
    NativeWorkBudgetExceeded,
    DeadlineExceeded,
    Cancelled,
};

struct ExecutionPolicySnapshot {
    u64 initialInstructions;
    u64 remainingInstructions;
    u64 consumedInstructions;
    u64 initialNativeWork;
    u64 remainingNativeWork;
    u64 consumedNativeWork;
    u64 consumedGcWork;
    u64 reachedSafepoints;
    u64 nativeWorkSafepoints;
    u64 gcAssistSafepoints;
    u64 debugInterruptSafepoints;
    u64 observerNotifications;
    bool deadlineConfigured;
    bool cancellationRequested;
    bool debugInterruptRequested;
    ExecutionStopReason stopReason;
};

enum class ExecutionSafepointKind : u8 {
    Poll,
    Instruction,
    NativeWork,
    GcAssist,
    DebugInterrupt,
};

enum class ExecutionSafepointAction : u8 {
    ContinueExecution,
    CancelExecution,
};

class ExecutionSafepointObserver {
public:
    virtual ~ExecutionSafepointObserver() = default;
    [[nodiscard]] virtual ExecutionSafepointAction onSafepoint(ExecutionSafepointKind kind, u64 workUnits,
                                                               const ExecutionPolicySnapshot& snapshot) noexcept = 0;
};

/**
 * @brief 向非所有者线程公开的唯一线程安全执行控制接口
 *
 * 句柄仅公开单向原子请求；配置或清除策略仍属于所有者线程操作。下方共享状态使
 * EngineContext 析构后的迟到请求安全地成为无操作，而不会访问悬空指针。
 */
struct ExecutionCancellationState {
    std::atomic<bool> requested{false};
    std::atomic<bool> debugInterruptRequested{false};
};

/** Cumulative execution work and remaining limits preserved across suspension. */
struct ExecutionContinuationBudget {
    u64 initialInstructions = std::numeric_limits<u64>::max();
    u64 remainingInstructions = std::numeric_limits<u64>::max();
    u64 consumedInstructions = 0;
    u64 initialNativeWork = std::numeric_limits<u64>::max();
    u64 remainingNativeWork = std::numeric_limits<u64>::max();
    u64 consumedNativeWork = 0;
    u64 consumedGcWork = 0;
    u64 reachedSafepoints = 0;
    u64 nativeWorkSafepoints = 0;
    u64 gcAssistSafepoints = 0;
    u64 debugInterruptSafepoints = 0;
    u64 observerNotifications = 0;
    u64 finalizerBudgetPerDrain = std::numeric_limits<u64>::max();
};

/** Owner-held control and budget identity preserved while one structured continuation is suspended. */
struct ExecutionContinuationControl {
    std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max();
    std::shared_ptr<ExecutionCancellationState> cancellationState;
    ExecutionContinuationBudget budget;
};

/** @brief 可从宿主侧请求取消执行的共享句柄。 */
class ExecutionCancellationHandle {
public:
    ExecutionCancellationHandle() noexcept = default;

    void requestCancellation() const noexcept {
        if (const std::shared_ptr<ExecutionCancellationState> state = state_.lock()) {
            state->requested.store(true, std::memory_order_relaxed);
        }
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return !state_.expired();
    }

private:
    explicit ExecutionCancellationHandle(const std::shared_ptr<ExecutionCancellationState>& state) noexcept
        : state_(state) {}

    std::weak_ptr<ExecutionCancellationState> state_;

    friend class ExecutionPolicy;
};

/** @brief 向 future typed debugger/sampler 暴露的可合并 interrupt 信号。 */
class ExecutionDebugInterruptHandle {
public:
    ExecutionDebugInterruptHandle() noexcept = default;

    void requestInterrupt() const noexcept {
        if (const std::shared_ptr<ExecutionCancellationState> state = state_.lock()) {
            state->debugInterruptRequested.store(true, std::memory_order_release);
        }
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return !state_.expired();
    }

private:
    explicit ExecutionDebugInterruptHandle(const std::shared_ptr<ExecutionCancellationState>& state) noexcept
        : state_(state) {}

    std::weak_ptr<ExecutionCancellationState> state_;

    friend class ExecutionPolicy;
};

/**
 * @brief 单个运行时上下文内所有 LuaState 共享的执行限制
 *
 * 有限指令预算会在 Lua 调用、C 到 Lua 重入、让出与协程恢复之间持续消耗。截止时间使用
 * std::chrono::steady_clock，因此系统时钟调整不会延长或缩短已启动的执行窗口。每轮清理的
 * 终结器预算限制进入用户 __gc 回调的次数，同时保持默认不受限。仅所有者线程可配置策略，
 * 取消是唯一允许的跨线程操作。取消句柄只保留对独立分配状态的弱引用，因此上下文析构后的
 * 请求会安全地成为无操作。
 */
class ExecutionPolicy {
public:
    using Clock = std::chrono::steady_clock;
    using InstructionCount = u64;
    using NativeWorkCount = u64;
    using FinalizerCount = u64;

    static constexpr InstructionCount UnlimitedInstructions = std::numeric_limits<InstructionCount>::max();
    static constexpr NativeWorkCount UnlimitedNativeWork = std::numeric_limits<NativeWorkCount>::max();
    static constexpr FinalizerCount UnlimitedFinalizers = std::numeric_limits<FinalizerCount>::max();

    struct Limits {
        InstructionCount instructionBudget = UnlimitedInstructions;
        Clock::time_point deadline = Clock::time_point::max();
        FinalizerCount finalizerBudgetPerDrain = UnlimitedFinalizers;
        NativeWorkCount nativeWorkBudget = UnlimitedNativeWork;
    };

    ExecutionPolicy() : ExecutionPolicy(nullptr) {}
    explicit ExecutionPolicy(const LuaAllocator* allocator)
        : cancellationState_(std::allocate_shared<ExecutionCancellationState>(
              LuaSnapshotStdAllocator<ExecutionCancellationState>(allocator))) {}
    ExecutionPolicy(const ExecutionPolicy&) = delete;
    ExecutionPolicy& operator=(const ExecutionPolicy&) = delete;
    ExecutionPolicy(ExecutionPolicy&&) = delete;
    ExecutionPolicy& operator=(ExecutionPolicy&&) = delete;

    /**
     * @brief 启动新的执行窗口并清除先前的取消请求
     * @note 仅限所有者线程；不得与 Lua 执行并发调用。
     */
    void configure(const Limits& limits) noexcept {
        configureWindow(limits, true);
    }

    /** Start a continuation turn from the exact remaining budget and cumulative work snapshot. */
    void configureContinuation(const ExecutionContinuationControl& control) noexcept {
        if (control.cancellationState) {
            cancellationState_ = control.cancellationState;
        }
        initialInstructions_ = control.budget.initialInstructions;
        remainingInstructions_ = control.budget.remainingInstructions;
        consumedInstructions_ = control.budget.consumedInstructions;
        initialNativeWork_ = control.budget.initialNativeWork;
        remainingNativeWork_ = control.budget.remainingNativeWork;
        consumedNativeWork_ = control.budget.consumedNativeWork;
        consumedGcWork_ = control.budget.consumedGcWork;
        reachedSafepoints_ = control.budget.reachedSafepoints;
        nativeWorkSafepoints_ = control.budget.nativeWorkSafepoints;
        gcAssistSafepoints_ = control.budget.gcAssistSafepoints;
        debugInterruptSafepoints_ = control.budget.debugInterruptSafepoints;
        observerNotifications_ = control.budget.observerNotifications;
        deadline_ = control.deadline;
        finalizerBudgetPerDrain_ = control.budget.finalizerBudgetPerDrain;
        gcWorkBaseline_ = 0;
        gcWorkWindowActive_ = false;
        lastStopReason_ = ExecutionStopReason::None;
    }

    [[nodiscard]] ExecutionContinuationControl continuationControl() const noexcept {
        return ExecutionContinuationControl{
            deadline_,
            cancellationState_,
            ExecutionContinuationBudget{
                initialInstructions_,
                remainingInstructions_,
                consumedInstructions_,
                initialNativeWork_,
                remainingNativeWork_,
                consumedNativeWork_,
                consumedGcWork_,
                reachedSafepoints_,
                nativeWorkSafepoints_,
                gcAssistSafepoints_,
                debugInterruptSafepoints_,
                observerNotifications_,
                finalizerBudgetPerDrain_,
            },
        };
    }

private:
    void configureWindow(const Limits& limits, bool clearCancellationRequest) noexcept {
        initialInstructions_ = limits.instructionBudget;
        remainingInstructions_ = limits.instructionBudget;
        consumedInstructions_ = 0;
        deadline_ = limits.deadline;
        finalizerBudgetPerDrain_ = limits.finalizerBudgetPerDrain;
        initialNativeWork_ = limits.nativeWorkBudget;
        remainingNativeWork_ = limits.nativeWorkBudget;
        consumedNativeWork_ = 0;
        consumedGcWork_ = 0;
        reachedSafepoints_ = 0;
        nativeWorkSafepoints_ = 0;
        gcAssistSafepoints_ = 0;
        debugInterruptSafepoints_ = 0;
        observerNotifications_ = 0;
        gcWorkBaseline_ = 0;
        gcWorkWindowActive_ = false;
        if (clearCancellationRequest) {
            cancellationState_->requested.store(false, std::memory_order_relaxed);
        }
        lastStopReason_ = ExecutionStopReason::None;
    }

public:

    /**
     * @brief 禁用全部限制并清除先前的取消请求
     * @note 仅限所有者线程；不得与 Lua 执行并发调用。
     */
    void reset() noexcept {
        configure(Limits{});
    }

    /**
     * @brief 清除取消请求但不重置预算或截止时间
     * @note 仅限所有者线程；不得与 Lua 执行并发调用。
     */
    void clearCancellation() noexcept {
        cancellationState_->requested.store(false, std::memory_order_relaxed);
    }

    [[nodiscard]] ExecutionCancellationHandle cancellationHandle() noexcept {
        return ExecutionCancellationHandle(cancellationState_);
    }

    [[nodiscard]] ExecutionDebugInterruptHandle debugInterruptHandle() noexcept {
        return ExecutionDebugInterruptHandle(cancellationState_);
    }

    void setSafepointObserver(ExecutionSafepointObserver* observer, InstructionCount interval) noexcept {
        safepointObserver_ = observer;
        safepointInterval_ = observer == nullptr ? 0 : interval;
        safepointCountdown_ = safepointInterval_;
    }

    void clearSafepointObserver() noexcept {
        setSafepointObserver(nullptr, 0);
    }

    [[nodiscard]] InstructionCount initialInstructionBudget() const noexcept {
        return initialInstructions_;
    }

    [[nodiscard]] InstructionCount remainingInstructions() const noexcept {
        return remainingInstructions_;
    }

    [[nodiscard]] InstructionCount consumedInstructions() const noexcept {
        return consumedInstructions_;
    }

    [[nodiscard]] Clock::time_point deadline() const noexcept {
        return deadline_;
    }

    [[nodiscard]] bool hasInstructionBudget() const noexcept {
        return remainingInstructions_ != UnlimitedInstructions;
    }

    [[nodiscard]] bool hasDeadline() const noexcept {
        return deadline_ != Clock::time_point::max();
    }

    [[nodiscard]] NativeWorkCount remainingNativeWork() const noexcept {
        return remainingNativeWork_;
    }

    [[nodiscard]] NativeWorkCount initialNativeWorkBudget() const noexcept {
        return initialNativeWork_;
    }

    [[nodiscard]] NativeWorkCount consumedNativeWork() const noexcept {
        return consumedNativeWork_;
    }

    [[nodiscard]] NativeWorkCount consumedGcWork() const noexcept {
        return consumedGcWork_;
    }

    /**
     * @brief 单轮收集器或终结清理允许进入的 __gc 回调数上限
     *
     * 此限制会在每轮清理时补充，而不会跨执行窗口持续消耗。有限值会对常规垃圾回收终结过程
     * 分片，并限制关闭期间进入用户终结器的次数；零会抑制本轮回调，但关闭流程仍会销毁所有
     * 拥有的存储。
     */
    [[nodiscard]] FinalizerCount finalizerBudgetPerDrain() const noexcept {
        return finalizerBudgetPerDrain_;
    }

    [[nodiscard]] bool hasFinalizerBudget() const noexcept {
        return finalizerBudgetPerDrain_ != UnlimitedFinalizers;
    }

    [[nodiscard]] bool isCancellationRequested() const noexcept {
        return cancellationState_->requested.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool isDebugInterruptRequested() const noexcept {
        return cancellationState_->debugInterruptRequested.load(std::memory_order_acquire);
    }

    [[nodiscard]] ExecutionStopReason lastStopReason() const noexcept {
        return lastStopReason_;
    }

    [[nodiscard]] ExecutionPolicySnapshot snapshot() const noexcept {
        return ExecutionPolicySnapshot{
            initialInstructions_, remainingInstructions_,    consumedInstructions(),
            initialNativeWork_,   remainingNativeWork_,      consumedNativeWork(),
            consumedGcWork_,      reachedSafepoints_,        nativeWorkSafepoints_,
            gcAssistSafepoints_,  debugInterruptSafepoints_, observerNotifications_,
            hasDeadline(),        isCancellationRequested(), isDebugInterruptRequested(),
            lastStopReason_,
        };
    }

    /**
     * @brief 轮询同样适用于原生回调内部的停止条件
     *
     * 此检查点特意不消耗 Lua 指令预算。原生回调在有界工作分片之间协作调用它；只有 VM
     * 操作码调度会计量 Lua 指令。
     */
    [[nodiscard]] ExecutionStopReason pollStop() noexcept {
        return reachSafepoint(ExecutionSafepointKind::Poll, 0);
    }

    /**
     * @brief 消耗执行下一条 Lua VM 指令的许可
     *
     * 取消的优先级高于截止时间，截止时间又高于预算。配置为 N 的预算恰好允许执行 N 条指令。
     */
    [[nodiscard]] ExecutionStopReason consumeInstruction() noexcept {
        return reachSafepoint(ExecutionSafepointKind::Instruction, 1);
    }

    /**
     * @brief 计量原生库代码内部执行的有界工作
     *
     * 此预算特意独立于 VM 指令。原生操作要么获得全部请求单位，要么耗尽剩余配额并报告稳定的
     * 停止原因。
     */
    [[nodiscard]] ExecutionStopReason consumeNativeWork(NativeWorkCount units = 1) noexcept {
        return reachSafepoint(ExecutionSafepointKind::NativeWork, units);
    }

    /** @brief 记录自动 GC assist 实际执行的 object-level 工作。 */
    [[nodiscard]] ExecutionStopReason consumeGcAssist(NativeWorkCount units) noexcept {
        return reachSafepoint(ExecutionSafepointKind::GcAssist, units);
    }

    /** @brief 以 GC 的单调绝对计数启动当前产品执行窗口。 */
    void beginGcWorkWindow(u64 totalWorkUnits) noexcept {
        gcWorkBaseline_ = totalWorkUnits;
        gcWorkWindowActive_ = true;
    }

    /**
     * @brief 汇总一次自动收集入口及其之前对象注册/写屏障实际推进的 GC 工作。
     *
     * 活动产品窗口共享一条绝对基线，因此协程 LuaState 之间不会重复计量。脱离产品窗口的低层
     * 调用仍使用调用者提供的局部前后值。
     */
    [[nodiscard]] ExecutionStopReason consumeObservedGcWork(u64 beforeWorkUnits, u64 afterWorkUnits) noexcept {
        const u64 baseline = gcWorkWindowActive_ ? gcWorkBaseline_ : beforeWorkUnits;
        if (gcWorkWindowActive_) {
            gcWorkBaseline_ = afterWorkUnits;
        }
        const u64 workUnits = afterWorkUnits >= baseline ? afterWorkUnits - baseline : 0;
        return workUnits == 0 ? ExecutionStopReason::None : consumeGcAssist(workUnits);
    }

    /** @brief 在产品调用返回前冲刷尚未遇到自动收集入口的 GC 工作，并执行最终停止轮询。 */
    [[nodiscard]] ExecutionStopReason finishGcWorkWindow(u64 totalWorkUnits) noexcept {
        ExecutionStopReason stop = ExecutionStopReason::None;
        if (gcWorkWindowActive_) {
            const u64 workUnits = totalWorkUnits >= gcWorkBaseline_ ? totalWorkUnits - gcWorkBaseline_ : 0;
            gcWorkBaseline_ = totalWorkUnits;
            gcWorkWindowActive_ = false;
            if (workUnits != 0) {
                stop = consumeGcAssist(workUnits);
            }
        }
        return stop == ExecutionStopReason::None ? pollStop() : stop;
    }

private:
    [[nodiscard]] static u64 saturatingAdd(u64 left, u64 right) noexcept {
        return right > std::numeric_limits<u64>::max() - left ? std::numeric_limits<u64>::max() : left + right;
    }

    [[nodiscard]] ExecutionStopReason terminalStop() noexcept {
        if (cancellationState_->requested.load(std::memory_order_relaxed)) [[unlikely]] {
            lastStopReason_ = ExecutionStopReason::Cancelled;
            return lastStopReason_;
        }
        if (deadline_ != Clock::time_point::max() && Clock::now() >= deadline_) [[unlikely]] {
            lastStopReason_ = ExecutionStopReason::DeadlineExceeded;
            return lastStopReason_;
        }
        return ExecutionStopReason::None;
    }

    [[nodiscard]] ExecutionStopReason notifyObserver(ExecutionSafepointKind kind, u64 workUnits) noexcept {
        if (safepointObserver_ == nullptr) {
            return ExecutionStopReason::None;
        }
        observerNotifications_ = saturatingAdd(observerNotifications_, 1);
        if (safepointObserver_->onSafepoint(kind, workUnits, snapshot()) == ExecutionSafepointAction::CancelExecution)
            [[unlikely]] {
            cancellationState_->requested.store(true, std::memory_order_relaxed);
            lastStopReason_ = ExecutionStopReason::Cancelled;
            return lastStopReason_;
        }
        return terminalStop();
    }

    [[nodiscard]] ExecutionStopReason dispatchDebugInterrupt() noexcept {
        if (safepointObserver_ == nullptr ||
            !cancellationState_->debugInterruptRequested.exchange(false, std::memory_order_acq_rel)) {
            return ExecutionStopReason::None;
        }
        reachedSafepoints_ = saturatingAdd(reachedSafepoints_, 1);
        debugInterruptSafepoints_ = saturatingAdd(debugInterruptSafepoints_, 1);
        return notifyObserver(ExecutionSafepointKind::DebugInterrupt, 0);
    }

    [[nodiscard]] ExecutionStopReason reachSafepoint(ExecutionSafepointKind kind, u64 workUnits) noexcept {
        reachedSafepoints_ = saturatingAdd(reachedSafepoints_, 1);
        if (const ExecutionStopReason stop = terminalStop(); stop != ExecutionStopReason::None) [[unlikely]] {
            return stop;
        }
        if (const ExecutionStopReason stop = dispatchDebugInterrupt(); stop != ExecutionStopReason::None) [[unlikely]] {
            return stop;
        }

        switch (kind) {
        case ExecutionSafepointKind::Poll:
        case ExecutionSafepointKind::DebugInterrupt:
            return ExecutionStopReason::None;
        case ExecutionSafepointKind::Instruction:
            if (remainingInstructions_ != UnlimitedInstructions) {
                if (remainingInstructions_ == 0) [[unlikely]] {
                    lastStopReason_ = ExecutionStopReason::InstructionBudgetExceeded;
                    return lastStopReason_;
                }
                --remainingInstructions_;
            }
            consumedInstructions_ = saturatingAdd(consumedInstructions_, workUnits);
            if (safepointObserver_ != nullptr && safepointInterval_ != 0) {
                if (safepointCountdown_ > 1) {
                    --safepointCountdown_;
                } else {
                    safepointCountdown_ = safepointInterval_;
                    return notifyObserver(kind, workUnits);
                }
            }
            return ExecutionStopReason::None;
        case ExecutionSafepointKind::NativeWork:
            nativeWorkSafepoints_ = saturatingAdd(nativeWorkSafepoints_, 1);
            if (remainingNativeWork_ != UnlimitedNativeWork) {
                if (workUnits > remainingNativeWork_) [[unlikely]] {
                    consumedNativeWork_ = saturatingAdd(consumedNativeWork_, remainingNativeWork_);
                    remainingNativeWork_ = 0;
                    lastStopReason_ = ExecutionStopReason::NativeWorkBudgetExceeded;
                    return lastStopReason_;
                }
                remainingNativeWork_ -= workUnits;
            }
            consumedNativeWork_ = saturatingAdd(consumedNativeWork_, workUnits);
            return workUnits == 0 ? ExecutionStopReason::None : notifyObserver(kind, workUnits);
        case ExecutionSafepointKind::GcAssist:
            if (workUnits == 0) {
                return ExecutionStopReason::None;
            }
            gcAssistSafepoints_ = saturatingAdd(gcAssistSafepoints_, 1);
            consumedGcWork_ = saturatingAdd(consumedGcWork_, workUnits);
            return notifyObserver(kind, workUnits);
        }
        return ExecutionStopReason::None;
    }

    std::shared_ptr<ExecutionCancellationState> cancellationState_;
    InstructionCount initialInstructions_ = UnlimitedInstructions;
    InstructionCount remainingInstructions_ = UnlimitedInstructions;
    InstructionCount consumedInstructions_ = 0;
    NativeWorkCount initialNativeWork_ = UnlimitedNativeWork;
    NativeWorkCount remainingNativeWork_ = UnlimitedNativeWork;
    NativeWorkCount consumedNativeWork_ = 0;
    NativeWorkCount consumedGcWork_ = 0;
    u64 reachedSafepoints_ = 0;
    u64 nativeWorkSafepoints_ = 0;
    u64 gcAssistSafepoints_ = 0;
    u64 debugInterruptSafepoints_ = 0;
    u64 observerNotifications_ = 0;
    u64 gcWorkBaseline_ = 0;
    bool gcWorkWindowActive_ = false;
    Clock::time_point deadline_ = Clock::time_point::max();
    FinalizerCount finalizerBudgetPerDrain_ = UnlimitedFinalizers;
    ExecutionStopReason lastStopReason_ = ExecutionStopReason::None;
    ExecutionSafepointObserver* safepointObserver_ = nullptr;
    InstructionCount safepointInterval_ = 0;
    InstructionCount safepointCountdown_ = 0;
};

} // namespace Lua
