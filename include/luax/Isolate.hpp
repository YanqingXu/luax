#pragma once

#include <luax/ByteIo.hpp>
#include <luax/Error.hpp>
#include <luax/Execution.hpp>
#include <luax/Host.hpp>
#include <luax/Memory.hpp>
#include <luax/Metrics.hpp>
#include <luax/Module.hpp>
#include <luax/StandardServices.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string_view>

namespace luax {

namespace detail {
struct RuntimeControl;
}

class Runtime;

class Isolate {
public:
    Isolate() noexcept = default;

    [[nodiscard]] Result<ModuleHandle> compile(std::string_view source,
                                               std::string_view chunkName = "=(luax)") const noexcept;
    [[nodiscard]] Result<ModuleHandle> compile(SourceProvider source,
                                               std::string_view chunkName = "=(luax)") const noexcept;
    [[nodiscard]] Result<ModuleHandle> loadBytecode(std::span<const std::byte> bytecode,
                                                    std::string_view chunkName = "=(luax-bytecode)") const noexcept;
    [[nodiscard]] Result<ModuleHandle> loadBytecode(SourceProvider bytecode,
                                                    std::string_view chunkName = "=(luax-bytecode)") const noexcept;
    [[nodiscard]] Result<ModuleHandle> loadBundle(std::span<const std::byte> bundle,
                                                  std::string_view chunkName = "=(luax-bundle)") const noexcept;
    [[nodiscard]] Result<ModuleHandle> loadBundle(SourceProvider bundle,
                                                  std::string_view chunkName = "=(luax-bundle)") const noexcept;
    [[nodiscard]] Status writeBytecode(ModuleHandle module, BinarySink sink) const noexcept;
    [[nodiscard]] Result<FunctionHandle> findFunction(ModuleHandle module, std::string_view name) const noexcept;
    [[nodiscard]] Result<FunctionHandle> registerHostFunction(ModuleHandle module, std::string_view name,
                                                              HostFunction function) const noexcept;
    [[nodiscard]] Status registerHostNamespace(ModuleHandle module, HostNamespace hostNamespace) const noexcept;
    /** Configure once before the first actual execution, including FunctionHandle entrypoints. */
    [[nodiscard]] Status configureStandardServices(ModuleHandle module, StandardServices services) const noexcept;
    [[nodiscard]] Status registerHostClass(ModuleHandle module, HostClass hostClass) const noexcept;
    [[nodiscard]] Result<OwnedValue> resolveRetained(RetainedValueHandle retained) const noexcept;
    [[nodiscard]] Status releaseRetained(RetainedValueHandle retained) const noexcept;
    [[nodiscard]] Result<ExecutionStep> dispatch(ModuleHandle module,
                                                 std::span<const ValueView> arguments = {}) const noexcept;
    [[nodiscard]] Result<ExecutionStep> dispatch(ModuleHandle module, std::span<const ValueView> arguments,
                                                 ExecutionOptions options) const noexcept;
    [[nodiscard]] Result<ExecutionStep> dispatch(FunctionHandle function,
                                                 std::span<const ValueView> arguments = {}) const noexcept;
    [[nodiscard]] Result<ExecutionStep> dispatch(FunctionHandle function, std::span<const ValueView> arguments,
                                                 ExecutionOptions options) const noexcept;
    [[nodiscard]] Result<ExecutionStep> resume(ContinuationHandle continuation,
                                               std::span<const TransferValue> values = {}) const noexcept;
    [[nodiscard]] Status cancel(ContinuationHandle continuation) const noexcept;
    [[nodiscard]] Status cancel(ContinuationHandle continuation, Error terminal) const noexcept;
    [[nodiscard]] Result<CallResult> call(ModuleHandle module,
                                          std::span<const ValueView> arguments = {}) const noexcept;
    [[nodiscard]] Result<CallResult> call(ModuleHandle module, std::span<const ValueView> arguments,
                                          ExecutionOptions options) const noexcept;
    [[nodiscard]] Result<CallResult> call(FunctionHandle function,
                                          std::span<const ValueView> arguments = {}) const noexcept;
    [[nodiscard]] Result<CallResult> call(FunctionHandle function, std::span<const ValueView> arguments,
                                          ExecutionOptions options) const noexcept;
    [[nodiscard]] Result<CancellationHandle> cancellationHandle() const noexcept;
    [[nodiscard]] Result<DebugInterruptHandle> debugInterruptHandle() const noexcept;
    [[nodiscard]] Result<ExecutionSnapshot> executionSnapshot() const noexcept;
    [[nodiscard]] Result<MemorySnapshot> memorySnapshot() const noexcept;
    [[nodiscard]] Result<IsolateMetricsSnapshot> metricsSnapshot() const noexcept;
    [[nodiscard]] Result<MemoryLedgerSnapshot> moduleMemorySnapshot(ModuleHandle module) const noexcept;
    [[nodiscard]] Result<MemoryLedgerSnapshot> lastInvocationMemorySnapshot() const noexcept;
    [[nodiscard]] Result<HostBoundarySnapshot> lastHostBoundarySnapshot() const noexcept;
    [[nodiscard]] Status unload(ModuleHandle module) const noexcept;
    [[nodiscard]] Status close() const noexcept;

    [[nodiscard]] bool valid() const noexcept {
        return runtimeIdentity_ != 0 && generation_ != 0;
    }

private:
    friend class Runtime;
    friend class Debugger;

    Isolate(std::shared_ptr<detail::RuntimeControl> control, std::uint64_t runtimeIdentity, std::uint32_t slot,
            std::uint32_t generation) noexcept
        : control_(std::move(control)), runtimeIdentity_(runtimeIdentity), slot_(slot), generation_(generation) {}

    std::shared_ptr<detail::RuntimeControl> control_;
    std::uint64_t runtimeIdentity_ = 0;
    std::uint32_t slot_ = 0;
    std::uint32_t generation_ = 0;
};

} // namespace luax
