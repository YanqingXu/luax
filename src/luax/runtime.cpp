#include <luax/Runtime.hpp>
#include <luax/Debugger.hpp>

#include "common/lua_error.hpp"
#if defined(LUAX_DEVELOPMENT_RUNTIME)
#include "compiler/codegen/codegen.hpp"
#include "compiler/parser/parser.hpp"
#endif
#include "core/function.hpp"
#include "core/buffer.hpp"
#include "core/host_object_handle.hpp"
#include "core/metatable.hpp"
#include "core/gc_string.hpp"
#include "core/table.hpp"
#include "core/upvalue.hpp"
#include "core/value.hpp"
#include "debug/interactive_debugger.hpp"
#include "luax/byte_io_internal.hpp"
#include "luax/hierarchical_memory_resource.hpp"
#include "luax/host_internal.hpp"
#include "luax/host_error.hpp"
#include "runtime/binary_chunk.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"
#include "runtime/standard_service_access.hpp"
#include "stdlib/standard_library.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/host_object_access.hpp"
#include "vm/vm.hpp"
#include "vm/vm_constants.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(LUAX_DEVELOPMENT_RUNTIME) == defined(LUAX_PRODUCTION_RUNTIME)
#error "Exactly one Luax Runtime build mode must be selected"
#endif

namespace luax::detail {

class CancellationRequest final {
public:
    explicit CancellationRequest(Lua::ExecutionCancellationHandle handle) noexcept : handle_(std::move(handle)) {}

    void requestCancellation() const noexcept {
        handle_.requestCancellation();
    }

    [[nodiscard]] bool valid() const noexcept {
        return static_cast<bool>(handle_);
    }

private:
    Lua::ExecutionCancellationHandle handle_;
};

class DebugInterruptRequest final {
public:
    explicit DebugInterruptRequest(Lua::ExecutionDebugInterruptHandle handle) noexcept : handle_(std::move(handle)) {}

    void requestInterrupt() const noexcept {
        handle_.requestInterrupt();
    }

    [[nodiscard]] bool valid() const noexcept {
        return static_cast<bool>(handle_);
    }

private:
    Lua::ExecutionDebugInterruptHandle handle_;
};

class ExecutionObserverAccess final {
public:
    [[nodiscard]] static Result<SafepointAction> notify(ExecutionObserver& observer, const Safepoint& safepoint) {
        return observer.callback_(safepoint);
    }
};

class ContinuationAccess final {
public:
    [[nodiscard]] static ContinuationHandle make(std::uint64_t runtimeIdentity, std::uint32_t isolateSlot,
                                                 std::uint32_t isolateGeneration, std::uint32_t moduleSlot,
                                                 std::uint32_t moduleGeneration,
                                                 std::uint32_t continuationGeneration) noexcept {
        return ContinuationHandle(runtimeIdentity, isolateSlot, isolateGeneration, moduleSlot, moduleGeneration,
                                  continuationGeneration);
    }
};

struct RuntimeControl {
    std::mutex mutex;
    std::thread::id owner;
    RuntimeImpl* runtime = nullptr;
    std::uint64_t identity = 0;
    bool hostCallbackActive = false;
    bool byteIoCallbackActive = false;
    bool observerCallbackActive = false;

    [[nodiscard]] bool callbackActive() const noexcept {
        return hostCallbackActive || byteIoCallbackActive || observerCallbackActive;
    }
};

class RuntimeCallbackScope final {
public:
    explicit RuntimeCallbackScope(RuntimeControl& control) noexcept
        : control_(control), previous_(control.hostCallbackActive) {
        control_.hostCallbackActive = true;
    }
    ~RuntimeCallbackScope() {
        control_.hostCallbackActive = previous_;
    }

private:
    RuntimeControl& control_;
    bool previous_;
};

namespace {

std::atomic<std::uint64_t> nextRuntimeIdentity{1};
constexpr std::size_t fallbackDiagnosticBytes = 4096;
#if defined(LUAX_DEVELOPMENT_RUNTIME)
constexpr RuntimeMode runtimeBuildMode = RuntimeMode::development;
#else
constexpr RuntimeMode runtimeBuildMode = RuntimeMode::production;
#endif

class RuntimeIdentityExhausted final : public std::runtime_error {
public:
    RuntimeIdentityExhausted() : std::runtime_error("Luax runtime identity space is exhausted") {}
};

[[nodiscard]] ErrorCode errorCodeForRuntimeFault(Lua::RuntimeFaultKind kind) noexcept {
    switch (kind) {
    case Lua::RuntimeFaultKind::Runtime:
        return ErrorCode::runtime_error;
    case Lua::RuntimeFaultKind::IntegerOverflow:
        return ErrorCode::integer_overflow;
    case Lua::RuntimeFaultKind::PrecisionLoss:
        return ErrorCode::precision_loss;
    case Lua::RuntimeFaultKind::DivisionByZero:
        return ErrorCode::division_by_zero;
    }
    return ErrorCode::runtime_error;
}

[[nodiscard]] std::uint64_t allocateRuntimeIdentity() noexcept {
    std::uint64_t current = nextRuntimeIdentity.load(std::memory_order_relaxed);
    while (current != 0) {
        const std::uint64_t next = current == std::numeric_limits<std::uint64_t>::max() ? 0 : current + 1;
        if (nextRuntimeIdentity.compare_exchange_weak(current, next, std::memory_order_relaxed)) {
            return current;
        }
    }
    return 0;
}

[[nodiscard]] std::uint32_t nextGeneration(std::uint32_t generation) noexcept {
    if (generation == std::numeric_limits<std::uint32_t>::max()) {
        return 0;
    }
    return generation + 1;
}

[[nodiscard]] std::string boundedMessage(std::string_view message, std::size_t limit) {
    if (message.size() <= limit) {
        return std::string(message);
    }
    return std::string(message.substr(0, limit));
}

[[nodiscard]] std::string boundedCallbackMessage(std::string_view prefix, std::string_view detail, std::size_t limit) {
    std::string result;
    result.reserve(std::min(limit, prefix.size() + std::min(detail.size(), limit)));
    result.append(prefix.substr(0, limit));
    if (result.size() < limit) {
        result.append(detail.substr(0, limit - result.size()));
    }
    return result;
}

[[nodiscard]] Error makeError(ErrorCode code, ErrorPhase phase, std::string message,
                              StopReason stopReason = StopReason::none) {
    return Error(code, phase, std::move(message), stopReason);
}

[[nodiscard]] Error makeMemoryLimitError(ErrorPhase phase, std::string message,
                                         const HierarchicalMemoryResource* resource) {
    std::optional<BudgetSnapshot> budget;
    if (resource != nullptr) {
        std::shared_ptr<MemoryBudgetLedger> ledger = resource->lastRejectedLedger();
        if (ledger == nullptr) {
            ledger = resource->generationLedger();
        }
        const MemoryLedgerSnapshot snapshot = ledger->snapshot();
        if (snapshot.normalLimitBytes != MemoryBudgetLimits::unlimited) {
            const std::size_t consumed =
                snapshot.failedAllocations == 0 ? snapshot.liveBytes : snapshot.liveBytesAtLastRejection;
            budget = BudgetSnapshot{static_cast<std::uint64_t>(snapshot.normalLimitBytes),
                                    static_cast<std::uint64_t>(consumed)};
        }
    }
    return Error(ErrorCode::resource_limit, phase, std::move(message), StopReason::memory_limit, {}, {}, {}, budget);
}

[[nodiscard]] Error wrongThreadError() {
    return makeError(ErrorCode::wrong_thread, ErrorPhase::lifecycle,
                     "Luax runtime operation must execute on its owner thread");
}

[[nodiscard]] Error staleIsolateError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::lifecycle,
                     "Luax isolate handle is closed, foreign, or stale");
}

[[nodiscard]] Error staleModuleError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::loading, "Luax module handle is unloaded, foreign, or stale");
}

[[nodiscard]] Error staleFunctionError() {
    return makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                     "Luax function handle is unloaded, foreign, or stale");
}

[[nodiscard]] Error boundaryReentrancyError(ErrorPhase phase) {
    return makeError(ErrorCode::invalid_state, phase,
                     "Luax runtime operations cannot re-enter from a HostFunction, byte-I/O, or observer callback");
}

struct ModuleSlot {
    std::uint32_t generation = 1;
    Lua::Function* initializer = nullptr;
    Lua::Table* environment = nullptr;

    StandardServices services;
    bool servicesConfigured = false;
    bool executionStarted = false;

    struct FunctionSlot {
        std::uint32_t generation = 1;
        Lua::Function* function = nullptr;
        std::uint64_t descriptorBytes = 0;
    };

    struct ClassSlot {
        struct Member {
            Lua::GCString* name = nullptr;
            HostClassMemberKind kind = HostClassMemberKind::method;
            Lua::Function* function = nullptr;
            Lua::Function* setter = nullptr;
        };

        explicit ClassSlot(const Lua::LuaAllocator* allocator)
            : members(Lua::LuaSnapshotStdAllocator<Member>(allocator)) {}

        Lua::GCString* name = nullptr;
        TypeTag type;
        std::uint32_t ownerShard = 0;
        std::uint32_t moduleEpoch = 0;
        std::uint64_t capability = 0;
        std::uint64_t compatibilityIdentity = 0;
        Lua::Table* classTable = nullptr;
        Lua::LuaOwnedVector<Member> members;
        std::uint64_t descriptorBytes = 0;
    };

    struct NamespaceSlot {
        explicit NamespaceSlot(const Lua::LuaAllocator* allocator)
            : functions(Lua::LuaSnapshotStdAllocator<Lua::Function*>(allocator)) {}

        Lua::GCString* name = nullptr;
        Lua::Table* table = nullptr;
        Lua::LuaOwnedVector<Lua::Function*> functions;
        std::uint64_t descriptorBytes = 0;
    };

    struct RetainedValueSlot {
        std::uint32_t generation = 1;
        Lua::Userdata* object = nullptr;
    };

    ModuleSlot(const Lua::LuaAllocator* allocator, std::shared_ptr<MemoryBudgetLedger> ledger)
        : memory(std::move(ledger)), functions(Lua::LuaSnapshotStdAllocator<FunctionSlot>(allocator)),
          namespaces(Lua::LuaSnapshotStdAllocator<NamespaceSlot>(allocator)),
          classes(Lua::LuaSnapshotStdAllocator<ClassSlot>(allocator)),
          retainedValues(Lua::LuaSnapshotStdAllocator<RetainedValueSlot>(allocator)) {}

    std::shared_ptr<MemoryBudgetLedger> memory;
    Lua::LuaOwnedVector<FunctionSlot> functions;
    Lua::LuaOwnedVector<NamespaceSlot> namespaces;
    Lua::LuaOwnedVector<ClassSlot> classes;
    Lua::LuaOwnedVector<RetainedValueSlot> retainedValues;
    std::size_t retainedValueCount = 0;
    std::uint64_t retainedValueBytes = 0;
};

struct ProductStateDeleter {
    void operator()(Lua::LuaState* state) const noexcept {
        Lua::LuaState::destroyState(state);
    }
};

/**
 * The sole owner of every VM value reachable from a suspended frame. Destroying the root
 * closes upvalues, drops saved call frames, and makes all cross-yield value slots collectible.
 */
class ContinuationFrameRoot final {
public:
    ContinuationFrameRoot(Lua::LuaState& state, std::size_t rootedValueSlots) noexcept
        : state_(&state), rootedValueSlots_(rootedValueSlots) {}

    ContinuationFrameRoot(const ContinuationFrameRoot&) = delete;
    ContinuationFrameRoot& operator=(const ContinuationFrameRoot&) = delete;
    ContinuationFrameRoot(ContinuationFrameRoot&&) = delete;
    ContinuationFrameRoot& operator=(ContinuationFrameRoot&&) = delete;

    ~ContinuationFrameRoot() {
        Lua::VM::abortSuspendedCall(state_);
    }

    void refresh(std::size_t rootedValueSlots) noexcept {
        rootedValueSlots_ = rootedValueSlots;
    }

    [[nodiscard]] std::size_t rootedValueSlots() const noexcept {
        return rootedValueSlots_;
    }

private:
    Lua::LuaState* state_;
    std::size_t rootedValueSlots_ = 0;
};

void incrementSaturating(std::uint64_t& value) noexcept {
    if (value != std::numeric_limits<std::uint64_t>::max()) {
        ++value;
    }
}

/** Owner-thread arbitration for exactly one terminal winner per suspended turn. */
class ContinuationTerminalState final {
public:
    ContinuationTerminalState(std::uint32_t generation, std::uint64_t retainedBytes,
                              ContinuationMetricsSnapshot& metrics) noexcept
        : generation_(generation), metrics_(&metrics) {
        metrics_->activeContinuations = 1;
        beginPending(retainedBytes);
    }

    ContinuationTerminalState(const ContinuationTerminalState&) = delete;
    ContinuationTerminalState& operator=(const ContinuationTerminalState&) = delete;

    ~ContinuationTerminalState() {
        if (pending()) {
            (void)tryWin(ContinuationTerminalKind::failed);
        }
        metrics_->activeContinuations = 0;
        metrics_->pendingTurns = 0;
        metrics_->retainedBytes = 0;
        incrementSaturating(metrics_->continuationReleases);
    }

    [[nodiscard]] bool pending() const noexcept {
        return winner_ == ContinuationTerminalKind::none;
    }

    [[nodiscard]] bool tryWin(ContinuationTerminalKind kind) noexcept {
        if (kind == ContinuationTerminalKind::none) {
            return false;
        }
        if (!pending()) {
            incrementSaturating(metrics_->terminalLosses);
            return false;
        }
        winner_ = kind;
        metrics_->pendingTurns = 0;
        metrics_->retainedBytes = 0;
        metrics_->lastWinner = kind;
        metrics_->lastGeneration = generation_;
        incrementSaturating(metrics_->terminalWins);
        switch (kind) {
        case ContinuationTerminalKind::completed:
            incrementSaturating(metrics_->completedWins);
            break;
        case ContinuationTerminalKind::cancelled:
            incrementSaturating(metrics_->cancelledWins);
            break;
        case ContinuationTerminalKind::timed_out:
            incrementSaturating(metrics_->timedOutWins);
            break;
        case ContinuationTerminalKind::shutdown:
            incrementSaturating(metrics_->shutdownWins);
            break;
        case ContinuationTerminalKind::generation_retired:
            incrementSaturating(metrics_->generationRetiredWins);
            break;
        case ContinuationTerminalKind::failed:
            incrementSaturating(metrics_->failedWins);
            break;
        case ContinuationTerminalKind::none:
            break;
        }
        return true;
    }

    [[nodiscard]] bool beginNextTurn(std::uint32_t generation, std::uint64_t retainedBytes) noexcept {
        if (pending() || generation == 0) {
            return false;
        }
        generation_ = generation;
        winner_ = ContinuationTerminalKind::none;
        beginPending(retainedBytes);
        return true;
    }

    [[nodiscard]] std::uint32_t generation() const noexcept {
        return generation_;
    }

    [[nodiscard]] ContinuationTerminalKind winner() const noexcept {
        return winner_;
    }

private:
    void beginPending(std::uint64_t retainedBytes) noexcept {
        metrics_->pendingTurns = 1;
        metrics_->retainedBytes = retainedBytes;
        incrementSaturating(metrics_->suspendedTurns);
    }

    std::uint32_t generation_ = 0;
    ContinuationTerminalKind winner_ = ContinuationTerminalKind::none;
    ContinuationMetricsSnapshot* metrics_ = nullptr;
};

struct ContinuationTerminalRecord {
    std::uint32_t moduleSlot = 0;
    std::uint32_t moduleGeneration = 0;
    std::uint32_t continuationGeneration = 0;
    ContinuationTerminalKind winner = ContinuationTerminalKind::none;
    bool valid = false;
};

/** One atomic owner for a suspended frame, its roots, epoch, control state, and ledgers. */
struct ContinuationState final {
    ContinuationState(Lua::LuaState& state, std::uint32_t generation, std::uint32_t moduleSlot,
                      std::uint32_t moduleGeneration, std::uint64_t retainedBytes,
                      std::shared_ptr<MemoryBudgetLedger> moduleMemory,
                      std::shared_ptr<MemoryBudgetLedger> invocationMemory, Lua::ExecutionContinuationControl control,
                      HostBoundarySnapshot hostBoundary, ContinuationMetricsSnapshot& metrics) noexcept
        : terminal(generation, retainedBytes, metrics), frameRoot(state, state.getAbsoluteTop()),
          moduleSlot(moduleSlot), moduleGeneration(moduleGeneration), retainedBytes(retainedBytes),
          moduleMemory(std::move(moduleMemory)), invocationMemory(std::move(invocationMemory)),
          control(std::move(control)), hostBoundary(hostBoundary) {}

    ContinuationState(const ContinuationState&) = delete;
    ContinuationState& operator=(const ContinuationState&) = delete;
    ContinuationState(ContinuationState&&) = delete;
    ContinuationState& operator=(ContinuationState&&) = delete;

    [[nodiscard]] bool refreshTurn(std::uint32_t nextGeneration, std::uint64_t nextRetainedBytes,
                                   std::size_t rootedValueSlots) noexcept {
        if (!terminal.beginNextTurn(nextGeneration, nextRetainedBytes)) {
            return false;
        }
        retainedBytes = nextRetainedBytes;
        frameRoot.refresh(rootedValueSlots);
        return true;
    }

    ContinuationTerminalState terminal;
    ContinuationFrameRoot frameRoot;
    std::uint32_t moduleSlot = 0;
    std::uint32_t moduleGeneration = 0;
    std::uint64_t retainedBytes = 0;
    std::shared_ptr<MemoryBudgetLedger> moduleMemory;
    std::shared_ptr<MemoryBudgetLedger> invocationMemory;
    Lua::ExecutionContinuationControl control;
    HostBoundarySnapshot hostBoundary;
};

class IsolateState final : public Lua::HostObjectAccess, public HostRetainedValueStore {
public:
    IsolateState(const RuntimeConfig& config, std::shared_ptr<HierarchicalMemoryResource> resource,
                 std::uint64_t runtimeIdentity, std::uint32_t isolateSlot, std::uint32_t isolateGeneration,
                 RuntimeControl& runtimeControl)
        : memory(std::move(resource)), context(memory, makeRuntimeConfiguration(config)),
          state(Lua::LuaState::newResourceState(context)),
          modules(Lua::LuaSnapshotStdAllocator<ModuleSlot>(&context.allocator())), runtimeIdentity(runtimeIdentity),
          isolateSlot(isolateSlot), isolateGeneration(isolateGeneration),
          maxRetainedValuesPerModule(config.maxRetainedValuesPerModule),
          maxRetainedValueBytesPerModule(config.maxRetainedValueBytesPerModule), runtimeControl_(&runtimeControl) {
        if (!state) {
            throw std::bad_alloc();
        }
        context.globalState().setHostObjectAccess(this);
        state->setDiagnosticByteLimit(config.maxDiagnosticBytes);
    }

    IsolateState(const IsolateState&) = delete;
    IsolateState& operator=(const IsolateState&) = delete;

    void clear() noexcept {
        RuntimeCallbackScope callbackScope(*runtimeControl_);
        auto emergency = memory->scopedAttribution({}, {}, true);
        if (state) {
            releaseContinuation(ContinuationTerminalKind::shutdown);
            if (state->getStatus() == Lua::ThreadStatus::Yield) {
                Lua::VM::abortSuspendedCall(state.get());
            }
            state->setTop(0);
            context.gc().finalizeAll(state.get());
        }
        context.globalState().setHostObjectAccess(nullptr);
        for (ModuleSlot& module : modules) {
            module.services = {};
            module.servicesConfigured = false;
            module.executionStarted = false;
            if (module.initializer != nullptr) {
                for (ModuleSlot::RetainedValueSlot& retained : module.retainedValues) {
                    if (retained.object == nullptr) {
                        continue;
                    }
                    context.gc().removeRoot(retained.object);
                    context.gc().destroyManagedObject(retained.object);
                    retained.object = nullptr;
                    retained.generation = nextGeneration(retained.generation);
                    if (hostMetrics.retainedValueReleases != std::numeric_limits<std::uint64_t>::max()) {
                        ++hostMetrics.retainedValueReleases;
                    }
                }
                hostMetrics.retainedValueCount = module.retainedValueCount <= hostMetrics.retainedValueCount
                                                     ? hostMetrics.retainedValueCount - module.retainedValueCount
                                                     : 0;
                hostMetrics.retainedValueBytes = module.retainedValueBytes <= hostMetrics.retainedValueBytes
                                                     ? hostMetrics.retainedValueBytes - module.retainedValueBytes
                                                     : 0;
                module.retainedValueCount = 0;
                module.retainedValueBytes = 0;
                for (ModuleSlot::ClassSlot& hostClass : module.classes) {
                    if (hostClass.classTable == nullptr) {
                        continue;
                    }
                    for (ModuleSlot::ClassSlot::Member& member : hostClass.members) {
                        if (member.function != nullptr) {
                            context.gc().removeRoot(member.function);
                            member.function = nullptr;
                        }
                        if (member.setter != nullptr) {
                            context.gc().removeRoot(member.setter);
                            member.setter = nullptr;
                        }
                    }
                    context.gc().removeRoot(hostClass.classTable);
                    hostClass.classTable = nullptr;
                    hostClass.name = nullptr;
                    hostClass.type = {};
                    if (hostClass.descriptorBytes <= hostMetrics.descriptorBytes) {
                        hostMetrics.descriptorBytes -= hostClass.descriptorBytes;
                    } else {
                        hostMetrics.descriptorBytes = 0;
                    }
                    hostClass.descriptorBytes = 0;
                }
                for (ModuleSlot::FunctionSlot& function : module.functions) {
                    if (function.function != nullptr) {
                        context.gc().removeRoot(function.function);
                        function.function = nullptr;
                        if (function.descriptorBytes <= hostMetrics.descriptorBytes) {
                            hostMetrics.descriptorBytes -= function.descriptorBytes;
                        } else {
                            hostMetrics.descriptorBytes = 0;
                        }
                        function.descriptorBytes = 0;
                        function.generation = nextGeneration(function.generation);
                    }
                }
                context.gc().removeRoot(module.initializer);
                module.initializer = nullptr;
                module.environment = nullptr;
                module.generation = nextGeneration(module.generation);
            }
        }
        state.reset();
        lastInvocationMemory.reset();
    }

    ~IsolateState() noexcept {
        clear();
    }

    [[nodiscard]] bool get(Lua::LuaState& vmState, Lua::Userdata& object, const Lua::Value& key,
                           Lua::Value& result) override;
    [[nodiscard]] bool set(Lua::LuaState& vmState, Lua::Userdata& object, const Lua::Value& key,
                           const Lua::Value& value) override;
    [[nodiscard]] Result<RetainedValueHandle> retain(std::uint32_t moduleSlot, std::uint32_t moduleGeneration,
                                                     const ObjectHandle& value) noexcept override;

    [[nodiscard]] bool continuationPending() const noexcept {
        return continuation.has_value();
    }

    [[nodiscard]] ContinuationState* pendingContinuation() noexcept {
        return continuation ? &*continuation : nullptr;
    }

    [[nodiscard]] const ContinuationState* pendingContinuation() const noexcept {
        return continuation ? &*continuation : nullptr;
    }

    [[nodiscard]] bool claimContinuation(ContinuationTerminalKind kind) noexcept {
        return continuation && continuation->terminal.tryWin(kind);
    }

    [[nodiscard]] bool refreshContinuationTurn(std::uint32_t nextGeneration, std::uint64_t nextRetainedBytes,
                                               std::size_t rootedValueSlots) noexcept {
        if (!continuation || continuation->terminal.pending()) {
            return false;
        }
        rememberTerminal(*continuation);
        return continuation->refreshTurn(nextGeneration, nextRetainedBytes, rootedValueSlots);
    }

    void releaseContinuation(ContinuationTerminalKind fallback) noexcept {
        if (!continuation) {
            return;
        }
        if (continuation->terminal.pending()) {
            (void)continuation->terminal.tryWin(fallback);
        }
        rememberTerminal(*continuation);
        continuation.reset();
    }

    [[nodiscard]] bool recordTerminalLossIfMatches(std::uint32_t moduleSlot, std::uint32_t moduleGeneration,
                                                   std::uint32_t continuationGeneration) noexcept {
        if (!lastTerminal.valid || lastTerminal.moduleSlot != moduleSlot ||
            lastTerminal.moduleGeneration != moduleGeneration ||
            lastTerminal.continuationGeneration != continuationGeneration) {
            return false;
        }
        incrementSaturating(continuationMetrics.terminalLosses);
        return true;
    }

    std::shared_ptr<HierarchicalMemoryResource> memory;
    Lua::EngineContext context;
    std::unique_ptr<Lua::LuaState, ProductStateDeleter> state;
    Lua::LuaOwnedVector<ModuleSlot> modules;
    std::shared_ptr<MemoryBudgetLedger> lastInvocationMemory;
    HostBoundaryMetricsSnapshot hostMetrics;
    ContinuationMetricsSnapshot continuationMetrics;
    HostBoundarySnapshot lastHostBoundary;
    bool hasLastHostBoundary = false;
    std::optional<ContinuationState> continuation;
    ContinuationTerminalRecord lastTerminal;
    std::uint32_t nextContinuationGeneration = 1;
    std::uint64_t runtimeIdentity = 0;
    std::uint32_t isolateSlot = 0;
    std::uint32_t isolateGeneration = 0;
    std::size_t maxRetainedValuesPerModule = 0;
    std::uint64_t maxRetainedValueBytesPerModule = 0;

private:
    void rememberTerminal(const ContinuationState& value) noexcept {
        if (value.terminal.pending()) {
            return;
        }
        lastTerminal = ContinuationTerminalRecord{value.moduleSlot, value.moduleGeneration, value.terminal.generation(),
                                                  value.terminal.winner(), true};
    }

