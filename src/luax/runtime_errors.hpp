#pragma once

#include <luax/Error.hpp>
#include <luax/Execution.hpp>
#include <luax/Metrics.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace luax::core {
class LuaState;
struct ExecutionPolicySnapshot;
struct GCWorkStatistics;
enum class ExecutionStopReason : luax::u8;
enum class ExecutionSafepointKind : luax::u8;
} // 命名空间 luax::core

namespace luax::detail {

class HierarchicalMemoryResource;

inline constexpr luax::usize fallbackDiagnosticBytes = 4096;

[[nodiscard]] luax::Str boundedMessage(luax::StrView message, luax::usize limit);
[[nodiscard]] luax::Str boundedCallbackMessage(luax::StrView prefix, luax::StrView detail, luax::usize limit);
[[nodiscard]] Error makeError(ErrorCode code, ErrorPhase phase, luax::Str message,
                              StopReason stopReason = StopReason::none);
[[nodiscard]] Error makeMemoryLimitError(ErrorPhase phase, luax::Str message,
                                         const HierarchicalMemoryResource* resource);
[[nodiscard]] Error wrongThreadError();
[[nodiscard]] Error staleIsolateError();
[[nodiscard]] Error staleModuleError();
[[nodiscard]] Error staleFunctionError();
[[nodiscard]] Error boundaryReentrancyError(ErrorPhase phase);

[[nodiscard]] StopReason publicStopReason(luax::core::ExecutionStopReason reason) noexcept;
[[nodiscard]] ExecutionSnapshot publicExecutionSnapshot(const luax::core::ExecutionPolicySnapshot& snapshot) noexcept;
[[nodiscard]] SafepointKind publicSafepointKind(luax::core::ExecutionSafepointKind kind) noexcept;
[[nodiscard]] GcWorkSnapshot publicGcWorkSnapshot(const luax::core::GCWorkStatistics& snapshot) noexcept;
[[nodiscard]] Error executionStopError(const luax::core::ExecutionPolicySnapshot& snapshot, luax::Str message);
[[nodiscard]] Error translateExecutionFailure(luax::core::LuaState& state, luax::i32 callStatus,
                                              const luax::core::ExecutionPolicySnapshot& execution,
                                              const HierarchicalMemoryResource* memory, luax::usize diagnosticLimit);

enum class ExecutionOperationKind { call, resume };

// 保留在操作作用域之外，以便失败报告使用各账本的最终快照。
struct ExecutionErrorContext {
    luax::usize diagnosticLimit = fallbackDiagnosticBytes;
    const HierarchicalMemoryResource* memory = nullptr;
};

// 从活跃 catch 处理器调用；重新抛出时不复制或分配异常对象。
[[nodiscard]] Error translateExecutionException(ExecutionOperationKind operation, const ExecutionErrorContext& context);

} // 命名空间 luax::detail
