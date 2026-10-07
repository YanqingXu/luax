#pragma once

#include <luax/Error.hpp>
#include <luax/Execution.hpp>
#include <luax/Metrics.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace Lua {
class LuaState;
struct ExecutionPolicySnapshot;
struct GCWorkStatistics;
enum class ExecutionStopReason : std::uint8_t;
enum class ExecutionSafepointKind : std::uint8_t;
} // namespace Lua

namespace luax::detail {

class HierarchicalMemoryResource;

inline constexpr std::size_t fallbackDiagnosticBytes = 4096;

[[nodiscard]] std::string boundedMessage(std::string_view message, std::size_t limit);
[[nodiscard]] std::string boundedCallbackMessage(std::string_view prefix, std::string_view detail, std::size_t limit);
[[nodiscard]] Error makeError(ErrorCode code, ErrorPhase phase, std::string message,
                              StopReason stopReason = StopReason::none);
[[nodiscard]] Error makeMemoryLimitError(ErrorPhase phase, std::string message,
                                         const HierarchicalMemoryResource* resource);
[[nodiscard]] Error wrongThreadError();
[[nodiscard]] Error staleIsolateError();
[[nodiscard]] Error staleModuleError();
[[nodiscard]] Error staleFunctionError();
[[nodiscard]] Error boundaryReentrancyError(ErrorPhase phase);

[[nodiscard]] StopReason publicStopReason(Lua::ExecutionStopReason reason) noexcept;
[[nodiscard]] ExecutionSnapshot publicExecutionSnapshot(const Lua::ExecutionPolicySnapshot& snapshot) noexcept;
[[nodiscard]] SafepointKind publicSafepointKind(Lua::ExecutionSafepointKind kind) noexcept;
[[nodiscard]] GcWorkSnapshot publicGcWorkSnapshot(const Lua::GCWorkStatistics& snapshot) noexcept;
[[nodiscard]] Error executionStopError(const Lua::ExecutionPolicySnapshot& snapshot, std::string message);
[[nodiscard]] Error translateExecutionFailure(Lua::LuaState& state, std::int32_t callStatus,
                                              const Lua::ExecutionPolicySnapshot& execution,
                                              const HierarchicalMemoryResource* memory, std::size_t diagnosticLimit);

enum class ExecutionOperationKind { call, resume };

// Retained outside the operation's scopes so failure reporting can use their final ledger snapshots.
struct ExecutionErrorContext {
    std::size_t diagnosticLimit = fallbackDiagnosticBytes;
    const HierarchicalMemoryResource* memory = nullptr;
};

// Called from an active catch handler; rethrows without copying or allocating an exception.
[[nodiscard]] Error translateExecutionException(ExecutionOperationKind operation, const ExecutionErrorContext& context);

} // namespace luax::detail