    RuntimeControl* runtimeControl_;

    static Lua::RuntimeConfiguration makeRuntimeConfiguration(const RuntimeConfig& config) {
        Lua::RuntimeConfiguration result;
        result.languageProfile = config.languageProfile == LanguageProfile::yan_game_strict_v1
                                     ? Lua::LanguageProfile::YanGameStrictV1
                                     : Lua::LanguageProfile::Lua51CompatV1;
        result.sandbox = config.languageProfile == LanguageProfile::yan_game_strict_v1
                             ? Lua::SandboxProfile::gameServer()
                             : Lua::SandboxProfile::unrestricted();
        result.compilation.maxSourceBytes = config.maxSourceBytes;
        result.compilation.maxReaderPieces = config.maxSourcePieces;
        result.resources.maxSourceBytes = config.maxSourceBytes;
        result.resources.maxProtoBytes = config.maxBytecodeBytes;
        result.resources.maxBytecodeVerificationWork = config.maxBytecodeVerificationWork;
        result.resources.maxReaderPieces = std::max(config.maxSourcePieces, config.maxBytecodePieces);
        result.resources.maxJsonInputBytes = config.standardLibraries.jsonInputBytes;
        result.resources.maxJsonOutputBytes = config.standardLibraries.jsonOutputBytes;
        result.resources.maxJsonDepth = config.standardLibraries.jsonDepth;
        result.resources.maxJsonNodes = config.standardLibraries.jsonNodes;
        return result;
    }
};

[[nodiscard]] bool IsolateState::get(Lua::LuaState& vmState, Lua::Userdata& object, const Lua::Value& key,
                                     Lua::Value& result) {
    const ObjectHandle* handle = Lua::hostObjectHandle(&object);
    if (handle == nullptr) {
        return false;
    }
    if (!handle->structurallyValid()) {
        throw Lua::HostCallError(
            makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Host object handle is structurally stale"));
    }

    ModuleSlot::ClassSlot* selected = nullptr;
    for (ModuleSlot& module : modules) {
        if (module.initializer == nullptr) {
            continue;
        }
        for (ModuleSlot::ClassSlot& hostClass : module.classes) {
            if (hostClass.classTable != nullptr && hostClass.type == handle->type &&
                hostClass.moduleEpoch == handle->moduleEpoch) {
                selected = &hostClass;
                break;
            }
        }
        if (selected != nullptr) {
            break;
        }
    }
    if (selected == nullptr) {
        throw Lua::HostCallError(
            makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Host object class or module epoch is stale"));
    }
    if (handle->ownerShard != selected->ownerShard) {
        throw Lua::HostCallError(makeError(ErrorCode::wrong_thread, ErrorPhase::execution,
                                           "Host object belongs to a different owner shard"));
    }
    if ((handle->capabilityMask & selected->capability) != selected->capability) {
        throw Lua::HostCallError(
            makeError(ErrorCode::invalid_state, ErrorPhase::execution, "Host object capability is not granted"));
    }
    if (!key.isString()) {
        result = Lua::Value();
        return true;
    }

    for (const ModuleSlot::ClassSlot::Member& member : selected->members) {
        if (member.name != key.asString() || member.kind == HostClassMemberKind::factory) {
            continue;
        }
        if (member.kind == HostClassMemberKind::method) {
            result = Lua::Value(member.function);
            return true;
        }
        const std::array<Lua::Value, 1> arguments{Lua::Value(&object)};
        Lua::callFunctionWithResult(&vmState, result, Lua::Value(member.function), arguments);
        return true;
    }

    result = Lua::Value();
    return true;
}

[[nodiscard]] bool IsolateState::set(Lua::LuaState& vmState, Lua::Userdata& object, const Lua::Value& key,
                                     const Lua::Value& value) {
    const ObjectHandle* handle = Lua::hostObjectHandle(&object);
    if (handle == nullptr) {
        return false;
    }
    if (!handle->structurallyValid()) {
        throw Lua::HostCallError(
            makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Host object handle is structurally stale"));
    }

    ModuleSlot::ClassSlot* selected = nullptr;
    for (ModuleSlot& module : modules) {
        if (module.initializer == nullptr) {
            continue;
        }
        for (ModuleSlot::ClassSlot& hostClass : module.classes) {
            if (hostClass.classTable != nullptr && hostClass.type == handle->type &&
                hostClass.moduleEpoch == handle->moduleEpoch) {
                selected = &hostClass;
                break;
            }
        }
        if (selected != nullptr) {
            break;
        }
    }
    if (selected == nullptr) {
        throw Lua::HostCallError(
            makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Host object class or module epoch is stale"));
    }
    if (handle->ownerShard != selected->ownerShard) {
        throw Lua::HostCallError(makeError(ErrorCode::wrong_thread, ErrorPhase::execution,
                                           "Host object belongs to a different owner shard"));
    }
    if ((handle->capabilityMask & selected->capability) != selected->capability) {
        throw Lua::HostCallError(
            makeError(ErrorCode::invalid_state, ErrorPhase::execution, "Host object capability is not granted"));
    }
    if (!key.isString()) {
        throw Lua::HostCallError(makeError(ErrorCode::invalid_argument, ErrorPhase::execution,
                                           "Host object property name must be a string"));
    }

    for (const ModuleSlot::ClassSlot::Member& member : selected->members) {
        if (member.name != key.asString() || member.kind == HostClassMemberKind::factory ||
            member.kind == HostClassMemberKind::method) {
            continue;
        }
        if (member.setter == nullptr) {
            throw Lua::HostCallError(
                makeError(ErrorCode::invalid_state, ErrorPhase::execution, "Host object field is readonly"));
        }
        const std::array<Lua::Value, 2> arguments{Lua::Value(&object), value};
        Lua::callFunction(&vmState, Lua::Value(member.setter), arguments);
        return true;
    }

    throw Lua::HostCallError(
        makeError(ErrorCode::invalid_argument, ErrorPhase::execution, "Host object property is not registered"));
}

Result<RetainedValueHandle> IsolateState::retain(std::uint32_t moduleSlot, std::uint32_t moduleGeneration,
                                                 const ObjectHandle& value) noexcept {
    constexpr std::uint64_t retainedBytes = 33;
    try {
        if (moduleSlot >= modules.size()) {
            return std::unexpected(staleModuleError());
        }
        ModuleSlot& module = modules[moduleSlot];
        if (module.initializer == nullptr || module.generation != moduleGeneration) {
            return std::unexpected(staleModuleError());
        }
        if (module.retainedValueCount >= maxRetainedValuesPerModule ||
            module.retainedValueBytes > maxRetainedValueBytesPerModule ||
            retainedBytes > maxRetainedValueBytesPerModule - module.retainedValueBytes) {
            if (hostMetrics.retainedValueRejections != std::numeric_limits<std::uint64_t>::max()) {
                ++hostMetrics.retainedValueRejections;
            }
            return std::unexpected(
                Error(ErrorCode::resource_limit, ErrorPhase::execution, "Host retained object limit exceeded",
                      StopReason::memory_limit, {}, {}, {},
                      BudgetSnapshot{maxRetainedValueBytesPerModule, module.retainedValueBytes + retainedBytes}));
        }

        auto attribution = memory->scopedAttribution(module.memory);
        std::size_t slot = module.retainedValues.size();
        for (std::size_t index = 0; index < module.retainedValues.size(); ++index) {
            if (module.retainedValues[index].object == nullptr && module.retainedValues[index].generation != 0) {
                slot = index;
                break;
            }
        }
        if (slot == module.retainedValues.size()) {
            if (module.retainedValues.size() >= maxRetainedValuesPerModule) {
                if (hostMetrics.retainedValueRejections != std::numeric_limits<std::uint64_t>::max()) {
                    ++hostMetrics.retainedValueRejections;
                }
                return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Host retained object slot capacity exceeded",
                                                 StopReason::memory_limit));
            }
            module.retainedValues.emplace_back();
        }

        ModuleSlot::RetainedValueSlot& retained = module.retainedValues[slot];
        Lua::Userdata* retainedObject = context.gc().createRoot<Lua::Userdata>(sizeof(ObjectHandle));
        try {
            Lua::initializeHostObjectHandle(*retainedObject, value);
        } catch (...) {
            context.gc().removeRoot(retainedObject);
            context.gc().destroyManagedObject(retainedObject);
            throw;
        }
        retained.object = retainedObject;
        ++module.retainedValueCount;
        module.retainedValueBytes += retainedBytes;
        hostMetrics.retainedValueCount += 1;
        hostMetrics.retainedValueBytes += retainedBytes;
        hostMetrics.retainedValuePeakCount =
            std::max(hostMetrics.retainedValuePeakCount, hostMetrics.retainedValueCount);
        hostMetrics.retainedValuePeakBytes =
            std::max(hostMetrics.retainedValuePeakBytes, hostMetrics.retainedValueBytes);
        return makeHandle(runtimeIdentity, isolateSlot, isolateGeneration, moduleSlot, moduleGeneration,
                          static_cast<std::uint32_t>(slot), retained.generation);
    } catch (const std::bad_alloc&) {
        if (hostMetrics.retainedValueRejections != std::numeric_limits<std::uint64_t>::max()) {
            ++hostMetrics.retainedValueRejections;
        }
        return std::unexpected(
            makeMemoryLimitError(ErrorPhase::execution, "Host retained object allocation failed", memory.get()));
    } catch (const Lua::MemoryError& error) {
        if (hostMetrics.retainedValueRejections != std::numeric_limits<std::uint64_t>::max()) {
            ++hostMetrics.retainedValueRejections;
        }
        return std::unexpected(makeMemoryLimitError(
            ErrorPhase::execution, boundedMessage(error.what(), fallbackDiagnosticBytes), memory.get()));
    } catch (const std::exception& error) {
        return std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                         boundedMessage(error.what(), fallbackDiagnosticBytes),
                                         StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                         "Unknown Host retained object failure", StopReason::runtime_fault));
    }
}

struct IsolateSlot {
    std::uint32_t generation = 1;
    Lua::LuaOwnedPtr<IsolateState> state;
};

} // namespace

class RuntimeImpl {
public:
    RuntimeImpl(RuntimeConfig value, std::uint64_t identityValue) : config(std::move(value)), identity(identityValue) {
        if (config.memoryBudget != nullptr) {
            const MemoryBudgetGroupState& shared = MemoryBudgetGroupAccess::state(*config.memoryBudget);
            memoryUpstream = shared.upstream;
            processMemory = shared.process;
            serviceMemory = shared.service;
        } else {
            memoryUpstream = config.memoryResource;
            processMemory = HierarchicalMemoryResource::makeLedger(MemoryScope::process, config.memory.process);
            serviceMemory = HierarchicalMemoryResource::makeLedger(MemoryScope::service, config.memory.service);
        }
        std::ranges::sort(config.taggedScalarTypes, {},
                          [](const TaggedScalarType& entry) { return std::pair{entry.type.id, entry.type.version}; });
    }

    void shutdownNow() noexcept {
        if (stopped) {
            return;
        }
        for (IsolateSlot& isolate : isolates) {
            if (isolate.state) {
                isolate.state->clear();
                isolate.state.reset();
                isolate.generation = nextGeneration(isolate.generation);
            }
        }
        stopped = true;
    }

    ~RuntimeImpl() noexcept {
        shutdownNow();
    }

    RuntimeConfig config;
    std::uint64_t identity;
    std::shared_ptr<MemoryResource> memoryUpstream;
    std::shared_ptr<MemoryBudgetLedger> processMemory;
    std::shared_ptr<MemoryBudgetLedger> serviceMemory;
    bool stopped = false;
    std::vector<IsolateSlot> isolates;
};

namespace {

struct StackReset {
    Lua::LuaState* state;
    bool active = true;

    void release() noexcept {
        active = false;
    }

    ~StackReset() noexcept {
        if (active) {
            state->setTop(0);
        }
    }
};

[[nodiscard]] std::optional<Error> validateConfig(const RuntimeConfig& config) {
    constexpr std::size_t maxIsolates = 65536;
    constexpr std::size_t maxModules = 1024 * 1024;
    constexpr std::size_t maxFunctions = 1024 * 1024;
    constexpr std::size_t maxNamespaces = 64 * 1024;
    constexpr std::size_t maxNamespaceEntries = 64 * 1024;
    constexpr std::size_t maxClasses = 64 * 1024;
    constexpr std::size_t maxClassMembers = 64 * 1024;
    constexpr std::size_t maxRetainedValues = 1024 * 1024;
    constexpr std::size_t maxSourceBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxSourcePieces = 1024 * 1024;
    constexpr std::size_t maxBytecodeBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxBytecodePieces = 1024 * 1024;
    constexpr std::size_t maxBytecodeVerificationWork = 64 * 1024 * 1024;
    constexpr std::size_t maxChunkNameBytes = 64 * 1024;
    constexpr std::size_t maxExportNameBytes = 64 * 1024;
    constexpr std::size_t maxArguments = 4096;
    constexpr std::size_t maxArgumentStringBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxArgumentBufferBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxResults = 4096;
    constexpr std::size_t maxResultStringBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxResultBufferBytes = 64 * 1024 * 1024;
    constexpr std::size_t maxDiagnosticBytes = 64 * 1024;
    if (config.standardLibraries.jsonInputBytes == 0 || config.standardLibraries.jsonInputBytes > 64 * 1024 * 1024 ||
        config.standardLibraries.jsonOutputBytes == 0 || config.standardLibraries.jsonOutputBytes > 64 * 1024 * 1024 ||
        config.standardLibraries.jsonDepth == 0 || config.standardLibraries.jsonDepth > 64 ||
        config.standardLibraries.jsonNodes == 0 || config.standardLibraries.jsonNodes > 1024 * 1024) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration, "Invalid standard-library limits");
    }
    constexpr std::uint64_t maxHostBoundaryBytes = 256ULL * 1024 * 1024;
    constexpr std::uint64_t maxTransferNodes = 1024 * 1024;
    constexpr std::uint32_t maxTransferDepth = 64;
    constexpr std::uint64_t maxTransferCollectionEntries = 1024 * 1024;
    constexpr std::uint64_t maxTransferNameBytes = 64 * 1024;
    constexpr std::size_t maxTaggedScalarTypes = 4096;
    constexpr std::size_t maxTaggedScalarTypeNameBytes = 1024;
    constexpr std::size_t maxTaggedScalarTypeNameTotalBytes = 1024 * 1024;

    if (config.mode != runtimeBuildMode) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig mode does not match the linked Luax Runtime target");
    }
    if (config.mode == RuntimeMode::production && !config.bundlePolicy) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "Production RuntimeConfig requires a signed Bundle policy");
    }

    if (config.languageProfile != LanguageProfile::lua51_compat_v1 &&
        config.languageProfile != LanguageProfile::yan_game_strict_v1) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig contains an unknown language profile");
    }

    if (config.bundlePolicy) {
        const ProductionBundlePolicy& policy = *config.bundlePolicy;
        const bool missingPublicKey =
            std::ranges::all_of(policy.publicKey, [](std::byte value) { return value == std::byte{0}; });
        if (missingPublicKey || policy.epoch == 0) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig Bundle policy requires a public key and nonzero epoch");
        }
        const BundleCompatibility& compatibility = policy.compatibility;
        if (compatibility.bundle.version != currentBundleCompatibilityVersion ||
            compatibility.bytecode.version != currentBytecodeCompatibilityVersion ||
            compatibility.compiler.version != currentCompilerCompatibilityVersion ||
            compatibility.runtime.version != currentRuntimeCompatibilityVersion ||
            compatibility.language.version != languageProfileId(config.languageProfile) ||
            compatibility.hostApi.version != currentHostApiCompatibilityVersion ||
            compatibility.capabilities.version != currentCapabilityManifestVersion ||
            compatibility.stateSchema.version != currentStateSchemaVersion ||
            compatibility.effectSchema.version != currentEffectSchemaVersion) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig Bundle policy contains an unknown compatibility version");
        }
        BundleManifest probe;
        probe.compatibility = compatibility;
        probe.epoch = policy.epoch;
        probe.sourceDigest.fill(std::byte{1});
        probe.bytecodeDigest.fill(std::byte{1});
        probe.keyId = bundleKeyId(policy.publicKey);
        probe.signature.fill(std::byte{1});
        if (const auto valid = validateBundleManifest(probe); !valid) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig Bundle policy is incomplete at " +
                                 std::string(bundleManifestFieldName(valid.error().field)));
        }
    }

    const auto invalidHostBoundaryLimit = [maxHostBoundaryBytes](std::uint64_t limit) noexcept {
        return limit == 0 || (limit != HostBoundaryLimits::unlimited && limit > maxHostBoundaryBytes);
    };

    if (config.maxIsolates == 0 || config.maxIsolates > maxIsolates || config.maxModulesPerIsolate == 0 ||
        config.maxModulesPerIsolate > maxModules || config.maxFunctionsPerModule == 0 ||
        config.maxFunctionsPerModule > maxFunctions || config.maxNamespacesPerModule == 0 ||
        config.maxNamespacesPerModule > maxNamespaces || config.maxNamespaceEntries == 0 ||
        config.maxNamespaceEntries > maxNamespaceEntries || config.maxClassesPerModule == 0 ||
        config.maxClassesPerModule > maxClasses || config.maxClassMembers == 0 ||
        config.maxClassMembers > maxClassMembers || config.maxRetainedValuesPerModule == 0 ||
        config.maxRetainedValuesPerModule > maxRetainedValues || config.maxRetainedValueBytesPerModule == 0 ||
        config.maxRetainedValueBytesPerModule > maxHostBoundaryBytes || config.maxSourceBytes == 0 ||
        config.maxSourceBytes > maxSourceBytes || config.maxSourcePieces == 0 ||
        config.maxSourcePieces > maxSourcePieces || config.maxBytecodeBytes == 0 ||
        config.maxBytecodeBytes > maxBytecodeBytes || config.maxBytecodePieces == 0 ||
        config.maxBytecodePieces > maxBytecodePieces || config.maxBytecodeVerificationWork == 0 ||
        config.maxBytecodeVerificationWork > maxBytecodeVerificationWork || config.maxChunkNameBytes == 0 ||
        config.maxChunkNameBytes > maxChunkNameBytes || config.maxExportNameBytes == 0 ||
        config.maxExportNameBytes > maxExportNameBytes || config.maxArguments == 0 ||
        config.maxArguments > maxArguments || config.maxArgumentStringBytes == 0 ||
        config.maxArgumentStringBytes > maxArgumentStringBytes || config.maxArgumentBufferBytes == 0 ||
        config.maxArgumentBufferBytes > maxArgumentBufferBytes || config.maxResults == 0 ||
        config.maxResults > maxResults || config.maxResultStringBytes == 0 ||
        config.maxResultStringBytes > maxResultStringBytes || config.maxResultBufferBytes == 0 ||
        config.maxResultBufferBytes > maxResultBufferBytes || config.maxDiagnosticBytes == 0 ||
        config.maxDiagnosticBytes > maxDiagnosticBytes || config.maxTaggedScalarTypes == 0 ||
        config.maxTaggedScalarTypes > maxTaggedScalarTypes || config.maxTaggedScalarTypeNameBytes == 0 ||
        config.maxTaggedScalarTypeNameBytes > maxTaggedScalarTypeNameBytes ||
        config.maxTaggedScalarTypeNameTotalBytes == 0 ||
        config.maxTaggedScalarTypeNameTotalBytes > maxTaggedScalarTypeNameTotalBytes ||
        invalidHostBoundaryLimit(config.hostBoundary.argumentBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.resultBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.copyBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.conversionBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.retainedBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.effectBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.diagnosticBytes) ||
        invalidHostBoundaryLimit(config.hostBoundary.descriptorBytes) || config.awaitRequests.maxRequestBytes == 0 ||
        config.awaitRequests.maxRequestBytes > maxHostBoundaryBytes || config.awaitRequests.maxNameBytes == 0 ||
        config.awaitRequests.maxNameBytes > maxTransferNameBytes ||
        config.awaitRequests.transferValue.maxTotalBytes == 0 ||
        config.awaitRequests.transferValue.maxTotalBytes > config.awaitRequests.maxRequestBytes ||
        config.awaitRequests.transferValue.maxNodes == 0 ||
        config.awaitRequests.transferValue.maxNodes > maxTransferNodes ||
        config.awaitRequests.transferValue.maxDepth == 0 ||
        config.awaitRequests.transferValue.maxDepth > maxTransferDepth ||
        config.awaitRequests.transferValue.maxStringBytes == 0 ||
        config.awaitRequests.transferValue.maxStringBytes > maxHostBoundaryBytes ||
        config.awaitRequests.transferValue.maxBufferBytes == 0 ||
        config.awaitRequests.transferValue.maxBufferBytes > maxHostBoundaryBytes ||
        config.awaitRequests.transferValue.maxArrayElements == 0 ||
        config.awaitRequests.transferValue.maxArrayElements > maxTransferCollectionEntries ||
        config.awaitRequests.transferValue.maxObjectEntries == 0 ||
        config.awaitRequests.transferValue.maxObjectEntries > maxTransferCollectionEntries ||
        config.awaitRequests.transferValue.maxObjectKeyBytes == 0 ||
        config.awaitRequests.transferValue.maxObjectKeyBytes > maxTransferNameBytes) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig contains a zero or unsupported bound");
    }

    const auto validMemoryBudget = [](const MemoryBudgetLimits& limits) noexcept {
        if (limits.hardLimitBytes == MemoryBudgetLimits::unlimited) {
            return limits.emergencyReserveBytes == 0;
        }
        if (limits.emergencyReserveBytes > limits.hardLimitBytes) {
            return false;
        }
        const std::size_t normalLimit = limits.hardLimitBytes - limits.emergencyReserveBytes;
        return limits.softLimitBytes == MemoryBudgetLimits::unlimited || limits.softLimitBytes <= normalLimit;
    };
    if (!validMemoryBudget(config.memory.process) || !validMemoryBudget(config.memory.service) ||
        !validMemoryBudget(config.memory.shard) || !validMemoryBudget(config.memory.generation) ||
        !validMemoryBudget(config.memory.module) || !validMemoryBudget(config.memory.invocation)) {
        return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                         "RuntimeConfig memory limits require soft <= hard - reserve and a finite reserve owner");
    }
    const auto defaultMemoryBudget = [](const MemoryBudgetLimits& limits) noexcept {
        return limits.softLimitBytes == MemoryBudgetLimits::unlimited &&
               limits.hardLimitBytes == MemoryBudgetLimits::unlimited && limits.emergencyReserveBytes == 0;
    };
    if (config.memoryBudget != nullptr &&
        (config.memoryBudget->scope() != MemoryScope::service || config.memoryResource != nullptr ||
         !defaultMemoryBudget(config.memory.process) || !defaultMemoryBudget(config.memory.service))) {
        return makeError(
            ErrorCode::invalid_argument, ErrorPhase::configuration,
            "RuntimeConfig shared memoryBudget must be a service group and exclusively owns process/service policy");
    }

    if (config.taggedScalarTypes.size() > config.maxTaggedScalarTypes) {
        return makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                         "RuntimeConfig TaggedScalar type registry exceeds its entry limit");
    }

    const auto validTypeName = [](std::string_view name) {
        const auto asciiLetter = [](char value) {
            return (value >= 'A' && value <= 'Z') || (value >= 'a' && value <= 'z');
        };
        const auto asciiDigit = [](char value) { return value >= '0' && value <= '9'; };
        if (name.empty() || !asciiLetter(name.front())) {
            return false;
        }
        return std::ranges::all_of(
            name, [&](char value) { return asciiLetter(value) || asciiDigit(value) || value == '_' || value == '.'; });
    };

    std::size_t typeNameBytes = 0;
    for (std::size_t index = 0; index < config.taggedScalarTypes.size(); ++index) {
        const TaggedScalarType& entry = config.taggedScalarTypes[index];
        if (entry.type.id == 0 || entry.type.version == 0) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type tags must have non-zero id and version");
        }
        if (entry.bitWidth == 0 || entry.bitWidth > 64) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar bit width must be in [1, 64]");
        }
        if (entry.name.size() > config.maxTaggedScalarTypeNameBytes || !validTypeName(entry.name)) {
            return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type name is invalid or exceeds its byte limit");
        }
        if (entry.name.size() > config.maxTaggedScalarTypeNameTotalBytes - typeNameBytes) {
            return makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                             "RuntimeConfig TaggedScalar type names exceed their total byte limit");
        }
        typeNameBytes += entry.name.size();
        for (std::size_t previous = 0; previous < index; ++previous) {
            const TaggedScalarType& existing = config.taggedScalarTypes[previous];
            if (entry.type == existing.type) {
                return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                 "RuntimeConfig TaggedScalar type tags must be unique");
            }
            if (entry.name == existing.name) {
                return makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                 "RuntimeConfig TaggedScalar type names must be unique");
            }
        }
    }
    return std::nullopt;
}

[[nodiscard]] const TaggedScalarType* findRegisteredTaggedScalar(const RuntimeConfig& config, TypeTag type) noexcept {
    const auto found = std::ranges::find(config.taggedScalarTypes, type, &TaggedScalarType::type);
    return found == config.taggedScalarTypes.end() ? nullptr : std::addressof(*found);
}

[[nodiscard]] bool fitsTaggedScalarWidth(const TaggedScalarType& type, std::uint64_t bits) noexcept {
    return type.bitWidth == 64 || bits < (std::uint64_t{1} << type.bitWidth);
}

[[nodiscard]] IsolateSlot* findIsolate(RuntimeImpl& runtime, std::uint64_t runtimeIdentity, std::uint32_t slot,
                                       std::uint32_t generation) noexcept {
    if (runtime.identity != runtimeIdentity || slot >= runtime.isolates.size()) {
        return nullptr;
    }
    IsolateSlot& isolate = runtime.isolates[slot];
    if (!isolate.state || isolate.generation != generation) {
        return nullptr;
    }
    return &isolate;
}

[[nodiscard]] ModuleSlot* findModule(IsolateState& isolate, std::uint32_t slot, std::uint32_t generation) noexcept {
    if (slot >= isolate.modules.size()) {
        return nullptr;
    }
    ModuleSlot& module = isolate.modules[slot];
    if (module.initializer == nullptr || module.generation != generation) {
        return nullptr;
    }
    return &module;
}

[[nodiscard]] ModuleSlot::FunctionSlot* findFunction(ModuleSlot& module, std::uint32_t slot,
                                                     std::uint32_t generation) noexcept {
    if (slot >= module.functions.size()) {
        return nullptr;
    }
    ModuleSlot::FunctionSlot& function = module.functions[slot];
    if (function.function == nullptr || function.generation != generation) {
        return nullptr;
    }
    return &function;
}

[[nodiscard]] std::string runtimeErrorMessage(Lua::LuaState& state, std::size_t limit) {
    if (state.getTop() < 1) {
        return "Luax execution failed";
    }
    const Lua::Value& value = state.at(-1);
    if (!value.isString() || value.asString() == nullptr) {
        return "Luax execution failed with a non-string error object";
    }
    return boundedMessage(value.asString()->view(), limit);
}

[[nodiscard]] Result<OwnedValue> detachValue(const Lua::Value& value, std::size_t& stringBytes,
                                             std::size_t& bufferByteCount, const RuntimeConfig& config) {
    if (value.isNil()) {
        return OwnedValue::nil();
    }
    if (value.isBoolean()) {
        return OwnedValue::boolean(value.asBoolean());
    }
    if (value.isNumber()) {
        return OwnedValue::number(value.asNumber());
    }
    if (value.isInteger()) {
        return OwnedValue::integer(value.asInteger());
    }
    if (value.isTaggedScalar()) {
        const Lua::TaggedScalar scalar = value.asTaggedScalar();
        const TypeTag type{scalar.type.id, scalar.type.version};
        const TaggedScalarType* registered = findRegisteredTaggedScalar(config, type);
        if (registered == nullptr || !fitsTaggedScalarWidth(*registered, scalar.bits)) {
            return std::unexpected(makeError(ErrorCode::unsupported_value, ErrorPhase::execution,
                                             "Luax cannot detach an unregistered or out-of-width TaggedScalar result"));
        }
        return OwnedValue::taggedScalar(type, scalar.bits);
    }
    if (value.isString() && value.asString() != nullptr) {
        const std::string_view data = value.asString()->view();
        if (data.size() > config.maxResultStringBytes - stringBytes) {
            return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                             "Luax result string budget exceeded", StopReason::memory_limit));
        }
        stringBytes += data.size();
        return OwnedValue::string(std::string(data));
    }
    if (value.isUserdata() && Lua::isBuffer(value.asUserdata())) {
        const std::span<const std::byte> data = Lua::bufferBytes(*value.asUserdata());
        if (data.size() > config.maxResultBufferBytes - bufferByteCount) {
            return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                             "Luax result buffer budget exceeded", StopReason::memory_limit));
        }
        bufferByteCount += data.size();
        return OwnedValue::buffer(Buffer(data.begin(), data.end()));
    }
    if (value.isUserdata()) {
        if (const ObjectHandle* handle = Lua::hostObjectHandle(value.asUserdata())) {
            if (!handle->structurallyValid()) {
                return std::unexpected(makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                                 "Luax cannot detach a structurally stale Host object handle"));
            }
            return OwnedValue::objectHandle(*handle);
        }
    }
    return std::unexpected(
        makeError(ErrorCode::unsupported_value, ErrorPhase::execution,
                  "Luax can detach only scalar, string, buffer, registered TaggedScalar, and Host object handle "
                  "results"));
}

void pushBuffer(Lua::LuaState& state, std::span<const std::byte> bytes) {
    Lua::GarbageCollector& gc = state.getGlobalState().getGC();
    Lua::Userdata* buffer = gc.createRoot<Lua::Userdata>(bytes.size());
    try {
        Lua::initializeBuffer(*buffer);
        if (!bytes.empty()) {
            std::memcpy(buffer->getData(), bytes.data(), bytes.size());
        }
        state.pushValue(Lua::Value(buffer));
    } catch (...) {
        gc.removeRoot(buffer);
        gc.destroyManagedObject(buffer);
        throw;
    }
    gc.removeRoot(buffer);
}

void pushObjectHandle(Lua::LuaState& state, const ObjectHandle& handle) {
    Lua::GarbageCollector& gc = state.getGlobalState().getGC();
    Lua::Userdata* object = gc.createRoot<Lua::Userdata>(sizeof(ObjectHandle));
    try {
        Lua::initializeHostObjectHandle(*object, handle);
        state.pushValue(Lua::Value(object));
    } catch (...) {
        gc.removeRoot(object);
        gc.destroyManagedObject(object);
        throw;
    }
    gc.removeRoot(object);
}

[[nodiscard]] Status validateTransferTaggedScalars(const TransferValue& value, const RuntimeConfig& config) {
    if (const TaggedScalar* scalar = value.taggedScalarIf()) {
        const TaggedScalarType* registered = findRegisteredTaggedScalar(config, scalar->type);
        if (registered == nullptr || !fitsTaggedScalarWidth(*registered, scalar->bits)) {
            return std::unexpected(makeError(ErrorCode::invalid_argument, ErrorPhase::execution,
                                             "TransferValue contains an unregistered or out-of-width TaggedScalar"));
        }
    }
    if (const TransferValue::Array* values = value.arrayIf()) {
        for (const TransferValue& child : *values) {
            if (auto status = validateTransferTaggedScalars(child, config); !status) {
                return status;
            }
        }
    } else {
        for (const TransferValue& child : value.objectValues()) {
            if (auto status = validateTransferTaggedScalars(child, config); !status) {
                return status;
            }
        }
    }
    return {};
}

[[nodiscard]] Result<AwaitRequestStats> validateRuntimeAwaitRequest(const AwaitRequest& request,
                                                                    const RuntimeConfig& config) {
    auto validated = validateAwaitRequest(request, config.awaitRequests);
    if (!validated) {
        return std::unexpected(std::move(validated).error());
    }
    const TransferValue* payload = nullptr;
    if (const auto* rpc = std::get_if<RpcAwait>(&request)) {
        payload = &rpc->payload;
    } else if (const auto* repository = std::get_if<RepositoryAwait>(&request)) {
        payload = &repository->payload;
    } else if (const auto* actor = std::get_if<ActorMessageAwait>(&request)) {
        const TaggedScalarType* registered = findRegisteredTaggedScalar(config, actor->recipient.type);
        if (registered == nullptr || !fitsTaggedScalarWidth(*registered, actor->recipient.bits)) {
            return std::unexpected(makeError(ErrorCode::invalid_argument, ErrorPhase::execution,
                                             "ActorMessageAwait recipient is unregistered or out of width"));
        }
        payload = &actor->payload;
    }
    if (payload != nullptr) {
        if (auto status = validateTransferTaggedScalars(*payload, config); !status) {
            return std::unexpected(std::move(status).error());
        }
    }
    return validated;
}

void discardTopTransferValue(Lua::LuaState& state) noexcept {
    const std::size_t top = state.getAbsoluteTop();
    if (top == 0) {
        return;
    }
    state.getStack()[top - 1] = Lua::Value();
    state.setAbsoluteTop(top - 1);
}

void pushTransferValue(IsolateState& isolate, const TransferValue& value) {
    Lua::LuaState& state = *isolate.state;
    switch (value.kind()) {
    case TransferValueKind::nil:
        state.pushValue(Lua::Value());
        return;
    case TransferValueKind::boolean:
        state.pushBoolean(*value.booleanIf());
        return;
    case TransferValueKind::number:
        state.pushNumber(*value.numberIf());
        return;
    case TransferValueKind::string:
        state.pushString(isolate.context.strings().intern(*value.stringIf()));
        return;
    case TransferValueKind::integer:
        state.pushValue(Lua::Value(static_cast<Lua::LuaInteger>(*value.integerIf())));
        return;
    case TransferValueKind::tagged_scalar: {
        const TaggedScalar& scalar = *value.taggedScalarIf();
        state.pushValue(Lua::Value(Lua::TaggedScalar{Lua::TypeTag{scalar.type.id, scalar.type.version}, scalar.bits}));
        return;
    }
    case TransferValueKind::buffer:
        pushBuffer(state, *value.bufferIf());
        return;
    case TransferValueKind::array:
    case TransferValueKind::object:
        break;
    }

    Lua::GarbageCollector& gc = isolate.context.gc();
    Lua::Table* table = gc.createRoot<Lua::Table>();
    try {
        state.pushTable(table);
        if (const TransferValue::Array* array = value.arrayIf()) {
            for (std::size_t index = 0; index < array->size(); ++index) {
                pushTransferValue(isolate, (*array)[index]);
                table->setTrusted(Lua::Value(static_cast<Lua::LuaInteger>(index + 1)), state.top());
                discardTopTransferValue(state);
            }
        } else {
            const std::span<const std::string> keys = value.objectKeys();
            const std::span<const TransferValue> values = value.objectValues();
            for (std::size_t index = 0; index < keys.size(); ++index) {
                pushTransferValue(isolate, values[index]);
                table->setTrusted(Lua::Value(isolate.context.strings().intern(keys[index])), state.top());
                discardTopTransferValue(state);
            }
        }
    } catch (...) {
        gc.removeRoot(table);
        throw;
    }
    gc.removeRoot(table);
}

[[nodiscard]] StopReason publicStopReason(Lua::ExecutionStopReason reason) noexcept {
    switch (reason) {
    case Lua::ExecutionStopReason::None:
        return StopReason::none;
    case Lua::ExecutionStopReason::InstructionBudgetExceeded:
        return StopReason::instruction_limit;
    case Lua::ExecutionStopReason::NativeWorkBudgetExceeded:
        return StopReason::native_work_limit;
    case Lua::ExecutionStopReason::DeadlineExceeded:
        return StopReason::deadline;
    case Lua::ExecutionStopReason::Cancelled:
        return StopReason::cancelled;
    }
    return StopReason::runtime_fault;
}

[[nodiscard]] ContinuationTerminalKind continuationTerminalKind(Lua::ExecutionStopReason reason) noexcept {
    switch (reason) {
    case Lua::ExecutionStopReason::DeadlineExceeded:
        return ContinuationTerminalKind::timed_out;
    case Lua::ExecutionStopReason::Cancelled:
        return ContinuationTerminalKind::cancelled;
    case Lua::ExecutionStopReason::None:
    case Lua::ExecutionStopReason::InstructionBudgetExceeded:
    case Lua::ExecutionStopReason::NativeWorkBudgetExceeded:
        return ContinuationTerminalKind::failed;
    }
    return ContinuationTerminalKind::failed;
}

[[nodiscard]] ContinuationTerminalKind continuationTerminalKind(const Error& terminal) noexcept {
    switch (terminal.stopReason()) {
    case StopReason::cancelled:
        return ContinuationTerminalKind::cancelled;
    case StopReason::deadline:
        return ContinuationTerminalKind::timed_out;
    case StopReason::shutdown:
        return ContinuationTerminalKind::shutdown;
    case StopReason::generation_retired:
        return ContinuationTerminalKind::generation_retired;
    case StopReason::none:
    case StopReason::instruction_limit:
    case StopReason::native_work_limit:
    case StopReason::memory_limit:
    case StopReason::bundle_rejection:
    case StopReason::verifier_rejection:
    case StopReason::runtime_fault:
        return ContinuationTerminalKind::failed;
    case StopReason::completed:
    case StopReason::yielded:
        return ContinuationTerminalKind::none;
    }
    return ContinuationTerminalKind::failed;
}

[[nodiscard]] constexpr std::uint64_t saturatingAdd(std::uint64_t left, std::uint64_t right) noexcept {
    return right > std::numeric_limits<std::uint64_t>::max() - left ? std::numeric_limits<std::uint64_t>::max()
                                                                    : left + right;
}

[[nodiscard]] constexpr const char* hostResourceLimitMessage(HostResourceKind kind) noexcept {
    switch (kind) {
    case HostResourceKind::argument_bytes:
        return "Host boundary argument bytes limit exceeded";
    case HostResourceKind::result_bytes:
        return "Host boundary result bytes limit exceeded";
    case HostResourceKind::copy_bytes:
        return "Host boundary copy bytes limit exceeded";
    case HostResourceKind::conversion_bytes:
        return "Host boundary conversion bytes limit exceeded";
    case HostResourceKind::retained_bytes:
        return "Host boundary retained bytes limit exceeded";
    case HostResourceKind::effect_bytes:
        return "Host boundary Effect bytes limit exceeded";
    case HostResourceKind::diagnostic_bytes:
        return "Host boundary diagnostic bytes limit exceeded";
    }
    return "Host boundary unknown bytes limit exceeded";
}

class HostBoundaryMeter final : public HostCallMeter {
public:
    HostBoundaryMeter(const HostBoundaryLimits& limits, Lua::ExecutionPolicy& policy,
                      HostBoundaryMetricsSnapshot& metrics) noexcept
        : policy_(&policy), metrics_(&metrics) {
        snapshot_.limits = limits;
    }

    HostBoundaryMeter(const HostBoundaryLimits& limits, Lua::ExecutionPolicy& policy,
                      HostBoundaryMetricsSnapshot& metrics, const HostBoundarySnapshot& inherited,
                      HostBoundarySnapshot& liveBudget) noexcept
        : policy_(&policy), metrics_(&metrics), snapshot_(inherited), liveBudget_(&liveBudget) {
        snapshot_.limits = limits;
        publishBudget();
    }

    HostBoundaryMeter(const HostBoundaryMeter&) = delete;
    HostBoundaryMeter& operator=(const HostBoundaryMeter&) = delete;

    [[nodiscard]] Status charge(HostResourceKind kind, std::uint64_t units) noexcept override {
        std::uint64_t& consumed = consumedFor(kind);
        const std::uint64_t limit = limitFor(kind);
        if (units > limit - consumed) {
            snapshot_.rejectedCharges = saturatingAdd(snapshot_.rejectedCharges, 1);
            metrics_->rejectedCharges = saturatingAdd(metrics_->rejectedCharges, 1);
            publishBudget();
            return rejected(kind, limit, saturatingAdd(consumed, units));
        }
        consumed += units;
        std::uint64_t& cumulative = cumulativeFor(kind);
        cumulative = saturatingAdd(cumulative, units);
        publishBudget();
        return {};
    }

    [[nodiscard]] Status consumeNativeWork(std::uint64_t units) noexcept override {
        const Lua::ExecutionPolicySnapshot before = policy_->snapshot();
        const Lua::ExecutionStopReason reason = policy_->consumeNativeWork(units);
        const Lua::ExecutionPolicySnapshot after = policy_->snapshot();
        const std::uint64_t delta = after.consumedNativeWork >= before.consumedNativeWork
                                        ? after.consumedNativeWork - before.consumedNativeWork
                                        : 0;
        snapshot_.nativeWorkUnits = saturatingAdd(snapshot_.nativeWorkUnits, delta);
        metrics_->nativeWorkUnits = saturatingAdd(metrics_->nativeWorkUnits, delta);
        publishBudget();
        if (reason == Lua::ExecutionStopReason::None) {
            return {};
        }
        try {
            std::optional<BudgetSnapshot> budget;
            if (after.initialNativeWork != Lua::ExecutionPolicy::UnlimitedNativeWork) {
                budget = BudgetSnapshot{after.initialNativeWork, after.consumedNativeWork};
            }
            return std::unexpected(Error(ErrorCode::resource_limit, ErrorPhase::execution,
                                         "Host boundary native work stopped", publicStopReason(reason), {}, {}, {},
                                         budget));
        } catch (...) {
            return std::unexpected(
                Error(ErrorCode::resource_limit, ErrorPhase::execution, {}, publicStopReason(reason)));
        }
    }

    [[nodiscard]] Status suspend(HostSuspend suspension) noexcept override {
        if (suspension_) {
            try {
                return std::unexpected(makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                                                 "Host invocation attempted more than one suspension"));
            } catch (...) {
                return std::unexpected(Error(ErrorCode::invalid_state, ErrorPhase::execution, {}));
            }
        }
        if (auto status = charge(HostResourceKind::retained_bytes, suspension.retainedBytes); !status) {
            return status;
        }
        suspension_.emplace(std::move(suspension));
        return {};
    }

    [[nodiscard]] HostBoundarySnapshot snapshot() const noexcept override {
        return snapshot_;
    }

    [[nodiscard]] HostSuspend* suspension() noexcept {
        return suspension_ ? &*suspension_ : nullptr;
    }

    void finish(HostBoundarySnapshot& destination, bool completed) noexcept {
        if (finished_) {
            return;
        }
        finished_ = true;
        destination = snapshot_;
        if (completed) {
            metrics_->completedInvocations = saturatingAdd(metrics_->completedInvocations, 1);
        }
    }

private:
    void publishBudget() noexcept {
        if (liveBudget_ != nullptr) {
            *liveBudget_ = snapshot_;
        }
    }

    [[nodiscard]] std::uint64_t limitFor(HostResourceKind kind) const noexcept {
        switch (kind) {
        case HostResourceKind::argument_bytes:
            return snapshot_.limits.argumentBytes;
        case HostResourceKind::result_bytes:
            return snapshot_.limits.resultBytes;
        case HostResourceKind::copy_bytes:
            return snapshot_.limits.copyBytes;
        case HostResourceKind::conversion_bytes:
            return snapshot_.limits.conversionBytes;
        case HostResourceKind::retained_bytes:
            return snapshot_.limits.retainedBytes;
        case HostResourceKind::effect_bytes:
            return snapshot_.limits.effectBytes;
        case HostResourceKind::diagnostic_bytes:
            return snapshot_.limits.diagnosticBytes;
        }
        return 0;
    }

    [[nodiscard]] std::uint64_t& consumedFor(HostResourceKind kind) noexcept {
        switch (kind) {
        case HostResourceKind::argument_bytes:
            return snapshot_.argumentBytes;
        case HostResourceKind::result_bytes:
            return snapshot_.resultBytes;
        case HostResourceKind::copy_bytes:
            return snapshot_.copyBytes;
        case HostResourceKind::conversion_bytes:
            return snapshot_.conversionBytes;
        case HostResourceKind::retained_bytes:
            return snapshot_.retainedBytes;
        case HostResourceKind::effect_bytes:
            return snapshot_.effectBytes;
        case HostResourceKind::diagnostic_bytes:
            return snapshot_.diagnosticBytes;
        }
        return snapshot_.diagnosticBytes;
    }

    [[nodiscard]] std::uint64_t& cumulativeFor(HostResourceKind kind) noexcept {
        switch (kind) {
        case HostResourceKind::argument_bytes:
            return metrics_->argumentBytes;
        case HostResourceKind::result_bytes:
            return metrics_->resultBytes;
        case HostResourceKind::copy_bytes:
            return metrics_->copyBytes;
        case HostResourceKind::conversion_bytes:
            return metrics_->conversionBytes;
        case HostResourceKind::retained_bytes:
            return metrics_->retainedBytes;
        case HostResourceKind::effect_bytes:
            return metrics_->effectBytes;
        case HostResourceKind::diagnostic_bytes:
            return metrics_->diagnosticBytes;
        }
        return metrics_->diagnosticBytes;
    }

    [[nodiscard]] static Status rejected(HostResourceKind kind, std::uint64_t limit, std::uint64_t attempted) noexcept {
        try {
            return std::unexpected(Error(ErrorCode::resource_limit, ErrorPhase::execution,
                                         hostResourceLimitMessage(kind), StopReason::memory_limit, {}, {}, {},
                                         BudgetSnapshot{limit, attempted}));
        } catch (...) {
            return std::unexpected(
                Error(ErrorCode::resource_limit, ErrorPhase::execution, {}, StopReason::memory_limit));
        }
    }

    Lua::ExecutionPolicy* policy_;
    HostBoundaryMetricsSnapshot* metrics_;
    HostBoundarySnapshot snapshot_;
    HostBoundarySnapshot* liveBudget_ = nullptr;
    std::optional<HostSuspend> suspension_;
    bool finished_ = false;
};

class HostBoundaryScope final {
public:
    HostBoundaryScope(IsolateState& isolate, Lua::ExecutionPolicy& policy, const HostBoundaryLimits& limits) noexcept
        : isolate_(&isolate), meter_(limits, policy, isolate.hostMetrics), global_(&isolate.context.globalState()) {
        isolate_->hasLastHostBoundary = true;
        global_->setHostCallMeter(&meter_);
    }

    HostBoundaryScope(IsolateState& isolate, Lua::ExecutionPolicy& policy, const HostBoundaryLimits& limits,
                      HostBoundarySnapshot& inheritedBudget) noexcept
        : isolate_(&isolate), meter_(limits, policy, isolate.hostMetrics, inheritedBudget, inheritedBudget),
          global_(&isolate.context.globalState()) {
        isolate_->hasLastHostBoundary = true;
        global_->setHostCallMeter(&meter_);
    }

    HostBoundaryScope(const HostBoundaryScope&) = delete;
    HostBoundaryScope& operator=(const HostBoundaryScope&) = delete;

    ~HostBoundaryScope() {
        global_->setHostCallMeter(nullptr);
        meter_.finish(isolate_->lastHostBoundary, completed_);
    }

    [[nodiscard]] HostBoundaryMeter& meter() noexcept {
        return meter_;
    }

    void markCompleted() noexcept {
        completed_ = true;
    }

private:
    IsolateState* isolate_;
    HostBoundaryMeter meter_;
    Lua::GlobalState* global_;
    bool completed_ = false;
};

[[nodiscard]] Status chargeHostCrossing(HostCallMeter& meter, HostResourceKind primary,
                                        HostValueMeasure measure) noexcept {
    if (auto status = meter.charge(primary, measure.valueBytes); !status) {
        return status;
    }
    if (auto status = meter.charge(HostResourceKind::copy_bytes, measure.payloadBytes); !status) {
        return status;
    }
    return meter.charge(HostResourceKind::conversion_bytes, measure.valueBytes);
}

[[nodiscard]] HostValueMeasure measureLuaHostValue(const Lua::Value& value) noexcept {
    if (value.isNil()) {
        return measureHostValue(ValueKind::nil);
    }
    if (value.isBoolean()) {
        return measureHostValue(ValueKind::boolean);
    }
    if (value.isNumber()) {
        return measureHostValue(ValueKind::number);
    }
    if (value.isInteger()) {
        return measureHostValue(ValueKind::integer);
    }
    if (value.isTaggedScalar()) {
        return measureHostValue(ValueKind::tagged_scalar);
    }
    if (value.isString() && value.asString() != nullptr) {
        return measureHostValue(ValueKind::string, static_cast<std::uint64_t>(value.asString()->view().size()));
    }
    if (value.isUserdata() && Lua::isBuffer(value.asUserdata())) {
        return measureHostValue(ValueKind::buffer,
                                static_cast<std::uint64_t>(Lua::bufferBytes(*value.asUserdata()).size()));
    }
    if (value.isUserdata() && Lua::isHostObjectHandle(value.asUserdata())) {
        return measureHostValue(ValueKind::object_handle);
    }
    return {0, 0};
}

[[nodiscard]] ExecutionSnapshot publicExecutionSnapshot(const Lua::ExecutionPolicySnapshot& snapshot) noexcept {
    return ExecutionSnapshot{
        snapshot.initialInstructions,      snapshot.remainingInstructions,
        snapshot.consumedInstructions,     snapshot.initialNativeWork,
        snapshot.remainingNativeWork,      snapshot.consumedNativeWork,
        snapshot.consumedGcWork,           snapshot.reachedSafepoints,
        snapshot.nativeWorkSafepoints,     snapshot.gcAssistSafepoints,
        snapshot.debugInterruptSafepoints, snapshot.observerNotifications,
        snapshot.deadlineConfigured,       snapshot.cancellationRequested,
        snapshot.debugInterruptRequested,  publicStopReason(snapshot.stopReason),
    };
}

[[nodiscard]] SafepointKind publicSafepointKind(Lua::ExecutionSafepointKind kind) noexcept {
    switch (kind) {
    case Lua::ExecutionSafepointKind::Instruction:
        return SafepointKind::instruction;
    case Lua::ExecutionSafepointKind::NativeWork:
        return SafepointKind::native_work;
    case Lua::ExecutionSafepointKind::GcAssist:
        return SafepointKind::gc_assist;
    case Lua::ExecutionSafepointKind::DebugInterrupt:
        return SafepointKind::debug_interrupt;
    case Lua::ExecutionSafepointKind::Poll:
        return SafepointKind::instruction;
    }
    return SafepointKind::instruction;
}

[[nodiscard]] GcWorkSnapshot publicGcWorkSnapshot(const Lua::GCWorkStatistics& snapshot) noexcept {
    return GcWorkSnapshot{snapshot.totalWorkUnits,     snapshot.markWorkUnits,   snapshot.sweepWorkUnits,
                          snapshot.finalizerWorkUnits, snapshot.completedCycles, snapshot.collectedObjects};
}

[[nodiscard]] Lua::ExecutionPolicy::Limits internalExecutionLimits(const ExecutionLimits& limits) noexcept {
    Lua::ExecutionPolicy::Limits result;
    result.instructionBudget = limits.instructionBudget;
    result.nativeWorkBudget = limits.nativeWorkBudget;
    result.finalizerBudgetPerDrain = limits.finalizerBudgetPerDrain;
    result.deadline = limits.deadline;
    return result;
}

[[nodiscard]] Error executionStopError(const Lua::ExecutionPolicySnapshot& snapshot, std::string message) {
    const StopReason stopReason = publicStopReason(snapshot.stopReason);
    std::optional<BudgetSnapshot> budget;
    if (snapshot.stopReason == Lua::ExecutionStopReason::InstructionBudgetExceeded) {
        budget = BudgetSnapshot{snapshot.initialInstructions, snapshot.consumedInstructions};
    } else if (snapshot.stopReason == Lua::ExecutionStopReason::NativeWorkBudgetExceeded) {
        budget = BudgetSnapshot{snapshot.initialNativeWork, snapshot.consumedNativeWork};
    }
    return Error(ErrorCode::resource_limit, ErrorPhase::execution, std::move(message), stopReason, {}, {}, {}, budget);
}

class ObserverCallbackScope final {
public:
    explicit ObserverCallbackScope(RuntimeControl& control) noexcept : control_(&control) {
        control_->observerCallbackActive = true;
    }

    ObserverCallbackScope(const ObserverCallbackScope&) = delete;
    ObserverCallbackScope& operator=(const ObserverCallbackScope&) = delete;

    ~ObserverCallbackScope() {
        control_->observerCallbackActive = false;
    }

private:
    RuntimeControl* control_;
};

} // namespace

class DebuggerState final {
public:
    struct Breakpoint {
        Breakpoint(std::string_view name, std::uint32_t number, std::pmr::memory_resource* resource)
            : source(name, resource), line(number) {}
        DebugString source;
        std::uint32_t line;
    };

    DebuggerState(const Lua::LuaAllocator& allocator, DebuggerConfig config,
                  const std::shared_ptr<RuntimeControl>& control, std::uint64_t identity,
                  std::uint32_t slot, std::uint32_t generation, DebugInterruptHandle interrupt)
        : allocator_(allocator), config_(config), control_(control), identity_(identity), slot_(slot),
          generation_(generation), interrupt_(std::move(interrupt)),
          memory_(std::allocate_shared<DebuggerMemoryResource>(
              Lua::LuaSnapshotStdAllocator<DebuggerMemoryResource>(&allocator_), allocator_)),
          breakpoints_(memory_.get()) {}

    [[nodiscard]] Status checkOwner() const {
        auto control = control_.lock();
        if (!control) return std::unexpected(staleIsolateError());
        if (std::this_thread::get_id() != control->owner) return std::unexpected(wrongThreadError());
        if (control->runtime == nullptr || control->runtime->stopped ||
            findIsolate(*control->runtime, identity_, slot_, generation_) == nullptr)
            return std::unexpected(staleIsolateError());
        return {};
    }
    [[nodiscard]] Status replaceBreakpoints(std::string_view source, std::span<const std::uint32_t> lines) {
        if (auto status = checkOwner(); !status) return status;
        if (source.empty() || source.size() > config_.maxSourceBytes)
            return std::unexpected(makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                             "Debugger source is empty or exceeds the source byte limit"));
        for (auto line : lines) if (line == 0)
            return std::unexpected(makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                             "Debugger breakpoint lines must be positive"));
        auto normalized = normalizedDebugSource(source, memory_.get());
        DebugVector<Breakpoint> replacement(memory_.get());
        const auto retained = std::ranges::count_if(breakpoints_, [&](const auto& item) { return item.source != normalized; });
        if (lines.size() > config_.maxBreakpoints - static_cast<std::size_t>(retained))
            return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                             "Debugger breakpoint count limit exceeded"));
        replacement.reserve(static_cast<std::size_t>(retained) + lines.size());
        for (const auto& item : breakpoints_) if (item.source != normalized)
            replacement.emplace_back(item.source, item.line, memory_.get());
        for (auto line : lines) {
            if (std::ranges::none_of(replacement, [&](const auto& item) { return item.source == normalized && item.line == line; }))
                replacement.emplace_back(normalized, line, memory_.get());
        }
        breakpoints_.swap(replacement);
        return {};
    }
    [[nodiscard]] Status setHandler(Debugger::PauseHandler handler) {
        if (auto status = checkOwner(); !status) return status;
        if (handlerActive_)
            return std::unexpected(makeError(ErrorCode::invalid_state, ErrorPhase::configuration,
                                             "Debugger cannot replace its handler while that handler is running"));
        handler_ = std::move(handler);
        return {};
    }
    void requestPause() noexcept {
        interrupt_.requestInterrupt();
    }
    [[nodiscard]] Status begin(IsolateState& isolate, RuntimeControl& control) {
        if (auto status = checkOwner(); !status) return status;
        auto owner = control_.lock();
        auto* slot = findIsolate(*control.runtime, identity_, slot_, generation_);
        if (owner.get() != &control || slot == nullptr || slot->state.get() != &isolate)
            return std::unexpected(makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                             "Debugger belongs to another Isolate"));
        if (active_ || !handler_)
            return std::unexpected(makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                                             "Debugger is already executing or has no pause handler"));
        active_ = true;
        entryPending_ = config_.stopOnEntry;
        suppressNextInstruction_ = false;
        action_ = DebugResumeAction::continue_execution;
        previous_ = {};
        return {};
    }
    void end() noexcept { active_ = false; }
    [[nodiscard]] Result<SafepointAction> onSafepoint(Lua::LuaState& main, Lua::ExecutionSafepointKind kind) {
        if (kind == Lua::ExecutionSafepointKind::DebugInterrupt) pausePending_ = true;
        const auto location = currentDebugLocation(main);
        if (location.proto == nullptr) return SafepointAction::continue_execution;
        const bool instruction = kind == Lua::ExecutionSafepointKind::Instruction;
        const bool changed = previous_.state != location.state || previous_.frame != location.frame ||
                             previous_.proto != location.proto || previous_.line != location.line ||
                             location.pc <= previous_.pc;
        std::optional<DebugStopReason> reason;
        if (pausePending_) { reason = DebugStopReason::pause; pausePending_ = false; }
        else if (instruction && entryPending_) reason = DebugStopReason::entry;
        else if (instruction && changed) {
            bool breakpoint = false;
            if (location.line > 0 && location.proto->getSource() != nullptr && !breakpoints_.empty()) {
                const auto source = normalizedDebugSource(location.proto->getSource()->view(), memory_.get());
                breakpoint = std::ranges::any_of(breakpoints_, [&](const auto& item) {
                    return item.line == static_cast<std::uint32_t>(location.line) && item.source == source;
                });
            }
            if (breakpoint) reason = DebugStopReason::breakpoint;
            else if (action_ == DebugResumeAction::step_in ||
                     (action_ == DebugResumeAction::step_over && location.state == origin_.state && location.frame <= origin_.frame) ||
                     (action_ == DebugResumeAction::step_out && location.state == origin_.state && location.frame < origin_.frame))
                reason = DebugStopReason::step;
        }
        if (instruction) previous_ = location;
        if (!reason) return SafepointAction::continue_execution;
        entryPending_ = false;
        DebugSnapshotBuilder builder(allocator_, config_);
        struct HandlerScope {
            bool& active;
            explicit HandlerScope(bool& value) : active(value) { active = true; }
            ~HandlerScope() { active = false; }
        } handlerScope(handlerActive_);
        auto response = handler_(DebugPause{*reason, builder.capture(main)});
        if (!response) return std::unexpected(std::move(response).error());
        action_ = *response;
        origin_ = location;
        previous_ = location;
        // Do not stop twice at the same instruction after an interrupt callback returns.
        suppressNextInstruction_ = !instruction;
        return action_ == DebugResumeAction::cancel_execution ? SafepointAction::cancel_execution
                                                             : SafepointAction::continue_execution;
    }
    [[nodiscard]] Result<SafepointAction> notify(Lua::LuaState& main, Lua::ExecutionSafepointKind kind) {
        if (suppressNextInstruction_ && kind == Lua::ExecutionSafepointKind::Instruction) {
            suppressNextInstruction_ = false;
            const auto location = currentDebugLocation(main);
            if (location.state == previous_.state && location.frame == previous_.frame &&
                location.proto == previous_.proto && location.pc == previous_.pc)
                return SafepointAction::continue_execution;
        }
        return onSafepoint(main, kind);
    }

private:
    Lua::LuaAllocator allocator_;
    DebuggerConfig config_;
    std::weak_ptr<RuntimeControl> control_;
    std::uint64_t identity_;
    std::uint32_t slot_, generation_;
    DebugInterruptHandle interrupt_;
    std::shared_ptr<DebuggerMemoryResource> memory_;
    DebugVector<Breakpoint> breakpoints_;
    Debugger::PauseHandler handler_;
    bool pausePending_ = false;
    bool active_ = false;
    bool handlerActive_ = false;
    bool entryPending_ = false;
    bool suppressNextInstruction_ = false;
    DebugResumeAction action_ = DebugResumeAction::continue_execution;
    DebugLocation previous_, origin_;
};

class DebuggerAccess final {
public:
    [[nodiscard]] static std::shared_ptr<DebuggerState> state(Debugger* debugger) noexcept {
        return debugger != nullptr ? debugger->state_ : nullptr;
    }
};

namespace {

class PublicExecutionObserver final : public Lua::ExecutionSafepointObserver {
public:
    PublicExecutionObserver(RuntimeControl& control, ExecutionObserver& observer,
                            Lua::LuaState* state = nullptr, std::shared_ptr<DebuggerState> debugger = {},
                            std::uint64_t observerInterval = 1024) noexcept
        : control_(&control), observer_(&observer), state_(state), debugger_(std::move(debugger)),
          observerInterval_(observerInterval) {}

    [[nodiscard]] Lua::ExecutionSafepointAction
    onSafepoint(Lua::ExecutionSafepointKind kind, Lua::u64 workUnits,
                const Lua::ExecutionPolicySnapshot& snapshot) noexcept override {
        Result<SafepointAction> result = SafepointAction::continue_execution;
        try {
            ObserverCallbackScope scope(*control_);
            if (debugger_) result = debugger_->notify(*state_, kind);
            if (result && *result == SafepointAction::continue_execution && *observer_ &&
                (!debugger_ || kind != Lua::ExecutionSafepointKind::Instruction ||
                 snapshot.consumedInstructions % observerInterval_ == 0))
                result = ExecutionObserverAccess::notify(
                    *observer_, Safepoint{publicSafepointKind(kind), workUnits, publicExecutionSnapshot(snapshot)});
            if (!result) {
                error_.emplace(std::move(result.error()));
                return Lua::ExecutionSafepointAction::CancelExecution;
            }
        } catch (const std::bad_alloc&) {
            failure_ = Failure::Allocation;
            return Lua::ExecutionSafepointAction::CancelExecution;
        } catch (const std::exception&) {
            failure_ = Failure::StandardException;
            return Lua::ExecutionSafepointAction::CancelExecution;
        } catch (...) {
            failure_ = Failure::NonStandardException;
            return Lua::ExecutionSafepointAction::CancelExecution;
        }
        return *result == SafepointAction::cancel_execution ? Lua::ExecutionSafepointAction::CancelExecution
                                                            : Lua::ExecutionSafepointAction::ContinueExecution;
    }

    [[nodiscard]] std::optional<Error> takeError() {
        if (error_) {
            return std::exchange(error_, std::nullopt);
        }
        switch (failure_) {
        case Failure::None:
            return std::nullopt;
        case Failure::Allocation:
            return makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                             "Luax observer callback allocation failed", StopReason::memory_limit);
        case Failure::StandardException:
            return makeError(ErrorCode::internal_error, ErrorPhase::execution,
                             "Luax observer callback threw an exception", StopReason::runtime_fault);
        case Failure::NonStandardException:
            return makeError(ErrorCode::internal_error, ErrorPhase::execution,
                             "Luax observer callback threw a non-standard exception", StopReason::runtime_fault);
        }
        return std::nullopt;
    }

private:
    enum class Failure : std::uint8_t {
        None,
        Allocation,
        StandardException,
        NonStandardException,
    };

    RuntimeControl* control_;
    ExecutionObserver* observer_;
    Lua::LuaState* state_;
    std::shared_ptr<DebuggerState> debugger_;
    std::uint64_t observerInterval_;
    std::optional<Error> error_;
    Failure failure_ = Failure::None;
};

[[nodiscard]] Error attachRuntimeDiagnostics(Error error, const Lua::LuaState& state, std::size_t limit) noexcept {
    try {
        const auto& snapshot = state.lastDiagnosticSnapshot();
        std::string message = error.message().substr(0, limit);
        std::size_t remaining = limit - message.size();
        bool truncated = snapshot.truncated || error.diagnosticsTruncated() || message.size() < error.message().size();
        std::vector<DiagnosticFrame> frames;
        for (std::size_t i = 0; i < snapshot.size; ++i) {
            const auto& frame = snapshot.frames[i];
            const auto bytes = frame.sourceSize + frame.functionSize + sizeof(frame.line);
            if (bytes > remaining) {
                truncated = true;
                break;
            }
            frames.push_back({std::string(frame.sourceView()), frame.line, std::string(frame.functionView())});
            remaining -= bytes;
        }
        return Error(error.code(), error.phase(), std::move(message), error.stopReason(), error.module(),
                     error.location(), error.cause(), error.budget(), std::move(frames), truncated);
    } catch (...) {
        error.markDiagnosticsTruncated();
        return error;
    }
}

/** A fresh stack-owned service window for every call, dispatch, or resume. */
class StandardServiceExecution final : public Lua::StandardServiceAccess {
public:
    StandardServiceExecution(IsolateState& isolate, RuntimeControl& control, HostBoundaryMeter& meter,
                             std::uint32_t slot, std::uint32_t generation, std::size_t diagnosticLimit)
        : isolate_(isolate), control_(control), meter_(meter), slot_(slot), generation_(generation),
          diagnosticLimit_(diagnosticLimit) {
        ModuleSlot* module = findModule(isolate_, slot_, generation_);
        if (module == nullptr)
            throw Lua::HostCallError(staleModuleError());
        module->executionStarted = true;
        previous_ = isolate_.context.globalState().getStandardServiceAccess();
        isolate_.context.globalState().setStandardServiceAccess(this);
    }
    ~StandardServiceExecution() override {
        isolate_.context.globalState().setStandardServiceAccess(previous_);
    }
    [[nodiscard]] Lua::LuaInteger nowMilliseconds(const Lua::Table* environment) override {
        ModuleSlot& module = owningModule(environment);
        if (!module.services.clock)
            throw Lua::RuntimeError("time.now_ms: clock service is not granted");
        check(meter_.consumeNativeWork(1));
        if (!clockRead_) {
            check(meter_.charge(HostResourceKind::result_bytes, 9));
            clockRead_ = true;
            try {
                RuntimeCallbackScope scope(control_);
                clock_ = module.services.clock->nowMilliseconds();
                if (!clock_) {
                    const Error& source = clock_.error();
                    const bool truncated = source.message().size() > diagnosticLimit_ || !source.module().empty() ||
                                           source.location().has_value() || source.cause() ||
                                           !source.stackFrames().empty() || source.diagnosticsTruncated();
                    clock_ = std::unexpected(Error(source.code(), ErrorPhase::execution,
                                                   source.message().substr(0, diagnosticLimit_), source.stopReason(),
                                                   {}, {}, {}, source.budget(), {}, truncated));
                }
            } catch (const std::bad_alloc&) {
                clock_ = std::unexpected(
                    Error(ErrorCode::resource_limit, ErrorPhase::execution, {}, StopReason::memory_limit));
            } catch (...) {
                clock_ = std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                   "Clock provider threw an exception", StopReason::runtime_fault));
            }
        }
        if (!clock_) {
            check(meter_.charge(HostResourceKind::diagnostic_bytes, clock_.error().message().size()));
            throw Lua::HostCallError(clock_.error());
        }
        return *clock_;
    }
    void emitLog(const Lua::Table* environment, LogLevel level, Lua::StrView event,
                 std::span<const Lua::Value> fields) override {
        ModuleSlot& module = owningModule(environment);
        if (!module.services.log)
            throw Lua::RuntimeError("log: log service is not granted");
        // Fixed logical sizes are independent of STL layout and platform ABI.
        std::uint64_t bytes = saturatingAdd(16, event.size());
        for (const Lua::Value& value : fields) {
            bytes = saturatingAdd(bytes, value.isString() ? value.asString()->view().size() : 9);
        }
        bytes = saturatingAdd(bytes, (fields.size() / 2) * 16);
        if (bytes > diagnosticLimit_)
            throw Lua::RuntimeError("log: diagnostic record byte limit exceeded");
        check(meter_.consumeNativeWork(bytes + 1));
        check(meter_.charge(HostResourceKind::diagnostic_bytes, bytes));
        check(meter_.charge(HostResourceKind::copy_bytes, bytes));
        LogRecord record;
        record.level = level;
        record.moduleSlot = slot_;
        record.moduleGeneration = generation_;
        record.event = std::string(event);
        record.fields.reserve(fields.size() / 2);
        for (std::size_t i = 0; i < fields.size(); i += 2) {
            const Lua::Value& v = fields[i + 1];
            LogField field{std::string(fields[i].asString()->view()), false};
            if (v.isBoolean())
                field.value = v.asBoolean();
            else if (v.isInteger())
                field.value = v.asInteger();
            else if (v.isNumber())
                field.value = v.asNumber();
            else
                field.value = std::string(v.asString()->view());
            record.fields.push_back(std::move(field));
        }
        std::sort(record.fields.begin(), record.fields.end(), [&](const LogField& a, const LogField& b) {
            check(meter_.consumeNativeWork(std::min(a.key.size(), b.key.size()) + 1));
            return a.key < b.key;
        });
        bool accepted = false;
        try {
            RuntimeCallbackScope scope(control_);
            accepted = module.services.log->tryEmit(std::move(record));
        } catch (const std::bad_alloc&) {
            throw;
        } catch (...) {
            throw Lua::HostCallError(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                               "Log sink threw an exception", StopReason::runtime_fault));
        }
        incrementSaturating(accepted ? isolate_.hostMetrics.logRecordsAccepted
                                     : isolate_.hostMetrics.logRecordsDropped);
    }

private:
    static void check(Status status) {
        if (!status)
            throw Lua::HostCallError(std::move(status).error());
    }
    ModuleSlot& owningModule(const Lua::Table* environment) {
        ModuleSlot* module = findModule(isolate_, slot_, generation_);
        if (module == nullptr || module->environment != environment)
            throw Lua::RuntimeError("Standard service call crosses its owning module boundary");
        return *module;
    }
    IsolateState& isolate_;
    RuntimeControl& control_;
    HostBoundaryMeter& meter_;
    std::uint32_t slot_, generation_;
    std::size_t diagnosticLimit_;
    Lua::StandardServiceAccess* previous_ = nullptr;
    bool clockRead_ = false;
    Result<std::int64_t> clock_ = std::unexpected(Error(ErrorCode::internal_error, ErrorPhase::execution, {}));
};

class ExecutionPolicyScope final {
public:
    ExecutionPolicyScope(Lua::ExecutionPolicy& policy, Lua::GarbageCollector& gc, const ExecutionLimits& limits,
                         Lua::ExecutionSafepointObserver* observer, std::uint64_t observerInterval,
                         const Lua::ExecutionContinuationControl* continuationControl = nullptr) noexcept
        : policy_(&policy), gc_(&gc) {
        if (continuationControl != nullptr) {
            policy_->configureContinuation(*continuationControl);
        } else {
            policy_->configure(internalExecutionLimits(limits));
        }
        policy_->setSafepointObserver(observer, observerInterval);
        policy_->beginGcWorkWindow(gc_->getWorkStatistics().totalWorkUnits);
    }

    ExecutionPolicyScope(const ExecutionPolicyScope&) = delete;
    ExecutionPolicyScope& operator=(const ExecutionPolicyScope&) = delete;

    ~ExecutionPolicyScope() {
        finish();
        policy_->clearSafepointObserver();
    }

    void finish() noexcept {
        if (!active_) {
            return;
        }
        active_ = false;
        [[maybe_unused]] const Lua::ExecutionStopReason stop =
            policy_->finishGcWorkWindow(gc_->getWorkStatistics().totalWorkUnits);
    }

private:
    Lua::ExecutionPolicy* policy_;
    Lua::GarbageCollector* gc_;
    bool active_ = true;
};

[[nodiscard]] Result<ExecutionStep> executeFunction(IsolateState& isolate, Lua::Function* function,
                                                    std::uint32_t moduleSlot, std::uint32_t moduleGeneration,
                                                    const std::shared_ptr<MemoryBudgetLedger>& moduleMemory,
                                                    std::span<const ValueView> arguments, ExecutionOptions& options,
                                                    RuntimeControl& control, const RuntimeConfig& config) {
    if (options.observer && options.observerInterval == 0) {
        return std::unexpected(makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                         "Luax observer interval must be greater than zero"));
    }
    if (options.debugger != nullptr && config.mode != RuntimeMode::development)
        return std::unexpected(makeError(ErrorCode::invalid_state, ErrorPhase::configuration,
                                         "Interactive debugging requires a trusted development Runtime"));
    auto debugger = DebuggerAccess::state(options.debugger);
    if (options.debugger != nullptr && debugger == nullptr)
        return std::unexpected(makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                         "Debugger handle has been moved or closed"));
    if (debugger) {
        if (auto status = debugger->begin(isolate, control); !status) return std::unexpected(std::move(status).error());
    }
    struct DebuggerTurnScope {
        std::shared_ptr<DebuggerState> state;
        ~DebuggerTurnScope() { if (state) state->end(); }
    } debuggerTurn{debugger};
    PublicExecutionObserver observer(control, options.observer, isolate.state.get(), debugger, options.observerInterval);
    Lua::ExecutionPolicy& policy = isolate.context.executionPolicy();
    ExecutionPolicyScope policyScope(policy, isolate.context.gc(), options.limits,
                                     options.observer || debugger ? &observer : nullptr,
                                     debugger ? 1 : options.observerInterval);
    HostBoundaryScope hostScope(isolate, policy, config.hostBoundary);

    if (arguments.size() > config.maxArguments) {
        return std::unexpected(
            makeError(ErrorCode::resource_limit, ErrorPhase::execution, "Luax argument count limit exceeded"));
    }

    isolate.state->setTop(0);
    StackReset reset{isolate.state.get()};
    isolate.state->pushFunction(function);

    std::size_t argumentStringBytes = 0;
    std::size_t argumentBufferBytes = 0;
    for (const ValueView argument : arguments) {
        if (auto status =
                chargeHostCrossing(hostScope.meter(), HostResourceKind::argument_bytes, measureHostValue(argument));
            !status) {
            return std::unexpected(std::move(status).error());
        }
        switch (argument.kind()) {
        case ValueKind::nil:
            isolate.state->pushValue(Lua::Value());
            break;
        case ValueKind::boolean:
            isolate.state->pushBoolean(*argument.booleanIf());
            break;
        case ValueKind::number:
            isolate.state->pushNumber(*argument.numberIf());
            break;
        case ValueKind::integer:
            isolate.state->pushValue(Lua::Value(static_cast<Lua::LuaInteger>(*argument.integerIf())));
            break;
        case ValueKind::tagged_scalar: {
            const TaggedScalar& value = *argument.taggedScalarIf();
            const TaggedScalarType* registered = findRegisteredTaggedScalar(config, value.type);
            if (registered == nullptr || !fitsTaggedScalarWidth(*registered, value.bits)) {
                return std::unexpected(makeError(ErrorCode::invalid_argument, ErrorPhase::execution,
                                                 "Luax TaggedScalar argument type is unregistered or out of width"));
            }
            isolate.state->pushValue(
                Lua::Value(Lua::TaggedScalar{Lua::TypeTag{value.type.id, value.type.version}, value.bits}));
            break;
        }
        case ValueKind::string: {
            const std::string& value = *argument.stringIf();
            if (value.size() > config.maxArgumentStringBytes - argumentStringBytes) {
                return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax argument string budget exceeded", StopReason::memory_limit));
            }
            argumentStringBytes += value.size();
            isolate.state->pushString(isolate.context.strings().intern(value));
            break;
        }
        case ValueKind::buffer: {
            const Buffer& value = *argument.bufferIf();
            if (value.size() > config.maxArgumentBufferBytes - argumentBufferBytes) {
                return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax argument buffer budget exceeded", StopReason::memory_limit));
            }
            argumentBufferBytes += value.size();
            pushBuffer(*isolate.state, value);
            break;
        }
        case ValueKind::object_handle: {
            const ObjectHandle& value = *argument.objectHandleIf();
            if (!value.structurallyValid()) {
                return std::unexpected(makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                                 "Luax Host object argument is structurally invalid"));
            }
            pushObjectHandle(*isolate.state, value);
            break;
        }
        }
    }

    StandardServiceExecution services(isolate, control, hostScope.meter(), moduleSlot, moduleGeneration,
                                      config.maxDiagnosticBytes);
    const Lua::i32 callStatus = isolate.state->pcall(static_cast<Lua::i32>(arguments.size()), Lua::MULTRET, 0);
    policyScope.finish();
    if (std::optional<Error> observerError = observer.takeError()) {
        if (callStatus == Lua::LUA_YIELD) {
            Lua::VM::abortSuspendedCall(isolate.state.get());
        }
        return std::unexpected(std::move(*observerError));
    }
    if (callStatus == Lua::LUA_YIELD) {
        const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        if (execution.stopReason != Lua::ExecutionStopReason::None) {
            Lua::VM::abortSuspendedCall(isolate.state.get());
            return std::unexpected(executionStopError(execution, "Luax execution stopped while suspending"));
        }
        HostSuspend* suspension = hostScope.meter().suspension();
        if (suspension == nullptr) {
            Lua::VM::abortSuspendedCall(isolate.state.get());
            return std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                             "Luax VM yielded without a structured Host suspension"));
        }
        auto requestStats = validateRuntimeAwaitRequest(suspension->request, config);
        if (!requestStats) {
            Lua::VM::abortSuspendedCall(isolate.state.get());
            return std::unexpected(std::move(requestStats).error());
        }
        if (auto status = hostScope.meter().charge(HostResourceKind::retained_bytes, requestStats->logicalBytes);
            !status) {
            Lua::VM::abortSuspendedCall(isolate.state.get());
            return std::unexpected(std::move(status).error());
        }
        const std::uint64_t retainedBytes = saturatingAdd(suspension->retainedBytes, requestStats->logicalBytes);
        if (isolate.continuationPending() || isolate.nextContinuationGeneration == 0) {
            Lua::VM::abortSuspendedCall(isolate.state.get());
            return std::unexpected(makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                                             "Luax isolate already owns a suspended continuation"));
        }
        isolate.continuation.emplace(*isolate.state, isolate.nextContinuationGeneration, moduleSlot, moduleGeneration,
                                     retainedBytes, moduleMemory, isolate.lastInvocationMemory,
                                     policy.continuationControl(), hostScope.meter().snapshot(),
                                     isolate.continuationMetrics);
        reset.release();
        const ContinuationState& continuation = *isolate.continuation;
        return ExecutionStep{ExecutionSuspended{
            ContinuationAccess::make(isolate.runtimeIdentity, isolate.isolateSlot, isolate.isolateGeneration,
                                     continuation.moduleSlot, continuation.moduleGeneration,
                                     continuation.terminal.generation()),
            std::move(suspension->request),
            retainedBytes,
            hostScope.meter().snapshot(),
        }};
    }
    if (callStatus != Lua::LUA_OK) {
        if (std::optional<Error> hostError = isolate.state->takeLastHostError()) {
            return std::unexpected(
                attachRuntimeDiagnostics(std::move(*hostError), *isolate.state, config.maxDiagnosticBytes));
        }
        const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        if (execution.stopReason != Lua::ExecutionStopReason::None) {
            return std::unexpected(attachRuntimeDiagnostics(
                executionStopError(execution, runtimeErrorMessage(*isolate.state, config.maxDiagnosticBytes)),
                *isolate.state, config.maxDiagnosticBytes));
        }
        const StopReason stopReason =
            callStatus == Lua::LUA_ERRMEM ? StopReason::memory_limit : StopReason::runtime_fault;
        const ErrorCode code = callStatus == Lua::LUA_ERRMEM
                                   ? ErrorCode::resource_limit
                                   : errorCodeForRuntimeFault(isolate.state->getLastRuntimeFaultKind());
        if (callStatus == Lua::LUA_ERRMEM) {
            return std::unexpected(attachRuntimeDiagnostics(
                makeMemoryLimitError(ErrorPhase::execution,
                                     runtimeErrorMessage(*isolate.state, config.maxDiagnosticBytes),
                                     isolate.memory.get()),
                *isolate.state, config.maxDiagnosticBytes));
        }
        return std::unexpected(
            attachRuntimeDiagnostics(Error(code, ErrorPhase::execution,
                                           runtimeErrorMessage(*isolate.state, config.maxDiagnosticBytes), stopReason),
                                     *isolate.state, config.maxDiagnosticBytes));
    }

    if (const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        execution.stopReason != Lua::ExecutionStopReason::None) {
        return std::unexpected(executionStopError(execution, "Luax execution stopped at the final safepoint"));
    }

    const Lua::i32 resultCount = isolate.state->getTop();
    if (resultCount < 0 || static_cast<std::size_t>(resultCount) > config.maxResults) {
        return std::unexpected(
            makeError(ErrorCode::resource_limit, ErrorPhase::execution, "Luax result count limit exceeded"));
    }

    CallResult result;
    result.values.reserve(static_cast<std::size_t>(resultCount));
    std::size_t resultStringBytes = 0;
    std::size_t resultBufferBytes = 0;
    for (Lua::i32 index = 1; index <= resultCount; ++index) {
        if (auto status = chargeHostCrossing(hostScope.meter(), HostResourceKind::result_bytes,
                                             measureLuaHostValue(isolate.state->at(index)));
            !status) {
            return std::unexpected(std::move(status).error());
        }
        auto detached = detachValue(isolate.state->at(index), resultStringBytes, resultBufferBytes, config);
        if (!detached) {
            return std::unexpected(std::move(detached.error()));
        }
        result.values.push_back(std::move(*detached));
    }
    hostScope.markCompleted();
    result.hostBoundary = hostScope.meter().snapshot();
    return ExecutionStep{ExecutionCompleted{std::move(result)}};
}

[[nodiscard]] Result<ExecutionStep> resumeFunction(IsolateState& isolate, std::span<const TransferValue> values,
                                                   const RuntimeConfig& config, RuntimeControl& control) {
    ContinuationState* continuation = isolate.pendingContinuation();
    if (continuation == nullptr) {
        return std::unexpected(
            makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Luax continuation handle is stale"));
    }

    Lua::ExecutionPolicy& policy = isolate.context.executionPolicy();
    ExecutionPolicyScope policyScope(policy, isolate.context.gc(), ExecutionLimits{}, nullptr, 1024,
                                     &continuation->control);
    if (const Lua::ExecutionStopReason stop = policy.pollStop(); stop != Lua::ExecutionStopReason::None) {
        policyScope.finish();
        const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        isolate.releaseContinuation(continuationTerminalKind(stop));
        return std::unexpected(executionStopError(execution, "Luax continuation stopped while suspended"));
    }

    const Lua::CallInfo& suspendedCall = isolate.state->getCurrentCallInfo();
    Lua::Function* suspendedFunction = isolate.state->getStack().at(suspendedCall.func).asFunction();
    HostFunction* suspendedHost = suspendedFunction != nullptr ? suspendedFunction->getHostFunction() : nullptr;
    if (suspendedHost == nullptr) {
        isolate.releaseContinuation(ContinuationTerminalKind::failed);
        return std::unexpected(makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                                         "Luax continuation does not reference a suspended Host function"));
    }
    const HostFunctionLimits hostLimits = HostFunctionAccess::limits(*suspendedHost);
    const std::size_t maxResults = std::min(config.maxResults, hostLimits.maxResults);
    const std::size_t maxStringBytes = std::min(config.maxResultStringBytes, hostLimits.maxResultStringBytes);
    const std::size_t maxBufferBytes = std::min(config.maxResultBufferBytes, hostLimits.maxResultBufferBytes);
    if (values.size() > maxResults || values.size() > static_cast<std::size_t>(std::numeric_limits<Lua::i32>::max())) {
        return std::unexpected(
            makeError(ErrorCode::resource_limit, ErrorPhase::execution, "Luax resume value count limit exceeded"));
    }

    TransferValueLimits transferLimits = config.awaitRequests.transferValue;
    transferLimits.maxStringBytes = std::min<std::uint64_t>(transferLimits.maxStringBytes, maxStringBytes);
    transferLimits.maxBufferBytes = std::min<std::uint64_t>(transferLimits.maxBufferBytes, maxBufferBytes);
    auto transferStats = validateTransferValues(values, transferLimits);
    if (!transferStats) {
        return std::unexpected(std::move(transferStats).error());
    }
    for (const TransferValue& value : values) {
        if (auto status = validateTransferTaggedScalars(value, config); !status) {
            return std::unexpected(std::move(status).error());
        }
    }

    HostBoundaryScope hostScope(isolate, policy, config.hostBoundary, continuation->hostBoundary);

    struct ResumeArgumentReset {
        Lua::LuaState* state;
        std::size_t originalTop;
        bool active = true;

        void release() noexcept {
            active = false;
        }
        void restore() noexcept {
            if (!active) {
                return;
            }
            Lua::Stack& stack = state->getStack();
            const std::size_t currentTop = state->getAbsoluteTop();
            for (std::size_t slot = originalTop; slot < currentTop && slot < stack.size(); ++slot) {
                stack[slot] = Lua::Value();
            }
            state->setAbsoluteTop(originalTop);
            active = false;
        }

        ~ResumeArgumentReset() noexcept {
            restore();
        }
    } argumentReset{isolate.state.get(), isolate.state->getAbsoluteTop()};

    for (const auto [kind, units] : {std::pair{HostResourceKind::result_bytes, transferStats->logicalBytes},
                                     std::pair{HostResourceKind::copy_bytes,
                                               saturatingAdd(transferStats->stringBytes, transferStats->bufferBytes)},
                                     std::pair{HostResourceKind::conversion_bytes, transferStats->logicalBytes}}) {
        if (auto status = hostScope.meter().charge(kind, units); !status) {
            return std::unexpected(std::move(status).error());
        }
    }
    for (const TransferValue& value : values) {
        pushTransferValue(isolate, value);
    }

    if (const Lua::ExecutionStopReason stop = policy.pollStop(); stop != Lua::ExecutionStopReason::None) {
        argumentReset.restore();
        policyScope.finish();
        const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        isolate.releaseContinuation(continuationTerminalKind(stop));
        return std::unexpected(executionStopError(execution, "Luax continuation stopped before completion"));
    }

    if (!isolate.claimContinuation(ContinuationTerminalKind::completed)) {
        argumentReset.restore();
        return std::unexpected(makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                         "Luax continuation completion lost terminal arbitration"));
    }
    const std::uint32_t next = nextGeneration(continuation->terminal.generation());
    if (next == 0) {
        argumentReset.release();
        isolate.releaseContinuation(ContinuationTerminalKind::failed);
        isolate.nextContinuationGeneration = 0;
        return std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                         "Luax continuation generation space is exhausted"));
    }
    isolate.nextContinuationGeneration = next;
    argumentReset.release();

    StackReset reset{isolate.state.get()};
    struct ContinuationTurnReset final {
        IsolateState* isolate = nullptr;
        bool active = true;

        void release() noexcept {
            active = false;
        }
        ~ContinuationTurnReset() {
            if (active) {
                isolate->releaseContinuation(ContinuationTerminalKind::failed);
            }
        }
    } continuationReset{&isolate};
    StandardServiceExecution services(isolate, control, hostScope.meter(), continuation->moduleSlot,
                                      continuation->moduleGeneration, config.maxDiagnosticBytes);
    const Lua::i32 callStatus = isolate.state->resumePCall(static_cast<Lua::i32>(values.size()));
    policyScope.finish();
    if (callStatus == Lua::LUA_YIELD) {
        const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        if (execution.stopReason != Lua::ExecutionStopReason::None) {
            return std::unexpected(executionStopError(execution, "Luax execution stopped while resuspending"));
        }
        HostSuspend* suspension = hostScope.meter().suspension();
        if (suspension == nullptr) {
            return std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                             "Luax VM yielded without a structured Host suspension"));
        }
        auto requestStats = validateRuntimeAwaitRequest(suspension->request, config);
        if (!requestStats) {
            return std::unexpected(std::move(requestStats).error());
        }
        if (auto status = hostScope.meter().charge(HostResourceKind::retained_bytes, requestStats->logicalBytes);
            !status) {
            return std::unexpected(std::move(status).error());
        }
        const std::uint64_t retainedBytes = saturatingAdd(suspension->retainedBytes, requestStats->logicalBytes);
        continuation->control = policy.continuationControl();
        if (!isolate.refreshContinuationTurn(next, retainedBytes, isolate.state->getAbsoluteTop())) {
            return std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                             "Luax continuation could not begin its next suspended turn"));
        }
        continuationReset.release();
        reset.release();
        return ExecutionStep{ExecutionSuspended{
            ContinuationAccess::make(isolate.runtimeIdentity, isolate.isolateSlot, isolate.isolateGeneration,
                                     continuation->moduleSlot, continuation->moduleGeneration,
                                     continuation->terminal.generation()),
            std::move(suspension->request),
            retainedBytes,
            hostScope.meter().snapshot(),
        }};
    }
    if (callStatus != Lua::LUA_OK) {
        if (std::optional<Error> hostError = isolate.state->takeLastHostError()) {
            return std::unexpected(
                attachRuntimeDiagnostics(std::move(*hostError), *isolate.state, config.maxDiagnosticBytes));
        }
        const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        if (execution.stopReason != Lua::ExecutionStopReason::None) {
            return std::unexpected(attachRuntimeDiagnostics(
                executionStopError(execution, runtimeErrorMessage(*isolate.state, config.maxDiagnosticBytes)),
                *isolate.state, config.maxDiagnosticBytes));
        }
        if (callStatus == Lua::LUA_ERRMEM) {
            return std::unexpected(attachRuntimeDiagnostics(
                makeMemoryLimitError(ErrorPhase::execution,
                                     runtimeErrorMessage(*isolate.state, config.maxDiagnosticBytes),
                                     isolate.memory.get()),
                *isolate.state, config.maxDiagnosticBytes));
        }
        return std::unexpected(attachRuntimeDiagnostics(
            Error(errorCodeForRuntimeFault(isolate.state->getLastRuntimeFaultKind()), ErrorPhase::execution,
                  runtimeErrorMessage(*isolate.state, config.maxDiagnosticBytes), StopReason::runtime_fault),
            *isolate.state, config.maxDiagnosticBytes));
    }
    if (const Lua::ExecutionPolicySnapshot execution = policy.snapshot();
        execution.stopReason != Lua::ExecutionStopReason::None) {
        return std::unexpected(executionStopError(execution, "Luax execution stopped at the final safepoint"));
    }

    const Lua::i32 resultCount = isolate.state->getTop();
    if (resultCount < 0 || static_cast<std::size_t>(resultCount) > config.maxResults) {
        return std::unexpected(
            makeError(ErrorCode::resource_limit, ErrorPhase::execution, "Luax result count limit exceeded"));
    }
    CallResult result;
    result.values.reserve(static_cast<std::size_t>(resultCount));
    std::size_t stringBytes = 0;
    std::size_t bufferBytes = 0;
    for (Lua::i32 index = 1; index <= resultCount; ++index) {
        if (auto status = chargeHostCrossing(hostScope.meter(), HostResourceKind::result_bytes,
                                             measureLuaHostValue(isolate.state->at(index)));
            !status) {
            return std::unexpected(std::move(status).error());
        }
        auto detached = detachValue(isolate.state->at(index), stringBytes, bufferBytes, config);
        if (!detached) {
            return std::unexpected(std::move(detached.error()));
        }
        result.values.push_back(std::move(*detached));
    }
    hostScope.markCompleted();
    result.hostBoundary = hostScope.meter().snapshot();
    return ExecutionStep{ExecutionCompleted{std::move(result)}};
}

} // namespace

namespace {

class ByteIoCallbackScope final {
public:
    explicit ByteIoCallbackScope(RuntimeControl& control) noexcept : control_(&control) {
        control_->byteIoCallbackActive = true;
    }

    ByteIoCallbackScope(const ByteIoCallbackScope&) = delete;
    ByteIoCallbackScope& operator=(const ByteIoCallbackScope&) = delete;

    ~ByteIoCallbackScope() {
        control_->byteIoCallbackActive = false;
    }

private:
    RuntimeControl* control_;
};

class ScopedProtoRoot final {
public:
    ScopedProtoRoot(Lua::GarbageCollector& gc, Lua::Proto* proto) noexcept : gc_(&gc), proto_(proto) {}

    ScopedProtoRoot(const ScopedProtoRoot&) = delete;
    ScopedProtoRoot& operator=(const ScopedProtoRoot&) = delete;

    ~ScopedProtoRoot() {
        reset();
    }

    void reset() noexcept {
        if (proto_ != nullptr) {
            gc_->removeRoot(proto_);
            proto_ = nullptr;
        }
    }

private:
    Lua::GarbageCollector* gc_;
    Lua::Proto* proto_;
};

[[nodiscard]] Error remapByteIoError(const Error& error, ErrorPhase phase, std::string_view chunkName,
                                     std::string_view prefix, std::size_t diagnosticLimit) {
    return Error(error.code(), phase, boundedCallbackMessage(prefix, error.message(), diagnosticLimit),
                 error.stopReason(), boundedMessage(chunkName, diagnosticLimit));
}

[[nodiscard]] Result<Lua::LuaVector<std::byte>> collectProviderBytes(RuntimeControl& control, SourceProvider& provider,
                                                                     Lua::LuaAllocator& allocator, std::size_t maxBytes,
                                                                     std::size_t maxPieces, ErrorPhase phase,
                                                                     std::string_view chunkName, std::string_view label,
                                                                     std::size_t diagnosticLimit) {
    if (!provider) {
        return std::unexpected(
            makeError(ErrorCode::invalid_argument, phase, boundedCallbackMessage(label, " is empty", diagnosticLimit)));
    }

    Lua::LuaVector<std::byte> output{Lua::LuaStdAllocator<std::byte>(&allocator)};
    std::size_t pieces = 0;
    for (;;) {
        Result<SourceChunk> next = [&]() -> Result<SourceChunk> {
            try {
                ByteIoCallbackScope scope(control);
                return ByteIoAccess::read(provider);
            } catch (const std::bad_alloc&) {
                return std::unexpected(makeError(ErrorCode::resource_limit, phase,
                                                 boundedCallbackMessage(label, " allocation failed", diagnosticLimit),
                                                 StopReason::memory_limit));
            } catch (const std::exception& error) {
                return std::unexpected(makeError(
                    ErrorCode::internal_error, phase,
                    boundedCallbackMessage(std::string(label) + ": callback threw: ", error.what(), diagnosticLimit),
                    StopReason::runtime_fault));
            } catch (...) {
                return std::unexpected(makeError(
                    ErrorCode::internal_error, phase,
                    boundedCallbackMessage(label, ": callback threw a non-standard exception", diagnosticLimit),
                    StopReason::runtime_fault));
            }
        }();
        if (!next) {
            return std::unexpected(
                remapByteIoError(next.error(), phase, chunkName, std::string(label) + " failed: ", diagnosticLimit));
        }
        if (next->isEnd()) {
            return output;
        }
        if (pieces >= maxPieces) {
            return std::unexpected(makeError(ErrorCode::resource_limit, phase,
                                             boundedCallbackMessage(label, " piece limit exceeded", diagnosticLimit)));
        }
        ++pieces;
        const std::span<const std::byte> bytes = next->bytes();
        if (bytes.size() > maxBytes || output.size() > maxBytes - bytes.size()) {
            return std::unexpected(makeError(ErrorCode::resource_limit, phase,
                                             boundedCallbackMessage(label, " byte limit exceeded", diagnosticLimit),
                                             StopReason::memory_limit));
        }
        output.insert(output.end(), bytes.begin(), bytes.end());
    }
}

struct PendingModuleLoad {
    std::size_t slot = 0;
    bool append = false;
    std::shared_ptr<MemoryBudgetLedger> memory;
};

struct InstalledModule {
    std::uint32_t slot = 0;
    std::uint32_t generation = 0;
};

[[nodiscard]] Result<PendingModuleLoad> prepareModuleLoad(RuntimeImpl& runtime, IsolateState& isolate) {
    std::size_t slot = isolate.modules.size();
    for (std::size_t index = 0; index < isolate.modules.size(); ++index) {
        if (isolate.modules[index].initializer == nullptr && isolate.modules[index].generation != 0) {
            slot = index;
            break;
        }
    }
    const bool append = slot == isolate.modules.size();
    if (append && isolate.modules.size() >= runtime.config.maxModulesPerIsolate) {
        return std::unexpected(
            makeError(ErrorCode::resource_limit, ErrorPhase::loading, "Luax module capacity exceeded"));
    }
    return PendingModuleLoad{slot, append,
                             HierarchicalMemoryResource::makeLedger(MemoryScope::module, runtime.config.memory.module)};
}

[[nodiscard]] Result<InstalledModule> installBytecode(RuntimeImpl& runtime, IsolateState& isolate,
                                                      PendingModuleLoad& pending, std::span<const std::byte> input,
                                                      std::string_view chunkName) {
    Lua::ChunkReaderLimits readerLimits =
        Lua::ChunkReaderLimits::fromResourcePolicy(isolate.context.globalState().getResourcePolicy());
    readerLimits.maxInputBytes = runtime.config.maxBytecodeBytes;
    readerLimits.maxBufferBytes = runtime.config.maxBytecodeBytes;
    Lua::Proto* proto = Lua::readBinaryChunk(input, isolate.context.globalState(),
                                             isolate.context.globalState().getLanguageProfile(), readerLimits);
    ScopedProtoRoot protoRoot(isolate.context.gc(), proto);

    Lua::BytecodeVerifierLimits verifierLimits;
    verifierLimits.maxProtoDepth = readerLimits.maxProtoDepth;
    verifierLimits.maxProtoCount = readerLimits.maxProtoCount;
    verifierLimits.maxInstructionCount = readerLimits.maxInstructionCount;
    verifierLimits.maxConstantCount = readerLimits.maxConstantCount;
    verifierLimits.maxDebugEntries = readerLimits.maxDebugEntries;
    verifierLimits.maxStackSlots = readerLimits.maxStackSlots;
    verifierLimits.maxVerificationWork = readerLimits.maxVerificationWork;
    if (const auto verified = Lua::BytecodeVerifier::verify(*proto, verifierLimits); !verified) {
        return std::unexpected(Error(ErrorCode::bytecode_rejected, ErrorPhase::loading,
                                     boundedMessage(verified.error(), runtime.config.maxDiagnosticBytes),
                                     StopReason::verifier_rejection,
                                     boundedMessage(chunkName, runtime.config.maxDiagnosticBytes)));
    }

    Lua::Function* function = isolate.context.gc().createRoot<Lua::Function>(proto);
    protoRoot.reset();
    try {
        Lua::Table* environment = isolate.context.gc().create<Lua::Table>();
        function->setEnv(environment);
        Lua::installProductStandardLibraries(*isolate.state, *environment);
        for (Lua::u8 index = 0; index < proto->getNumUpvalues(); ++index) {
            function->addUpvalue(isolate.context.gc().create<Lua::Upvalue>(Lua::Value()));
        }

        if (pending.append) {
            isolate.modules.emplace_back(&isolate.context.allocator(), pending.memory);
        } else {
            isolate.modules[pending.slot].memory = pending.memory;
        }
        ModuleSlot& module = isolate.modules[pending.slot];
        module.initializer = function;
        module.environment = environment;
    } catch (...) {
        isolate.context.gc().removeRoot(function);
        throw;
    }

    return InstalledModule{static_cast<std::uint32_t>(pending.slot), isolate.modules[pending.slot].generation};
}

[[nodiscard]] Error productionInputRejected(ErrorPhase phase, std::string_view inputKind) {
    return makeError(ErrorCode::bundle_rejected, phase,
                     "Luax production Runtime accepts signed Bundle input, not " + std::string(inputKind),
                     StopReason::bundle_rejection);
}

[[nodiscard]] Error bundleRejected(std::string_view prefix, BundleManifestError error, std::string_view chunkName,
                                   std::size_t diagnosticLimit) {
    std::string detail;
    detail.reserve(prefix.size() + 1 + bundleManifestErrorCodeName(error.code).size() +
                   bundleManifestFieldName(error.field).size());
    detail.append(prefix);
    detail.append(bundleManifestErrorCodeName(error.code));
    detail.push_back(':');
    detail.append(bundleManifestFieldName(error.field));
    return Error(ErrorCode::bundle_rejected, ErrorPhase::loading, boundedMessage(detail, diagnosticLimit),
                 StopReason::bundle_rejection, boundedMessage(chunkName, diagnosticLimit));
}

[[nodiscard]] Status publishBinaryBytes(RuntimeControl& control, BinarySink& sink, std::span<const std::byte> bytes,
                                        std::string_view chunkName, std::size_t diagnosticLimit) {
    if (!sink) {
        return std::unexpected(
            makeError(ErrorCode::invalid_argument, ErrorPhase::loading, "Luax binary sink is empty"));
    }
    Status written = [&]() -> Status {
        try {
            ByteIoCallbackScope scope(control);
            return ByteIoAccess::write(sink, bytes);
        } catch (const std::bad_alloc&) {
            return std::unexpected(makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                             "Luax binary sink allocation failed", StopReason::memory_limit));
        } catch (const std::exception& error) {
            return std::unexpected(
                makeError(ErrorCode::internal_error, ErrorPhase::loading,
                          boundedCallbackMessage("Luax binary sink callback threw: ", error.what(), diagnosticLimit),
                          StopReason::runtime_fault));
        } catch (...) {
            return std::unexpected(makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                             "Luax binary sink callback threw a non-standard exception",
                                             StopReason::runtime_fault));
        }
    }();
    if (!written) {
        return std::unexpected(remapByteIoError(written.error(), ErrorPhase::loading, chunkName,
                                                "Luax binary sink failed: ", diagnosticLimit));
    }
    return {};
}

} // namespace

} // namespace luax::detail

namespace luax {

Debugger::~Debugger() = default;

Result<Debugger> Debugger::create(const Isolate& isolate, DebuggerConfig config) noexcept {
    try {
        if (!isolate.control_) return std::unexpected(detail::staleIsolateError());
        if (std::this_thread::get_id() != isolate.control_->owner) return std::unexpected(detail::wrongThreadError());
        if (isolate.control_->callbackActive()) return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::configuration));
        std::scoped_lock lock(isolate.control_->mutex);
        auto* runtime = isolate.control_->runtime;
        if (runtime == nullptr || runtime->stopped) return std::unexpected(detail::staleIsolateError());
        if (runtime->config.mode != RuntimeMode::development)
            return std::unexpected(detail::makeError(ErrorCode::invalid_state, ErrorPhase::configuration,
                                                     "Interactive debugging requires a trusted development Runtime"));
        auto* slot = detail::findIsolate(*runtime, isolate.runtimeIdentity_, isolate.slot_, isolate.generation_);
        if (slot == nullptr) return std::unexpected(detail::staleIsolateError());
        if (config.maxFrames == 0 || config.maxFrames > std::numeric_limits<std::uint32_t>::max() ||
            config.maxVariables > std::numeric_limits<std::uint32_t>::max() ||
            config.maxTableEntries > std::numeric_limits<std::uint32_t>::max() || config.maxSnapshotBytes == 0 ||
            config.maxStringBytes == 0 || config.maxSourceBytes == 0 || config.maxTableDepth > 64)
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                                     "Debugger limits are zero or exceed the supported range"));
        auto allocator = slot->state->context.allocator().inDomain(Lua::AllocationDomain::Debugger);
        DebugInterruptHandle interrupt(std::allocate_shared<detail::DebugInterruptRequest>(
            Lua::LuaSnapshotStdAllocator<detail::DebugInterruptRequest>(&allocator),
            slot->state->context.debugInterruptHandle()));
        return Debugger(std::allocate_shared<detail::DebuggerState>(
            Lua::LuaSnapshotStdAllocator<detail::DebuggerState>(&allocator), allocator, config, isolate.control_,
            isolate.runtimeIdentity_, isolate.slot_, isolate.generation_, std::move(interrupt)));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                                 "Debugger allocation failed", StopReason::memory_limit));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::configuration,
                                                 "Debugger creation failed"));
    }
}

Status Debugger::setBreakpoints(std::string_view source, std::span<const std::uint32_t> lines) noexcept {
    try {
        if (!state_) return std::unexpected(detail::staleIsolateError());
        return state_->replaceBreakpoints(source, lines);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                                 "Debugger breakpoint allocation failed", StopReason::memory_limit));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::configuration,
                                                 "Debugger breakpoint update failed"));
    }
}

Status Debugger::setPauseHandler(PauseHandler handler) noexcept {
    try {
        if (!state_) return std::unexpected(detail::staleIsolateError());
        return state_->setHandler(std::move(handler));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                                 "Debugger handler allocation failed", StopReason::memory_limit));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::configuration,
                                                 "Debugger handler update failed"));
    }
}

void Debugger::requestPause() const noexcept { if (state_) state_->requestPause(); }

Result<DebugValue> Debugger::evaluate(const DebugSnapshot& snapshot, std::uint32_t frameId,
                                    std::string_view expression) noexcept {
    try {
        const auto* memory = dynamic_cast<const detail::DebuggerMemoryResource*>(snapshot.memoryOwner.get());
        if (memory != nullptr && !memory->isOwnerThread()) return std::unexpected(detail::wrongThreadError());
        if (snapshot.memoryOwner == nullptr)
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::execution,
                                                     "Debugger snapshot has no memory owner"));
        for (const auto& frame : snapshot.frames) if (frame.id == frameId)
            return detail::DebugExpression(snapshot, frame, expression).evaluate();
        return std::unexpected(detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                                 "Debugger frame is absent from this snapshot"));
    } catch (const detail::DebugEvaluationError& error) {
        return std::unexpected(detail::makeError(error.code, ErrorPhase::execution, error.message));
    } catch (const detail::DebugSnapshotLimit&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Debugger evaluation exceeds the snapshot byte limit"));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Debugger evaluation allocation failed", StopReason::memory_limit));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Debugger evaluation failed"));
    }
}

void CancellationHandle::requestCancellation() const noexcept {
    if (request_) {
        request_->requestCancellation();
    }
}

CancellationHandle::operator bool() const noexcept {
    return request_ != nullptr && request_->valid();
}

void DebugInterruptHandle::requestInterrupt() const noexcept {
    if (request_) {
        request_->requestInterrupt();
    }
}

DebugInterruptHandle::operator bool() const noexcept {
    return request_ != nullptr && request_->valid();
}

Runtime::Runtime(RuntimeConfig config) {
    const std::uint64_t identity = detail::allocateRuntimeIdentity();
    if (identity == 0) {
        throw detail::RuntimeIdentityExhausted();
    }

    control_ = std::make_shared<detail::RuntimeControl>();
    control_->owner = std::this_thread::get_id();
    control_->identity = identity;
    impl_ = std::make_unique<detail::RuntimeImpl>(std::move(config), identity);
    control_->runtime = impl_.get();
}

Result<std::unique_ptr<Runtime>> Runtime::create(RuntimeConfig config) noexcept {
    const std::size_t diagnosticLimit =
        config.maxDiagnosticBytes == 0 ? detail::fallbackDiagnosticBytes : config.maxDiagnosticBytes;
    try {
        if (auto error = detail::validateConfig(config)) {
            return std::unexpected(std::move(*error));
        }
        return std::unique_ptr<Runtime>(new Runtime(std::move(config)));
    } catch (const detail::RuntimeIdentityExhausted& error) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::configuration,
                                                 "Luax runtime allocation failed", StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::configuration,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::configuration,
                                                 "Unknown Luax runtime construction failure",
                                                 StopReason::runtime_fault));
    }
}

Runtime::~Runtime() noexcept {
    if (!control_) {
        return;
    }
    if (std::this_thread::get_id() != control_->owner) {
        std::terminate();
    }
    if (control_->callbackActive()) {
        std::terminate();
    }

    {
        std::scoped_lock lock(control_->mutex);
        if (impl_) {
            impl_->shutdownNow();
        }
        control_->runtime = nullptr;
        impl_.reset();
    }
    control_.reset();
}

Result<Isolate> Runtime::createIsolate() noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    std::shared_ptr<detail::HierarchicalMemoryResource> pendingMemory;
    try {
        if (!control_ || std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        if (!impl_ || control_->runtime != impl_.get() || impl_->stopped) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::lifecycle, "Luax runtime is shut down"));
        }
        diagnosticLimit = impl_->config.maxDiagnosticBytes;

        std::size_t slot = impl_->isolates.size();
        for (std::size_t index = 0; index < impl_->isolates.size(); ++index) {
            if (!impl_->isolates[index].state && impl_->isolates[index].generation != 0) {
                slot = index;
                break;
            }
        }
        if (slot == impl_->isolates.size()) {
            if (impl_->isolates.size() >= impl_->config.maxIsolates) {
                return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::lifecycle,
                                                         "Luax isolate capacity exceeded"));
            }
            impl_->isolates.emplace_back();
        }

        detail::IsolateSlot& isolate = impl_->isolates[slot];
        auto shardMemory =
            detail::HierarchicalMemoryResource::makeLedger(MemoryScope::shard, impl_->config.memory.shard);
        auto generationMemory =
            detail::HierarchicalMemoryResource::makeLedger(MemoryScope::generation, impl_->config.memory.generation);
        detail::HierarchicalMemoryResource::FixedLedgers ledgers{impl_->processMemory, impl_->serviceMemory,
                                                                 std::move(shardMemory), std::move(generationMemory)};
        pendingMemory = std::make_shared<detail::HierarchicalMemoryResource>(impl_->memoryUpstream, std::move(ledgers));
        Lua::LuaAllocator stateAllocator(pendingMemory, Lua::AllocationDomain::Runtime);
        Lua::ScopedLuaAllocator allocationScope(stateAllocator);
        isolate.state =
            Lua::makeLuaOwned<detail::IsolateState>(&stateAllocator, impl_->config, pendingMemory, impl_->identity,
                                                    static_cast<std::uint32_t>(slot), isolate.generation, *control_);
        return Isolate(control_, impl_->identity, static_cast<std::uint32_t>(slot), isolate.generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(
            detail::makeMemoryLimitError(ErrorPhase::lifecycle, "Luax isolate allocation failed", pendingMemory.get()));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax isolate construction failure",
                                                 StopReason::runtime_fault));
    }
}

Status Runtime::shutdown() noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_ || std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        if (!impl_ || control_->runtime != impl_.get()) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::lifecycle, "Luax runtime is unavailable"));
        }
        diagnosticLimit = impl_->config.maxDiagnosticBytes;
        impl_->shutdownNow();
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax shutdown failure", StopReason::runtime_fault));
    }
}

Result<ModuleHandle> Isolate::compile(std::string_view source, std::string_view chunkName) const noexcept {
#if defined(LUAX_PRODUCTION_RUNTIME)
    (void)source;
    return compile(SourceProvider{}, chunkName);
#else
    try {
        const auto bytes = std::as_bytes(std::span(source.data(), source.size()));
        return compile(SourceProvider::fromBytes(bytes), chunkName);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::compilation,
                                                 "Luax source provider allocation failed", StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 detail::boundedMessage(error.what(), detail::fallbackDiagnosticBytes),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 "Unknown Luax source provider construction failure",
                                                 StopReason::runtime_fault));
    }
#endif
}

Result<ModuleHandle> Isolate::compile(SourceProvider source, std::string_view chunkName) const noexcept {
#if defined(LUAX_PRODUCTION_RUNTIME)
    (void)source;
    (void)chunkName;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::compilation));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped ||
            detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_) == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        return std::unexpected(detail::productionInputRejected(ErrorPhase::compilation, "source"));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 detail::boundedMessage(error.what(), detail::fallbackDiagnosticBytes),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 "Unknown Luax production source rejection failure",
                                                 StopReason::runtime_fault));
    }
#else
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::compilation));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (chunkName.empty() || chunkName.size() > runtime->config.maxChunkNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::compilation,
                                                     "Luax chunk name is empty or exceeds its byte limit"));
        }

        detail::IsolateState& isolate = *isolateSlot->state;
        operationMemory = isolate.memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(isolate.context.allocator().inDomain(Lua::AllocationDomain::Compiler));
        std::size_t moduleSlot = isolate.modules.size();
        for (std::size_t index = 0; index < isolate.modules.size(); ++index) {
            if (isolate.modules[index].initializer == nullptr && isolate.modules[index].generation != 0) {
                moduleSlot = index;
                break;
            }
        }
        const bool appendModule = moduleSlot == isolate.modules.size();
        if (appendModule) {
            if (isolate.modules.size() >= runtime->config.maxModulesPerIsolate) {
                return std::unexpected(
                    detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading, "Luax module capacity exceeded"));
            }
        }
        auto moduleMemory =
            detail::HierarchicalMemoryResource::makeLedger(MemoryScope::module, runtime->config.memory.module);
        auto attribution = operationMemory->scopedAttribution(moduleMemory);

        auto sourceBytes =
            detail::collectProviderBytes(*control_, source, isolate.context.allocator(), runtime->config.maxSourceBytes,
                                         runtime->config.maxSourcePieces, ErrorPhase::compilation, chunkName,
                                         "Luax source provider", runtime->config.maxDiagnosticBytes);
        if (!sourceBytes) {
            return std::unexpected(std::move(sourceBytes.error()));
        }

        Lua::RuntimeServices services = isolate.context.services();
        const char* sourceData = sourceBytes->empty() ? "" : reinterpret_cast<const char*>(sourceBytes->data());
        Lua::Parser parser(Lua::StrView(sourceData, sourceBytes->size()), services);
        auto parsed = parser.parse();
        if (!parsed) {
            const Lua::ParseError& error = parsed.error();
            SourceLocation location{detail::boundedMessage(chunkName, runtime->config.maxDiagnosticBytes),
                                    error.getLine() > 0 ? static_cast<std::uint32_t>(error.getLine()) : 0,
                                    error.getColumn() > 0 ? static_cast<std::uint32_t>(error.getColumn()) : 0};
            return std::unexpected(
                Error(ErrorCode::syntax_error, ErrorPhase::compilation,
                      detail::boundedMessage(error.what(), runtime->config.maxDiagnosticBytes), StopReason::none,
                      detail::boundedMessage(chunkName, runtime->config.maxDiagnosticBytes), std::move(location)));
        }

        Lua::CodeGenerator codegen(services);
        auto generated = codegen.tryGenerate(*parsed, chunkName);
        if (!generated) {
            return std::unexpected(
                Error(ErrorCode::code_generation_error, ErrorPhase::compilation,
                      detail::boundedMessage(generated.error().what(), runtime->config.maxDiagnosticBytes),
                      StopReason::none, detail::boundedMessage(chunkName, runtime->config.maxDiagnosticBytes)));
        }

        const Lua::LanguageProfile expectedProfile = isolate.context.globalState().getLanguageProfile();
        if (!Lua::isKnownLanguageProfile((*generated)->getLanguageProfile()) ||
            (*generated)->getLanguageProfile() != expectedProfile) {
            return std::unexpected(detail::makeError(ErrorCode::code_generation_error, ErrorPhase::compilation,
                                                     "Luax compiler produced a mismatched language profile"));
        }
        if (const auto verified = Lua::BytecodeVerifier::verify(**generated); !verified) {
            return std::unexpected(
                detail::makeError(ErrorCode::code_generation_error, ErrorPhase::compilation,
                                  detail::boundedMessage(verified.error(), runtime->config.maxDiagnosticBytes)));
        }

        Lua::Function* function = isolate.context.gc().createRoot<Lua::Function>(*generated);
        try {
            Lua::Table* environment = isolate.context.gc().create<Lua::Table>();
            function->setEnv(environment);
            Lua::installProductStandardLibraries(*isolate.state, *environment);
            for (Lua::u8 index = 0; index < (*generated)->getNumUpvalues(); ++index) {
                function->addUpvalue(isolate.context.gc().create<Lua::Upvalue>(Lua::Value()));
            }

            if (appendModule) {
                isolate.modules.emplace_back(&isolate.context.allocator(), moduleMemory);
            } else {
                isolate.modules[moduleSlot].memory = moduleMemory;
            }
            detail::ModuleSlot& module = isolate.modules[moduleSlot];
            module.initializer = function;
            module.environment = environment;
        } catch (...) {
            isolate.context.gc().removeRoot(function);
            throw;
        }

        return ModuleHandle(runtimeIdentity_, slot_, generation_, static_cast<std::uint32_t>(moduleSlot),
                            isolate.modules[moduleSlot].generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(ErrorPhase::compilation,
                                                            "Luax compilation allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::compilation, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::compilation,
                                                 "Unknown Luax compilation failure", StopReason::runtime_fault));
    }
#endif
}

Result<ModuleHandle> Isolate::loadBytecode(std::span<const std::byte> bytecode,
                                           std::string_view chunkName) const noexcept {
#if defined(LUAX_PRODUCTION_RUNTIME)
    (void)bytecode;
    return loadBytecode(SourceProvider{}, chunkName);
#else
    try {
        return loadBytecode(SourceProvider::fromBytes(bytecode), chunkName);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                 "Luax bytecode provider allocation failed", StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), detail::fallbackDiagnosticBytes),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax bytecode provider construction failure",
                                                 StopReason::runtime_fault));
    }
#endif
}

Result<ModuleHandle> Isolate::loadBytecode(SourceProvider bytecode, std::string_view chunkName) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (chunkName.empty() || chunkName.size() > runtime->config.maxChunkNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax chunk name is empty or exceeds its byte limit"));
        }
        if (runtime->config.mode == RuntimeMode::production) {
            return std::unexpected(detail::productionInputRejected(ErrorPhase::loading, "raw bytecode"));
        }

        detail::IsolateState& isolate = *isolateSlot->state;
        operationMemory = isolate.memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(isolate.context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        auto pending = detail::prepareModuleLoad(*runtime, isolate);
        if (!pending) {
            return std::unexpected(std::move(pending.error()));
        }
        auto attribution = operationMemory->scopedAttribution(pending->memory);

        auto input = detail::collectProviderBytes(*control_, bytecode, isolate.context.allocator(),
                                                  runtime->config.maxBytecodeBytes, runtime->config.maxBytecodePieces,
                                                  ErrorPhase::loading, chunkName, "Luax bytecode provider",
                                                  runtime->config.maxDiagnosticBytes);
        if (!input) {
            return std::unexpected(std::move(input.error()));
        }
        auto installed = detail::installBytecode(*runtime, isolate, *pending, *input, chunkName);
        if (!installed) {
            return std::unexpected(std::move(installed.error()));
        }
        return ModuleHandle(runtimeIdentity_, slot_, generation_, installed->slot, installed->generation);
    } catch (const Lua::BinaryChunkError& error) {
        return std::unexpected(Error(
            ErrorCode::bytecode_rejected, ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit),
            StopReason::verifier_rejection, detail::boundedMessage(chunkName, diagnosticLimit)));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, "Luax bytecode loading allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax bytecode loading failure", StopReason::runtime_fault));
    }
}

Result<ModuleHandle> Isolate::loadBundle(std::span<const std::byte> bundle, std::string_view chunkName) const noexcept {
    try {
        return loadBundle(SourceProvider::fromBytes(bundle), chunkName);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                 "Luax Bundle provider allocation failed", StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), detail::fallbackDiagnosticBytes),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax Bundle provider construction failure",
                                                 StopReason::runtime_fault));
    }
}

Result<ModuleHandle> Isolate::loadBundle(SourceProvider bundle, std::string_view chunkName) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (chunkName.empty() || chunkName.size() > runtime->config.maxChunkNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax chunk name is empty or exceeds its byte limit"));
        }
        if (!runtime->config.bundlePolicy) {
            return std::unexpected(detail::makeError(ErrorCode::bundle_rejected, ErrorPhase::loading,
                                                     "Luax Runtime has no signed Bundle policy",
                                                     StopReason::bundle_rejection));
        }

        detail::IsolateState& isolate = *isolateSlot->state;
        operationMemory = isolate.memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(isolate.context.allocator().inDomain(Lua::AllocationDomain::Runtime));

        const std::size_t maxBundleBytes = runtime->config.maxBytecodeBytes + bundleManifestEncodedBytes;
        auto input = detail::collectProviderBytes(*control_, bundle, isolate.context.allocator(), maxBundleBytes,
                                                  runtime->config.maxBytecodePieces, ErrorPhase::loading, chunkName,
                                                  "Luax Bundle provider", runtime->config.maxDiagnosticBytes);
        if (!input) {
            return std::unexpected(std::move(input.error()));
        }

        const ProductionBundlePolicy& policy = *runtime->config.bundlePolicy;
        const auto verified = verifySignedBundle(*input, policy.publicKey);
        if (!verified) {
            return std::unexpected(detail::bundleRejected("Luax Bundle verification failed: ", verified.error(),
                                                          chunkName, diagnosticLimit));
        }
        if (const auto compatible = checkBundleCompatibility(*verified, policy.compatibility); !compatible) {
            return std::unexpected(detail::bundleRejected("Luax Bundle compatibility failed: ", compatible.error(),
                                                          chunkName, diagnosticLimit));
        }
        if (verified->epoch != policy.epoch) {
            return std::unexpected(detail::bundleRejected(
                "Luax Bundle compatibility failed: ",
                BundleManifestError{BundleManifestErrorCode::compatibility_mismatch, BundleManifestField::epoch},
                chunkName, diagnosticLimit));
        }

        auto pending = detail::prepareModuleLoad(*runtime, isolate);
        if (!pending) {
            return std::unexpected(std::move(pending.error()));
        }
        auto attribution = operationMemory->scopedAttribution(pending->memory);
        const std::span<const std::byte> payload =
            std::span<const std::byte>(*input).subspan(bundleManifestEncodedBytes);
        auto installed = detail::installBytecode(*runtime, isolate, *pending, payload, chunkName);
        if (!installed) {
            return std::unexpected(std::move(installed.error()));
        }
        return ModuleHandle(runtimeIdentity_, slot_, generation_, installed->slot, installed->generation);
    } catch (const Lua::BinaryChunkError& error) {
        return std::unexpected(Error(
            ErrorCode::bytecode_rejected, ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit),
            StopReason::verifier_rejection, detail::boundedMessage(chunkName, diagnosticLimit)));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(ErrorPhase::loading,
                                                            "Luax Bundle loading allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax Bundle loading failure", StopReason::runtime_fault));
    }
}

Status Isolate::writeBytecode(ModuleHandle module, BinarySink sink) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        operationMemory = isolateSlot->state->memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(
            isolateSlot->state->context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr || moduleSlot->initializer == nullptr ||
            moduleSlot->initializer->getProto() == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        if (!sink) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading, "Luax binary sink is empty"));
        }
        auto attribution = operationMemory->scopedAttribution(moduleSlot->memory);

        Lua::Proto& proto = *moduleSlot->initializer->getProto();
        if (!Lua::isKnownLanguageProfile(proto.getLanguageProfile()) ||
            proto.getLanguageProfile() != isolateSlot->state->context.globalState().getLanguageProfile()) {
            return std::unexpected(detail::makeError(ErrorCode::code_generation_error, ErrorPhase::loading,
                                                     "Luax module bytecode language profile mismatch"));
        }
        if (const auto verified = Lua::BytecodeVerifier::verify(proto); !verified) {
            return std::unexpected(Error(ErrorCode::bytecode_rejected, ErrorPhase::loading,
                                         detail::boundedMessage(verified.error(), diagnosticLimit),
                                         StopReason::verifier_rejection));
        }

        Lua::BinaryChunkWriteLimits limits;
        limits.maxOutputBytes = runtime->config.maxBytecodeBytes;
        limits.maxBufferBytes = runtime->config.maxBytecodeBytes;
        limits.maxProtoDepth = isolateSlot->state->context.globalState().getCompilationPolicy().maxNesting;
        Lua::LuaVector<std::byte> bytes =
            Lua::writeBinaryChunk(proto, isolateSlot->state->context.globalState(), limits);
        const Lua::GCString* source = proto.getSource();
        const std::string_view sourceName = source != nullptr ? source->view() : std::string_view("=(luax-bytecode)");
        return detail::publishBinaryBytes(*control_, sink, std::span<const std::byte>(bytes.data(), bytes.size()),
                                          sourceName, diagnosticLimit);
    } catch (const Lua::BinaryChunkError& error) {
        return std::unexpected(detail::makeError(ErrorCode::code_generation_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit)));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(ErrorPhase::loading,
                                                            "Luax bytecode output allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax bytecode output failure", StopReason::runtime_fault));
    }
}

Result<FunctionHandle> Isolate::findFunction(ModuleHandle module, std::string_view name) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        operationMemory = isolateSlot->state->memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(
            isolateSlot->state->context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        if (name.empty() || name.size() > runtime->config.maxExportNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax export name is empty or exceeds its byte limit"));
        }
        auto attribution = operationMemory->scopedAttribution(moduleSlot->memory);

        Lua::GCString* key = isolateSlot->state->context.strings().find(name);
        if (key == nullptr) {
            return std::unexpected(
                Error(ErrorCode::symbol_not_found, ErrorPhase::loading,
                      detail::boundedMessage("Luax module export is not a function", diagnosticLimit), StopReason::none,
                      detail::boundedMessage(name, diagnosticLimit)));
        }
        const Lua::Value value = moduleSlot->environment->get(Lua::Value(key));
        if (!value.isFunction() || value.asFunction() == nullptr) {
            return std::unexpected(
                Error(ErrorCode::symbol_not_found, ErrorPhase::loading,
                      detail::boundedMessage("Luax module export is not a function", diagnosticLimit), StopReason::none,
                      detail::boundedMessage(name, diagnosticLimit)));
        }
        Lua::Function* function = value.asFunction();

        for (std::size_t index = 0; index < moduleSlot->functions.size(); ++index) {
            const detail::ModuleSlot::FunctionSlot& existing = moduleSlot->functions[index];
            if (existing.function == function) {
                return FunctionHandle(runtimeIdentity_, slot_, generation_, module.moduleSlot_,
                                      module.moduleGeneration_, static_cast<std::uint32_t>(index), existing.generation);
            }
        }

        std::size_t functionSlot = moduleSlot->functions.size();
        for (std::size_t index = 0; index < moduleSlot->functions.size(); ++index) {
            if (moduleSlot->functions[index].function == nullptr && moduleSlot->functions[index].generation != 0) {
                functionSlot = index;
                break;
            }
        }
        if (functionSlot == moduleSlot->functions.size()) {
            if (moduleSlot->functions.size() >= runtime->config.maxFunctionsPerModule) {
                return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                         "Luax function handle capacity exceeded"));
            }
            moduleSlot->functions.emplace_back();
        }

        isolateSlot->state->context.gc().addRoot(function);
        detail::ModuleSlot::FunctionSlot& stored = moduleSlot->functions[functionSlot];
        stored.function = function;
        return FunctionHandle(runtimeIdentity_, slot_, generation_, module.moduleSlot_, module.moduleGeneration_,
                              static_cast<std::uint32_t>(functionSlot), stored.generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(ErrorPhase::loading,
                                                            "Luax function lookup allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax function lookup failure", StopReason::runtime_fault));
    }
}

Result<FunctionHandle> Isolate::registerHostFunction(ModuleHandle module, std::string_view name,
                                                     HostFunction function) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        operationMemory = isolateSlot->state->memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(
            isolateSlot->state->context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        if (name.empty() || name.size() > runtime->config.maxExportNameBytes) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host function name is empty or exceeds its byte limit"));
        }
        if (!function) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host function callback is empty"));
        }
        const HostFunctionDescriptor& descriptor = detail::HostFunctionAccess::descriptor(function);
        if ((!descriptor.name.empty() && descriptor.name != name) || descriptor.baseNativeWork == 0) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host descriptor name or base native work is invalid"));
        }
        for (const HostFunctionSignature& signature : descriptor.signatures) {
            if (signature.resultMode != HostFunctionResultMode::completed &&
                signature.resultMode != HostFunctionResultMode::structured_async) {
                return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                         "Luax Host function descriptor has an invalid result mode"));
            }
            if (signature.arguments.size() > runtime->config.maxArguments ||
                signature.results.size() > runtime->config.maxResults) {
                return std::unexpected(
                    detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                      "Luax Host function descriptor exceeds the configured argument or result count"));
            }
            for (const HostValueShape& shape : signature.arguments) {
                if (shape.kind == HostValueShapeKind::tagged_scalar &&
                    detail::findRegisteredTaggedScalar(runtime->config, shape.type) == nullptr) {
                    return std::unexpected(
                        detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                          "Luax Host function descriptor names an unregistered TaggedScalar argument"));
                }
            }
            for (const HostValueShape& shape : signature.results) {
                if (shape.kind == HostValueShapeKind::tagged_scalar &&
                    detail::findRegisteredTaggedScalar(runtime->config, shape.type) == nullptr) {
                    return std::unexpected(
                        detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                          "Luax Host function descriptor names an unregistered TaggedScalar result"));
                }
            }
        }
        const std::uint64_t descriptorBytes = detail::HostFunctionAccess::descriptorStorageBytes(function, name);
        const std::uint64_t descriptorTotal =
            detail::saturatingAdd(isolateSlot->state->hostMetrics.descriptorBytes, descriptorBytes);
        if (descriptorTotal > runtime->config.hostBoundary.descriptorBytes) {
            isolateSlot->state->hostMetrics.rejectedCharges =
                detail::saturatingAdd(isolateSlot->state->hostMetrics.rejectedCharges, 1);
            return std::unexpected(
                Error(ErrorCode::resource_limit, ErrorPhase::loading, "Luax Host descriptor byte limit exceeded",
                      StopReason::memory_limit, {}, {}, {},
                      BudgetSnapshot{runtime->config.hostBoundary.descriptorBytes, descriptorTotal}));
        }
        auto attribution = operationMemory->scopedAttribution(moduleSlot->memory);

        Lua::GCString* key = isolateSlot->state->context.strings().intern(name);
        if (!moduleSlot->environment->get(Lua::Value(key)).isNil()) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::loading, "Luax module binding already exists"));
        }

        std::size_t functionSlot = moduleSlot->functions.size();
        for (std::size_t index = 0; index < moduleSlot->functions.size(); ++index) {
            if (moduleSlot->functions[index].function == nullptr && moduleSlot->functions[index].generation != 0) {
                functionSlot = index;
                break;
            }
        }
        if (functionSlot == moduleSlot->functions.size()) {
            if (moduleSlot->functions.size() >= runtime->config.maxFunctionsPerModule) {
                return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                         "Luax function handle capacity exceeded"));
            }
            moduleSlot->functions.emplace_back();
        }

        const detail::HostFunctionLimits limits{
            runtime->config.maxArguments,           runtime->config.maxArgumentStringBytes,
            runtime->config.maxArgumentBufferBytes, runtime->config.maxResults,
            runtime->config.maxResultStringBytes,   runtime->config.maxResultBufferBytes,
            runtime->config.maxDiagnosticBytes,
        };
        std::weak_ptr<detail::RuntimeControl> weakControl = control_;
        detail::HostFunctionAccess::bind(
            function, std::string(name), limits,
            [weakControl](bool active) noexcept {
                if (const std::shared_ptr<detail::RuntimeControl> control = weakControl.lock()) {
                    control->hostCallbackActive = active;
                }
            },
            [runtime](TypeTag type, std::uint64_t bits) noexcept {
                const TaggedScalarType* registered = detail::findRegisteredTaggedScalar(runtime->config, type);
                return registered != nullptr && detail::fitsTaggedScalarWidth(*registered, bits);
            },
            isolateSlot->state.get(), module.moduleSlot_, module.moduleGeneration_);

        Lua::Function* host = isolateSlot->state->context.gc().createRoot<Lua::Function>(std::move(function));
        try {
            host->setEnv(moduleSlot->environment);
            moduleSlot->environment->protectKey(Lua::Value(key));
            moduleSlot->environment->setTrusted(Lua::Value(key), Lua::Value(host));
        } catch (...) {
            /**
             * The environment write is the publication point.  If its node allocation fails, the
             * freshly-created Function and its Runtime-owned HostFunction holder are still private to
             * this operation and must be returned immediately; merely removing the root would leave
             * both blocks as uncollected module debt and could make an otherwise valid retry fail.
             */
            isolateSlot->state->context.gc().destroyManagedObject(host);
            throw;
        }

        detail::ModuleSlot::FunctionSlot& stored = moduleSlot->functions[functionSlot];
        stored.function = host;
        stored.descriptorBytes = descriptorBytes;
        isolateSlot->state->hostMetrics.descriptorBytes = descriptorTotal;
        isolateSlot->state->hostMetrics.descriptorPeakBytes =
            std::max(isolateSlot->state->hostMetrics.descriptorPeakBytes, descriptorTotal);
        return FunctionHandle(runtimeIdentity_, slot_, generation_, module.moduleSlot_, module.moduleGeneration_,
                              static_cast<std::uint32_t>(functionSlot), stored.generation);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, "Luax Host function registration allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax Host function registration failure",
                                                 StopReason::runtime_fault));
    }
}

Status Isolate::configureStandardServices(ModuleHandle module, StandardServices services) const noexcept {
    try {
        if (!control_)
            return std::unexpected(detail::staleIsolateError());
        if (std::this_thread::get_id() != control_->owner)
            return std::unexpected(detail::wrongThreadError());
        if (control_->callbackActive())
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::configuration));
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped)
            return std::unexpected(detail::staleIsolateError());
        auto* isolate = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolate == nullptr)
            return std::unexpected(detail::staleIsolateError());
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_)
            return std::unexpected(detail::staleModuleError());
        auto* target = detail::findModule(*isolate->state, module.moduleSlot_, module.moduleGeneration_);
        if (target == nullptr)
            return std::unexpected(detail::staleModuleError());
        if (target->servicesConfigured || target->executionStarted)
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::configuration,
                                  "Standard services are already configured or the module has started execution"));
        if (!services.clock && !services.log)
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::configuration,
                                                     "At least one standard service backend is required"));
        target->services = std::move(services);
        target->servicesConfigured = true;
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected(
            Error(ErrorCode::resource_limit, ErrorPhase::configuration, {}, StopReason::memory_limit));
    } catch (...) {
        return std::unexpected(Error(ErrorCode::internal_error, ErrorPhase::configuration, {}));
    }
}

Status Isolate::registerHostNamespace(ModuleHandle module, HostNamespace hostNamespace) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        operationMemory = isolateSlot->state->memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(
            isolateSlot->state->context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }

        const std::string_view namespaceName = hostNamespace.name();
        std::vector<HostNamespaceEntry>& entries = detail::HostFunctionAccess::namespaceEntries(hostNamespace);
        if (namespaceName.empty() || namespaceName.size() > runtime->config.maxExportNameBytes ||
            namespaceName.find('.') != std::string_view::npos) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host namespace name must be one bounded segment"));
        }
        if (entries.empty() || entries.size() > runtime->config.maxNamespaceEntries) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host namespace entry count is empty or exceeds its limit"));
        }
        std::size_t activeNamespaces = 0;
        for (const detail::ModuleSlot::NamespaceSlot& existing : moduleSlot->namespaces) {
            activeNamespaces += existing.table != nullptr ? 1U : 0U;
        }
        if (activeNamespaces >= runtime->config.maxNamespacesPerModule) {
            return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                     "Luax Host namespace capacity exceeded"));
        }

        std::uint64_t descriptorBytes = detail::saturatingAdd(24, static_cast<std::uint64_t>(namespaceName.size()));
        for (std::size_t index = 0; index < entries.size(); ++index) {
            const HostNamespaceEntry& entry = entries[index];
            if (entry.name().empty() || entry.name().size() > runtime->config.maxExportNameBytes ||
                entry.name().find('.') != std::string_view::npos ||
                namespaceName.size() + 1 + entry.name().size() > runtime->config.maxExportNameBytes) {
                return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                         "Luax Host namespace entry name must be one bounded segment"));
            }
            for (std::size_t previous = 0; previous < index; ++previous) {
                if (entries[previous].name() == entry.name()) {
                    return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                             "Luax Host namespace entry names must be unique"));
                }
            }

            descriptorBytes = detail::saturatingAdd(
                descriptorBytes, detail::saturatingAdd(16, static_cast<std::uint64_t>(entry.name().size())));
            if (entry.kind() == HostNamespaceEntryKind::constant) {
                const OwnedValue& value = entry.value();
                if (value.kind() == ValueKind::nil || value.kind() == ValueKind::buffer ||
                    value.kind() == ValueKind::object_handle) {
                    return std::unexpected(detail::makeError(
                        ErrorCode::invalid_argument, ErrorPhase::loading,
                        "Luax Host namespace constants must be non-nil scalar, string, or registered TaggedScalar"));
                }
                if (const TaggedScalar* scalar = value.taggedScalarIf()) {
                    const TaggedScalarType* registered =
                        detail::findRegisteredTaggedScalar(runtime->config, scalar->type);
                    if (registered == nullptr || !detail::fitsTaggedScalarWidth(*registered, scalar->bits)) {
                        return std::unexpected(detail::makeError(
                            ErrorCode::invalid_argument, ErrorPhase::loading,
                            "Luax Host namespace constant is an unregistered or out-of-width TaggedScalar"));
                    }
                }
                if (const std::string* valueString = value.stringIf()) {
                    descriptorBytes =
                        detail::saturatingAdd(descriptorBytes, static_cast<std::uint64_t>(valueString->size()));
                }
                continue;
            }

            if (!entry.hostFunction()) {
                return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                         "Luax Host namespace function callback is empty"));
            }
            std::string fullName(namespaceName);
            fullName.push_back('.');
            fullName.append(entry.name());
            const HostFunctionDescriptor& descriptor = entry.hostFunction().descriptor();
            if ((!descriptor.name.empty() && descriptor.name != fullName) || descriptor.baseNativeWork == 0) {
                return std::unexpected(
                    detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                      "Luax Host namespace function descriptor name or base native work is invalid"));
            }
            for (const HostFunctionSignature& signature : descriptor.signatures) {
                if ((signature.resultMode != HostFunctionResultMode::completed &&
                     signature.resultMode != HostFunctionResultMode::structured_async) ||
                    signature.arguments.size() > runtime->config.maxArguments ||
                    signature.results.size() > runtime->config.maxResults) {
                    return std::unexpected(
                        detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                          "Luax Host namespace function descriptor has an invalid signature"));
                }
                const auto validShape = [&](const HostValueShape& shape) {
                    return shape.kind != HostValueShapeKind::tagged_scalar ||
                           detail::findRegisteredTaggedScalar(runtime->config, shape.type) != nullptr;
                };
                if (!std::ranges::all_of(signature.arguments, validShape) ||
                    !std::ranges::all_of(signature.results, validShape)) {
                    return std::unexpected(detail::makeError(
                        ErrorCode::invalid_argument, ErrorPhase::loading,
                        "Luax Host namespace function descriptor names an unregistered TaggedScalar"));
                }
            }
            descriptorBytes = detail::saturatingAdd(
                descriptorBytes, detail::HostFunctionAccess::descriptorStorageBytes(entry.hostFunction(), fullName));
        }

        const std::uint64_t descriptorTotal =
            detail::saturatingAdd(isolateSlot->state->hostMetrics.descriptorBytes, descriptorBytes);
        if (descriptorTotal > runtime->config.hostBoundary.descriptorBytes) {
            isolateSlot->state->hostMetrics.rejectedCharges =
                detail::saturatingAdd(isolateSlot->state->hostMetrics.rejectedCharges, 1);
            return std::unexpected(
                Error(ErrorCode::resource_limit, ErrorPhase::loading,
                      "Luax Host namespace descriptor byte limit exceeded", StopReason::memory_limit, {}, {}, {},
                      BudgetSnapshot{runtime->config.hostBoundary.descriptorBytes, descriptorTotal}));
        }

        auto attribution = operationMemory->scopedAttribution(moduleSlot->memory);
        Lua::GCString* namespaceKey = isolateSlot->state->context.strings().intern(namespaceName);
        if (!moduleSlot->environment->get(Lua::Value(namespaceKey)).isNil()) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::loading, "Luax module binding already exists"));
        }

        std::size_t namespaceSlotIndex = moduleSlot->namespaces.size();
        for (std::size_t index = 0; index < moduleSlot->namespaces.size(); ++index) {
            if (moduleSlot->namespaces[index].table == nullptr) {
                namespaceSlotIndex = index;
                break;
            }
        }
        if (namespaceSlotIndex == moduleSlot->namespaces.size()) {
            moduleSlot->namespaces.emplace_back(&isolateSlot->state->context.allocator());
        }
        detail::ModuleSlot::NamespaceSlot& stored = moduleSlot->namespaces[namespaceSlotIndex];
        stored.functions.clear();
        stored.functions.reserve(entries.size());

        Lua::Table* namespaceTable = isolateSlot->state->context.gc().createRoot<Lua::Table>();
        std::weak_ptr<detail::RuntimeControl> weakControl = control_;
        const detail::HostFunctionLimits limits{
            runtime->config.maxArguments,           runtime->config.maxArgumentStringBytes,
            runtime->config.maxArgumentBufferBytes, runtime->config.maxResults,
            runtime->config.maxResultStringBytes,   runtime->config.maxResultBufferBytes,
            runtime->config.maxDiagnosticBytes,
        };
        const auto constantValue = [&](const OwnedValue& value) -> Lua::Value {
            if (const bool* item = value.booleanIf()) {
                return Lua::Value(*item);
            }
            if (const double* item = value.numberIf()) {
                return Lua::Value(*item);
            }
            if (const std::int64_t* item = value.integerIf()) {
                return Lua::Value(static_cast<Lua::LuaInteger>(*item));
            }
            if (const std::string* item = value.stringIf()) {
                return Lua::Value(isolateSlot->state->context.strings().intern(*item));
            }
            const TaggedScalar& scalar = *value.taggedScalarIf();
            return Lua::Value(Lua::TaggedScalar{Lua::TypeTag{scalar.type.id, scalar.type.version}, scalar.bits});
        };

        try {
            for (HostNamespaceEntry& entry : entries) {
                Lua::GCString* memberKey = isolateSlot->state->context.strings().intern(entry.name());
                if (entry.kind() == HostNamespaceEntryKind::constant) {
                    namespaceTable->setTrusted(Lua::Value(memberKey), constantValue(entry.value()));
                    continue;
                }
                std::string fullName(namespaceName);
                fullName.push_back('.');
                fullName.append(entry.name());
                HostFunction function = detail::HostFunctionAccess::takeFunction(entry);
                detail::HostFunctionAccess::bind(
                    function, std::move(fullName), limits,
                    [weakControl](bool active) noexcept {
                        if (const std::shared_ptr<detail::RuntimeControl> current = weakControl.lock()) {
                            current->hostCallbackActive = active;
                        }
                    },
                    [runtime](TypeTag type, std::uint64_t bits) noexcept {
                        const TaggedScalarType* registered = detail::findRegisteredTaggedScalar(runtime->config, type);
                        return registered != nullptr && detail::fitsTaggedScalarWidth(*registered, bits);
                    },
                    isolateSlot->state.get(), module.moduleSlot_, module.moduleGeneration_);
                Lua::Function* host = isolateSlot->state->context.gc().createRoot<Lua::Function>(std::move(function));
                host->setEnv(moduleSlot->environment);
                stored.functions.push_back(host);
                namespaceTable->setTrusted(Lua::Value(memberKey), Lua::Value(host));
            }
            namespaceTable->makeReadOnly();
            moduleSlot->environment->protectKey(Lua::Value(namespaceKey));
            moduleSlot->environment->setTrusted(Lua::Value(namespaceKey), Lua::Value(namespaceTable));
        } catch (...) {
            isolateSlot->state->context.gc().destroyManagedObject(namespaceTable);
            for (Lua::Function*& function : stored.functions) {
                if (function != nullptr) {
                    isolateSlot->state->context.gc().destroyManagedObject(function);
                    function = nullptr;
                }
            }
            stored.functions.clear();
            throw;
        }

        stored.name = namespaceKey;
        stored.table = namespaceTable;
        stored.descriptorBytes = descriptorBytes;
        isolateSlot->state->hostMetrics.descriptorBytes = descriptorTotal;
        isolateSlot->state->hostMetrics.descriptorPeakBytes =
            std::max(isolateSlot->state->hostMetrics.descriptorPeakBytes, descriptorTotal);
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, "Luax Host namespace registration allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax Host namespace registration failure",
                                                 StopReason::runtime_fault));
    }
}

Status Isolate::registerHostClass(ModuleHandle module, HostClass hostClass) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        operationMemory = isolateSlot->state->memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(
            isolateSlot->state->context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }

        const HostClassDescriptor& classDescriptor = hostClass.descriptor();
        const std::span<const HostClassMember> members = hostClass.members();
        if (classDescriptor.name.empty() || classDescriptor.name.size() > runtime->config.maxExportNameBytes ||
            classDescriptor.type.id == 0 || classDescriptor.type.version == 0 || classDescriptor.moduleEpoch == 0 ||
            classDescriptor.compatibilityIdentity == 0) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host class descriptor is incomplete or invalid"));
        }
        if (members.empty()) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                     "Luax Host class must publish at least one member"));
        }
        if (members.size() > runtime->config.maxClassMembers) {
            return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading,
                                                     "Luax Host class member count exceeds its limit"));
        }

        std::size_t activeClasses = 0;
        for (const detail::ModuleSlot::ClassSlot& existing : moduleSlot->classes) {
            activeClasses += existing.classTable != nullptr ? 1U : 0U;
        }
        if (activeClasses >= runtime->config.maxClassesPerModule) {
            return std::unexpected(
                detail::makeError(ErrorCode::resource_limit, ErrorPhase::loading, "Luax Host class capacity exceeded"));
        }
        for (const detail::ModuleSlot& candidateModule : isolateSlot->state->modules) {
            for (const detail::ModuleSlot::ClassSlot& existing : candidateModule.classes) {
                if (existing.classTable != nullptr && existing.type == classDescriptor.type &&
                    existing.moduleEpoch == classDescriptor.moduleEpoch) {
                    return std::unexpected(
                        detail::makeError(ErrorCode::invalid_state, ErrorPhase::loading,
                                          "Luax Host class type and module epoch are already registered"));
                }
            }
        }

        std::uint64_t descriptorBytes =
            detail::saturatingAdd(40, static_cast<std::uint64_t>(classDescriptor.name.size()));
        for (std::size_t index = 0; index < members.size(); ++index) {
            const HostClassMember& member = members[index];
            if (member.name().empty() || member.name().size() > runtime->config.maxExportNameBytes ||
                !member.function()) {
                return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                         "Luax Host class member is incomplete or invalid"));
            }
            for (std::size_t previous = 0; previous < index; ++previous) {
                if (members[previous].name() == member.name()) {
                    return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                                             "Luax Host class member names must be unique"));
                }
            }

            const HostFunctionDescriptor& functionDescriptor = member.function().descriptor();
            const bool needsSetter = member.kind() == HostClassMemberKind::property;
            if (functionDescriptor.signatures.empty() || (needsSetter && !member.setter()) ||
                (!needsSetter && member.setter()) ||
                (member.setter() && member.setter().descriptor().signatures.empty())) {
                return std::unexpected(
                    detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                      "Luax Host class member signatures or setter shape are invalid"));
            }

            const auto validateSignature = [&](const HostFunctionSignature& signature, bool setter) {
                if (signature.arguments.size() > runtime->config.maxArguments ||
                    signature.results.size() > runtime->config.maxResults) {
                    return false;
                }
                if (member.kind() != HostClassMemberKind::factory) {
                    if (signature.arguments.empty() ||
                        signature.arguments.front().kind != HostValueShapeKind::object_handle ||
                        signature.arguments.front().type != classDescriptor.type) {
                        return false;
                    }
                } else if (signature.results.size() != 1 ||
                           signature.results.front().kind != HostValueShapeKind::object_handle ||
                           signature.results.front().type != classDescriptor.type) {
                    return false;
                }
                if ((member.kind() == HostClassMemberKind::readonly_field ||
                     member.kind() == HostClassMemberKind::property) &&
                    !setter && (signature.arguments.size() != 1 || signature.results.size() != 1)) {
                    return false;
                }
                if (setter && (signature.arguments.size() != 2 || !signature.results.empty())) {
                    return false;
                }
                const auto validShape = [&](const HostValueShape& shape) {
                    if (shape.kind == HostValueShapeKind::tagged_scalar) {
                        return detail::findRegisteredTaggedScalar(runtime->config, shape.type) != nullptr;
                    }
                    if (shape.kind == HostValueShapeKind::object_handle) {
                        return shape.type.id != 0 && shape.type.version != 0;
                    }
                    return true;
                };
                if (!std::ranges::all_of(signature.arguments, validShape) ||
                    !std::ranges::all_of(signature.results, validShape)) {
                    return false;
                }
                return true;
            };
            for (const HostFunctionSignature& signature : functionDescriptor.signatures) {
                if (!validateSignature(signature, false)) {
                    return std::unexpected(
                        detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                          "Luax Host class member signature does not match its member kind"));
                }
            }
            if (member.setter()) {
                for (const HostFunctionSignature& signature : member.setter().descriptor().signatures) {
                    if (!validateSignature(signature, true)) {
                        return std::unexpected(detail::makeError(
                            ErrorCode::invalid_argument, ErrorPhase::loading,
                            "Luax Host class setter signature must accept object and value with no result"));
                    }
                }
                if (functionDescriptor.signatures.size() != 1 || member.setter().descriptor().signatures.size() != 1 ||
                    functionDescriptor.signatures.front().results.front() !=
                        member.setter().descriptor().signatures.front().arguments[1]) {
                    return std::unexpected(
                        detail::makeError(ErrorCode::invalid_argument, ErrorPhase::loading,
                                          "Luax Host class property getter and setter value shapes must match"));
                }
            }

            const std::uint64_t boundNameBytes =
                detail::saturatingAdd(detail::saturatingAdd(static_cast<std::uint64_t>(classDescriptor.name.size()), 1),
                                      static_cast<std::uint64_t>(member.name().size()));
            descriptorBytes = detail::saturatingAdd(
                descriptorBytes, detail::HostFunctionAccess::descriptorStorageBytes(member.function(), boundNameBytes));
            if (member.setter()) {
                descriptorBytes = detail::saturatingAdd(descriptorBytes,
                                                        detail::HostFunctionAccess::descriptorStorageBytes(
                                                            member.setter(), detail::saturatingAdd(boundNameBytes, 4)));
            }
        }
        const std::uint64_t descriptorTotal =
            detail::saturatingAdd(isolateSlot->state->hostMetrics.descriptorBytes, descriptorBytes);
        if (descriptorTotal > runtime->config.hostBoundary.descriptorBytes) {
            isolateSlot->state->hostMetrics.rejectedCharges =
                detail::saturatingAdd(isolateSlot->state->hostMetrics.rejectedCharges, 1);
            return std::unexpected(
                Error(ErrorCode::resource_limit, ErrorPhase::loading, "Luax Host class descriptor byte limit exceeded",
                      StopReason::memory_limit, {}, {}, {},
                      BudgetSnapshot{runtime->config.hostBoundary.descriptorBytes, descriptorTotal}));
        }

        auto attribution = operationMemory->scopedAttribution(moduleSlot->memory);
        Lua::GCString* classKey = isolateSlot->state->context.strings().intern(classDescriptor.name);
        if (!moduleSlot->environment->get(Lua::Value(classKey)).isNil()) {
            return std::unexpected(
                detail::makeError(ErrorCode::invalid_state, ErrorPhase::loading, "Luax module binding already exists"));
        }

        std::size_t classSlotIndex = moduleSlot->classes.size();
        for (std::size_t index = 0; index < moduleSlot->classes.size(); ++index) {
            if (moduleSlot->classes[index].classTable == nullptr) {
                classSlotIndex = index;
                break;
            }
        }
        if (classSlotIndex == moduleSlot->classes.size()) {
            moduleSlot->classes.emplace_back(&isolateSlot->state->context.allocator());
        }
        detail::ModuleSlot::ClassSlot& stored = moduleSlot->classes[classSlotIndex];
        stored.members.clear();
        stored.members.reserve(members.size());

        Lua::Table* classTable = isolateSlot->state->context.gc().createRoot<Lua::Table>();
        std::weak_ptr<detail::RuntimeControl> weakControl = control_;
        const detail::HostFunctionLimits limits{
            runtime->config.maxArguments,           runtime->config.maxArgumentStringBytes,
            runtime->config.maxArgumentBufferBytes, runtime->config.maxResults,
            runtime->config.maxResultStringBytes,   runtime->config.maxResultBufferBytes,
            runtime->config.maxDiagnosticBytes,
        };

        const auto bindFunction = [&](HostFunction& function, std::string name) {
            detail::HostFunctionAccess::setCapability(function, classDescriptor.capability);
            detail::HostFunctionAccess::bind(
                function, std::move(name), limits,
                [weakControl](bool active) noexcept {
                    if (const std::shared_ptr<detail::RuntimeControl> current = weakControl.lock()) {
                        current->hostCallbackActive = active;
                    }
                },
                [runtime](TypeTag type, std::uint64_t bits) noexcept {
                    const TaggedScalarType* registered = detail::findRegisteredTaggedScalar(runtime->config, type);
                    return registered != nullptr && detail::fitsTaggedScalarWidth(*registered, bits);
                },
                isolateSlot->state.get(), module.moduleSlot_, module.moduleGeneration_);
        };

        try {
            std::vector<HostClassMember>& movableMembers = detail::HostFunctionAccess::classMembers(hostClass);
            for (HostClassMember& member : movableMembers) {
                std::string fullName = classDescriptor.name;
                fullName.push_back('.');
                fullName.append(member.name());
                Lua::GCString* memberKey = isolateSlot->state->context.strings().intern(member.name());
                stored.members.push_back({memberKey, member.kind(), nullptr, nullptr});
                detail::ModuleSlot::ClassSlot::Member& storedMember = stored.members.back();

                HostFunction primary = detail::HostFunctionAccess::takeFunction(member);
                bindFunction(primary, fullName);
                Lua::Function* primaryFunction =
                    isolateSlot->state->context.gc().createRoot<Lua::Function>(std::move(primary));
                primaryFunction->setEnv(moduleSlot->environment);
                storedMember.function = primaryFunction;

                Lua::Function* setterFunction = nullptr;
                if (member.setter()) {
                    HostFunction setter = detail::HostFunctionAccess::takeSetter(member);
                    fullName.append("#set");
                    bindFunction(setter, std::move(fullName));
                    setterFunction = isolateSlot->state->context.gc().createRoot<Lua::Function>(std::move(setter));
                    setterFunction->setEnv(moduleSlot->environment);
                    storedMember.setter = setterFunction;
                }
                if (member.kind() == HostClassMemberKind::factory || member.kind() == HostClassMemberKind::method) {
                    classTable->setTrusted(Lua::Value(memberKey), Lua::Value(primaryFunction));
                }
            }
            classTable->makeReadOnly();
            moduleSlot->environment->protectKey(Lua::Value(classKey));
            moduleSlot->environment->setTrusted(Lua::Value(classKey), Lua::Value(classTable));
        } catch (...) {
            isolateSlot->state->context.gc().destroyManagedObject(classTable);
            for (detail::ModuleSlot::ClassSlot::Member& member : stored.members) {
                if (member.setter != nullptr) {
                    isolateSlot->state->context.gc().destroyManagedObject(member.setter);
                    member.setter = nullptr;
                }
                if (member.function != nullptr) {
                    isolateSlot->state->context.gc().destroyManagedObject(member.function);
                    member.function = nullptr;
                }
            }
            stored.members.clear();
            throw;
        }

        stored.name = classKey;
        stored.type = classDescriptor.type;
        stored.ownerShard = classDescriptor.ownerShard;
        stored.moduleEpoch = classDescriptor.moduleEpoch;
        stored.capability = classDescriptor.capability;
        stored.compatibilityIdentity = classDescriptor.compatibilityIdentity;
        stored.classTable = classTable;
        stored.descriptorBytes = descriptorBytes;
        isolateSlot->state->hostMetrics.descriptorBytes = descriptorTotal;
        isolateSlot->state->hostMetrics.descriptorPeakBytes =
            std::max(isolateSlot->state->hostMetrics.descriptorPeakBytes, descriptorTotal);
        return {};
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, "Luax Host class registration allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::loading, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax Host class registration failure",
                                                 StopReason::runtime_fault));
    }
}

Result<OwnedValue> Isolate::resolveRetained(RetainedValueHandle retained) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr || retained.runtimeIdentity_ != runtimeIdentity_ || retained.isolateSlot_ != slot_ ||
            retained.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleIsolateError());
        }
        detail::ModuleSlot* module =
            detail::findModule(*isolateSlot->state, retained.moduleSlot_, retained.moduleGeneration_);
        if (module == nullptr || retained.valueSlot_ >= module->retainedValues.size()) {
            return std::unexpected(detail::staleModuleError());
        }
        const detail::ModuleSlot::RetainedValueSlot& value = module->retainedValues[retained.valueSlot_];
        if (value.object == nullptr || value.generation != retained.valueGeneration_) {
            return std::unexpected(detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                                     "Luax retained value handle is released or stale"));
        }
        const ObjectHandle* object = Lua::hostObjectHandle(value.object);
        if (object == nullptr || !object->structurallyValid()) {
            return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                     "Luax retained value storage is invalid",
                                                     StopReason::runtime_fault));
        }
        return OwnedValue::objectHandle(*object);
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax retained value copy allocation failed",
                                                 StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax retained value resolution failure",
                                                 StopReason::runtime_fault));
    }
}

Status Isolate::releaseRetained(RetainedValueHandle retained) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr || retained.runtimeIdentity_ != runtimeIdentity_ || retained.isolateSlot_ != slot_ ||
            retained.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleIsolateError());
        }
        detail::ModuleSlot* module =
            detail::findModule(*isolateSlot->state, retained.moduleSlot_, retained.moduleGeneration_);
        if (module == nullptr || retained.valueSlot_ >= module->retainedValues.size()) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot::RetainedValueSlot& value = module->retainedValues[retained.valueSlot_];
        if (value.object == nullptr || value.generation != retained.valueGeneration_) {
            return std::unexpected(detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                                     "Luax retained value handle is released or stale"));
        }
        isolateSlot->state->context.gc().removeRoot(value.object);
        isolateSlot->state->context.gc().destroyManagedObject(value.object);
        value.object = nullptr;
        value.generation = detail::nextGeneration(value.generation);
        if (module->retainedValueCount > 0) {
            --module->retainedValueCount;
        }
        constexpr std::uint64_t retainedBytes = 33;
        module->retainedValueBytes =
            retainedBytes <= module->retainedValueBytes ? module->retainedValueBytes - retainedBytes : 0;
        if (isolateSlot->state->hostMetrics.retainedValueCount > 0) {
            --isolateSlot->state->hostMetrics.retainedValueCount;
        }
        isolateSlot->state->hostMetrics.retainedValueBytes =
            retainedBytes <= isolateSlot->state->hostMetrics.retainedValueBytes
                ? isolateSlot->state->hostMetrics.retainedValueBytes - retainedBytes
                : 0;
        if (isolateSlot->state->hostMetrics.retainedValueReleases != std::numeric_limits<std::uint64_t>::max()) {
            ++isolateSlot->state->hostMetrics.retainedValueReleases;
        }
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax retained value release failure",
                                                 StopReason::runtime_fault));
    }
}

Result<ExecutionStep> Isolate::dispatch(ModuleHandle module, std::span<const ValueView> arguments) const noexcept {
    return dispatch(module, arguments, ExecutionOptions{});
}

Result<ExecutionStep> Isolate::dispatch(ModuleHandle module, std::span<const ValueView> arguments,
                                        ExecutionOptions options) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }

        detail::IsolateState& isolate = *isolateSlot->state;
        if (isolate.continuationPending()) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                                                     "Luax isolate already has a suspended continuation"));
        }
        operationMemory = isolate.memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(isolate.context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        detail::ModuleSlot* moduleSlot = detail::findModule(isolate, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }

        isolate.lastInvocationMemory =
            detail::HierarchicalMemoryResource::makeLedger(MemoryScope::invocation, runtime->config.memory.invocation);
        auto attribution = operationMemory->scopedAttribution(moduleSlot->memory, isolate.lastInvocationMemory);

        return detail::executeFunction(isolate, moduleSlot->initializer, module.moduleSlot_, module.moduleGeneration_,
                                       moduleSlot->memory, arguments, options, *control_, runtime->config);
    } catch (const std::bad_alloc&) {
        return std::unexpected(
            detail::makeMemoryLimitError(ErrorPhase::execution, "Luax call allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::execution, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const Lua::RuntimeError& error) {
        return std::unexpected(detail::makeError(ErrorCode::runtime_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax execution failure", StopReason::runtime_fault));
    }
}

Result<ExecutionStep> Isolate::dispatch(FunctionHandle function, std::span<const ValueView> arguments) const noexcept {
    return dispatch(function, arguments, ExecutionOptions{});
}

Result<ExecutionStep> Isolate::dispatch(FunctionHandle function, std::span<const ValueView> arguments,
                                        ExecutionOptions options) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (isolateSlot->state->continuationPending()) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                                                     "Luax isolate already has a suspended continuation"));
        }
        operationMemory = isolateSlot->state->memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(
            isolateSlot->state->context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        if (function.runtimeIdentity_ != runtimeIdentity_ || function.isolateSlot_ != slot_ ||
            function.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleFunctionError());
        }

        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, function.moduleSlot_, function.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleFunctionError());
        }
        detail::ModuleSlot::FunctionSlot* functionSlot =
            detail::findFunction(*moduleSlot, function.functionSlot_, function.functionGeneration_);
        if (functionSlot == nullptr) {
            return std::unexpected(detail::staleFunctionError());
        }

        isolateSlot->state->lastInvocationMemory =
            detail::HierarchicalMemoryResource::makeLedger(MemoryScope::invocation, runtime->config.memory.invocation);
        auto attribution =
            operationMemory->scopedAttribution(moduleSlot->memory, isolateSlot->state->lastInvocationMemory);

        return detail::executeFunction(*isolateSlot->state, functionSlot->function, function.moduleSlot_,
                                       function.moduleGeneration_, moduleSlot->memory, arguments, options, *control_,
                                       runtime->config);
    } catch (const std::bad_alloc&) {
        return std::unexpected(
            detail::makeMemoryLimitError(ErrorPhase::execution, "Luax call allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::execution, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const Lua::RuntimeError& error) {
        return std::unexpected(detail::makeError(ErrorCode::runtime_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax execution failure", StopReason::runtime_fault));
    }
}

Result<ExecutionStep> Isolate::resume(ContinuationHandle continuation,
                                      std::span<const TransferValue> values) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    detail::HierarchicalMemoryResource* operationMemory = nullptr;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        detail::IsolateState& isolate = *isolateSlot->state;
        if (continuation.runtimeIdentity_ != runtimeIdentity_ || continuation.isolateSlot_ != slot_ ||
            continuation.isolateGeneration_ != generation_) {
            return std::unexpected(
                detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Luax continuation handle is stale"));
        }
        detail::ContinuationState* pending = isolate.pendingContinuation();
        if (pending == nullptr || !pending->terminal.pending() || continuation.moduleSlot_ != pending->moduleSlot ||
            continuation.moduleGeneration_ != pending->moduleGeneration ||
            continuation.continuationGeneration_ != pending->terminal.generation()) {
            (void)isolate.recordTerminalLossIfMatches(continuation.moduleSlot_, continuation.moduleGeneration_,
                                                      continuation.continuationGeneration_);
            return std::unexpected(
                detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Luax continuation handle is stale"));
        }
        if (detail::findModule(isolate, pending->moduleSlot, pending->moduleGeneration) == nullptr) {
            isolate.releaseContinuation(ContinuationTerminalKind::generation_retired);
            return std::unexpected(detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                                     "Luax continuation module epoch is no longer resident"));
        }

        operationMemory = isolate.memory.get();
        operationMemory->beginOperation();
        Lua::ScopedLuaAllocator allocationScope(isolate.context.allocator().inDomain(Lua::AllocationDomain::Runtime));
        auto attribution = operationMemory->scopedAttribution(pending->moduleMemory, pending->invocationMemory);
        return detail::resumeFunction(isolate, values, runtime->config, *control_);
    } catch (const std::bad_alloc&) {
        return std::unexpected(
            detail::makeMemoryLimitError(ErrorPhase::execution, "Luax resume allocation failed", operationMemory));
    } catch (const Lua::MemoryError& error) {
        return std::unexpected(detail::makeMemoryLimitError(
            ErrorPhase::execution, detail::boundedMessage(error.what(), diagnosticLimit), operationMemory));
    } catch (const Lua::RuntimeError& error) {
        return std::unexpected(detail::makeError(ErrorCode::runtime_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax continuation resume failure",
                                                 StopReason::runtime_fault));
    }
}

Status Isolate::cancel(ContinuationHandle continuation) const noexcept {
    return cancel(continuation, Error(ErrorCode::invalid_state, ErrorPhase::execution, {}, StopReason::cancelled));
}

Status Isolate::cancel(ContinuationHandle continuation, Error terminal) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        detail::IsolateState& isolate = *isolateSlot->state;
        if (continuation.runtimeIdentity_ != runtimeIdentity_ || continuation.isolateSlot_ != slot_ ||
            continuation.isolateGeneration_ != generation_) {
            return std::unexpected(
                detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Luax continuation handle is stale"));
        }
        detail::ContinuationState* pending = isolate.pendingContinuation();
        if (pending == nullptr || !pending->terminal.pending() || continuation.moduleSlot_ != pending->moduleSlot ||
            continuation.moduleGeneration_ != pending->moduleGeneration ||
            continuation.continuationGeneration_ != pending->terminal.generation()) {
            (void)isolate.recordTerminalLossIfMatches(continuation.moduleSlot_, continuation.moduleGeneration_,
                                                      continuation.continuationGeneration_);
            return std::unexpected(
                detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution, "Luax continuation handle is stale"));
        }
        const ContinuationTerminalKind kind = detail::continuationTerminalKind(terminal);
        if (kind == ContinuationTerminalKind::none) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_argument, ErrorPhase::execution,
                                                     "Luax cancellation terminal must not be completed or yielded"));
        }
        isolate.nextContinuationGeneration = detail::nextGeneration(pending->terminal.generation());
        if (!isolate.claimContinuation(kind)) {
            return std::unexpected(detail::makeError(ErrorCode::stale_handle, ErrorPhase::execution,
                                                     "Luax continuation cancellation lost terminal arbitration"));
        }
        isolate.releaseContinuation(kind);
        if (isolate.nextContinuationGeneration == 0) {
            return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                     "Luax continuation generation space is exhausted"));
        }
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax continuation cancellation failure",
                                                 StopReason::runtime_fault));
    }
}

Result<CallResult> Isolate::call(ModuleHandle module, std::span<const ValueView> arguments) const noexcept {
    return call(module, arguments, ExecutionOptions{});
}

Result<CallResult> Isolate::call(ModuleHandle module, std::span<const ValueView> arguments,
                                 ExecutionOptions options) const noexcept {
    Result<ExecutionStep> step = dispatch(module, arguments, std::move(options));
    if (!step) {
        return std::unexpected(std::move(step).error());
    }
    if (ExecutionCompleted* completed = std::get_if<ExecutionCompleted>(&*step)) {
        return std::move(completed->result);
    }
    const ContinuationHandle continuation = std::get<ExecutionSuspended>(*step).continuation;
    if (Status discarded = cancel(continuation); !discarded) {
        return std::unexpected(std::move(discarded).error());
    }
    return std::unexpected(
        detail::makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                          "Luax synchronous call suspended; use Isolate::dispatch and Isolate::resume"));
}

Result<CallResult> Isolate::call(FunctionHandle function, std::span<const ValueView> arguments) const noexcept {
    return call(function, arguments, ExecutionOptions{});
}

Result<CallResult> Isolate::call(FunctionHandle function, std::span<const ValueView> arguments,
                                 ExecutionOptions options) const noexcept {
    Result<ExecutionStep> step = dispatch(function, arguments, std::move(options));
    if (!step) {
        return std::unexpected(std::move(step).error());
    }
    if (ExecutionCompleted* completed = std::get_if<ExecutionCompleted>(&*step)) {
        return std::move(completed->result);
    }
    const ContinuationHandle continuation = std::get<ExecutionSuspended>(*step).continuation;
    if (Status discarded = cancel(continuation); !discarded) {
        return std::unexpected(std::move(discarded).error());
    }
    return std::unexpected(
        detail::makeError(ErrorCode::invalid_state, ErrorPhase::execution,
                          "Luax synchronous call suspended; use Isolate::dispatch and Isolate::resume"));
}

Result<CancellationHandle> Isolate::cancellationHandle() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        return CancellationHandle(std::allocate_shared<detail::CancellationRequest>(
            Lua::LuaSnapshotStdAllocator<detail::CancellationRequest>(&isolateSlot->state->context.allocator()),
            isolateSlot->state->context.cancellationHandle()));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax cancellation handle allocation failed",
                                                 StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax cancellation handle failure",
                                                 StopReason::runtime_fault));
    }
}

Result<DebugInterruptHandle> Isolate::debugInterruptHandle() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        return DebugInterruptHandle(std::allocate_shared<detail::DebugInterruptRequest>(
            Lua::LuaSnapshotStdAllocator<detail::DebugInterruptRequest>(&isolateSlot->state->context.allocator()),
            isolateSlot->state->context.debugInterruptHandle()));
    } catch (const std::bad_alloc&) {
        return std::unexpected(detail::makeError(ErrorCode::resource_limit, ErrorPhase::execution,
                                                 "Luax debug interrupt handle allocation failed",
                                                 StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax debug interrupt handle failure",
                                                 StopReason::runtime_fault));
    }
}

Result<ExecutionSnapshot> Isolate::executionSnapshot() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::execution));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        return detail::publicExecutionSnapshot(isolateSlot->state->context.executionPolicy().snapshot());
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::execution,
                                                 "Unknown Luax execution snapshot failure", StopReason::runtime_fault));
    }
}

Result<MemorySnapshot> Isolate::memorySnapshot() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        return isolateSlot->state->memory->snapshot();
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax memory snapshot failure", StopReason::runtime_fault));
    }
}

Result<IsolateMetricsSnapshot> Isolate::metricsSnapshot() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        return IsolateMetricsSnapshot{
            isolateSlot->state->memory->snapshot(),
            detail::publicGcWorkSnapshot(isolateSlot->state->context.gc().getWorkStatistics()),
            isolateSlot->state->hostMetrics,
            isolateSlot->state->continuationMetrics,
        };
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax metrics snapshot failure", StopReason::runtime_fault));
    }
}

Result<MemoryLedgerSnapshot> Isolate::moduleMemorySnapshot(ModuleHandle module) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        return moduleSlot->memory->snapshot();
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax module memory snapshot failure",
                                                 StopReason::runtime_fault));
    }
}

Result<MemoryLedgerSnapshot> Isolate::lastInvocationMemorySnapshot() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (isolateSlot->state->lastInvocationMemory == nullptr) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_state, ErrorPhase::lifecycle,
                                                     "Luax isolate has no completed or active invocation ledger"));
        }
        return isolateSlot->state->lastInvocationMemory->snapshot();
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax invocation memory snapshot failure",
                                                 StopReason::runtime_fault));
    }
}

Result<HostBoundarySnapshot> Isolate::lastHostBoundarySnapshot() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (!isolateSlot->state->hasLastHostBoundary) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_state, ErrorPhase::lifecycle,
                                                     "Luax isolate has no completed or failed Host invocation"));
        }
        return isolateSlot->state->lastHostBoundary;
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax Host-boundary snapshot failure",
                                                 StopReason::runtime_fault));
    }
}

Status Isolate::unload(ModuleHandle module) const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::loading));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (module.runtimeIdentity_ != runtimeIdentity_ || module.isolateSlot_ != slot_ ||
            module.isolateGeneration_ != generation_) {
            return std::unexpected(detail::staleModuleError());
        }
        const detail::ContinuationState* continuation = isolateSlot->state->pendingContinuation();
        if (continuation != nullptr && continuation->moduleSlot == module.moduleSlot_ &&
            continuation->moduleGeneration == module.moduleGeneration_) {
            return std::unexpected(detail::makeError(ErrorCode::invalid_state, ErrorPhase::loading,
                                                     "Luax cannot unload a referenced continuation module epoch"));
        }
        detail::ModuleSlot* moduleSlot =
            detail::findModule(*isolateSlot->state, module.moduleSlot_, module.moduleGeneration_);
        if (moduleSlot == nullptr) {
            return std::unexpected(detail::staleModuleError());
        }
        auto attribution = isolateSlot->state->memory->scopedAttribution(moduleSlot->memory, {}, true);
        for (detail::ModuleSlot::RetainedValueSlot& retained : moduleSlot->retainedValues) {
            if (retained.object == nullptr) {
                continue;
            }
            isolateSlot->state->context.gc().removeRoot(retained.object);
            isolateSlot->state->context.gc().destroyManagedObject(retained.object);
            retained.object = nullptr;
            retained.generation = detail::nextGeneration(retained.generation);
            if (isolateSlot->state->hostMetrics.retainedValueReleases != std::numeric_limits<std::uint64_t>::max()) {
                ++isolateSlot->state->hostMetrics.retainedValueReleases;
            }
        }
        isolateSlot->state->hostMetrics.retainedValueCount =
            moduleSlot->retainedValueCount <= isolateSlot->state->hostMetrics.retainedValueCount
                ? isolateSlot->state->hostMetrics.retainedValueCount - moduleSlot->retainedValueCount
                : 0;
        isolateSlot->state->hostMetrics.retainedValueBytes =
            moduleSlot->retainedValueBytes <= isolateSlot->state->hostMetrics.retainedValueBytes
                ? isolateSlot->state->hostMetrics.retainedValueBytes - moduleSlot->retainedValueBytes
                : 0;
        moduleSlot->retainedValueCount = 0;
        moduleSlot->retainedValueBytes = 0;
        for (detail::ModuleSlot::NamespaceSlot& hostNamespace : moduleSlot->namespaces) {
            if (hostNamespace.table == nullptr) {
                continue;
            }
            for (Lua::Function*& function : hostNamespace.functions) {
                if (function != nullptr) {
                    isolateSlot->state->context.gc().removeRoot(function);
                    function = nullptr;
                }
            }
            hostNamespace.functions.clear();
            isolateSlot->state->context.gc().removeRoot(hostNamespace.table);
            hostNamespace.table = nullptr;
            hostNamespace.name = nullptr;
            if (hostNamespace.descriptorBytes <= isolateSlot->state->hostMetrics.descriptorBytes) {
                isolateSlot->state->hostMetrics.descriptorBytes -= hostNamespace.descriptorBytes;
            } else {
                isolateSlot->state->hostMetrics.descriptorBytes = 0;
            }
            hostNamespace.descriptorBytes = 0;
        }
        for (detail::ModuleSlot::ClassSlot& hostClass : moduleSlot->classes) {
            if (hostClass.classTable == nullptr) {
                continue;
            }
            for (detail::ModuleSlot::ClassSlot::Member& member : hostClass.members) {
                if (member.function != nullptr) {
                    isolateSlot->state->context.gc().removeRoot(member.function);
                    member.function = nullptr;
                }
                if (member.setter != nullptr) {
                    isolateSlot->state->context.gc().removeRoot(member.setter);
                    member.setter = nullptr;
                }
            }
            isolateSlot->state->context.gc().removeRoot(hostClass.classTable);
            hostClass.classTable = nullptr;
            hostClass.name = nullptr;
            hostClass.type = {};
            if (hostClass.descriptorBytes <= isolateSlot->state->hostMetrics.descriptorBytes) {
                isolateSlot->state->hostMetrics.descriptorBytes -= hostClass.descriptorBytes;
            } else {
                isolateSlot->state->hostMetrics.descriptorBytes = 0;
            }
            hostClass.descriptorBytes = 0;
        }
        for (detail::ModuleSlot::FunctionSlot& function : moduleSlot->functions) {
            if (function.function != nullptr) {
                isolateSlot->state->context.gc().removeRoot(function.function);
                function.function = nullptr;
                if (function.descriptorBytes <= isolateSlot->state->hostMetrics.descriptorBytes) {
                    isolateSlot->state->hostMetrics.descriptorBytes -= function.descriptorBytes;
                } else {
                    isolateSlot->state->hostMetrics.descriptorBytes = 0;
                }
                function.descriptorBytes = 0;
                function.generation = detail::nextGeneration(function.generation);
            }
        }
        isolateSlot->state->context.gc().removeRoot(moduleSlot->initializer);
        moduleSlot->initializer = nullptr;
        moduleSlot->environment = nullptr;
        {
            detail::RuntimeCallbackScope callbackScope(*control_);
            moduleSlot->services = {};
        }
        moduleSlot->servicesConfigured = false;
        moduleSlot->executionStarted = false;
        moduleSlot->generation = detail::nextGeneration(moduleSlot->generation);
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::loading,
                                                 "Unknown Luax module unload failure", StopReason::runtime_fault));
    }
}

Status Isolate::close() const noexcept {
    std::size_t diagnosticLimit = detail::fallbackDiagnosticBytes;
    try {
        if (!control_) {
            return std::unexpected(detail::staleIsolateError());
        }
        if (std::this_thread::get_id() != control_->owner) {
            return std::unexpected(detail::wrongThreadError());
        }
        if (control_->callbackActive()) {
            return std::unexpected(detail::boundaryReentrancyError(ErrorPhase::lifecycle));
        }
        std::scoped_lock lock(control_->mutex);
        detail::RuntimeImpl* runtime = control_->runtime;
        if (runtime == nullptr || runtime->stopped) {
            return std::unexpected(detail::staleIsolateError());
        }
        diagnosticLimit = runtime->config.maxDiagnosticBytes;
        detail::IsolateSlot* isolateSlot = detail::findIsolate(*runtime, runtimeIdentity_, slot_, generation_);
        if (isolateSlot == nullptr) {
            return std::unexpected(detail::staleIsolateError());
        }
        isolateSlot->state->clear();
        isolateSlot->state.reset();
        isolateSlot->generation = detail::nextGeneration(isolateSlot->generation);
        return {};
    } catch (const std::exception& error) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 detail::boundedMessage(error.what(), diagnosticLimit),
                                                 StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(detail::makeError(ErrorCode::internal_error, ErrorPhase::lifecycle,
                                                 "Unknown Luax isolate close failure", StopReason::runtime_fault));
    }
}

} // namespace luax
