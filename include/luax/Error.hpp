#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace luax {

enum class ErrorCode : std::uint16_t {
    invalid_argument,
    invalid_state,
    wrong_thread,
    stale_handle,
    symbol_not_found,
    syntax_error,
    code_generation_error,
    bundle_rejected,
    bytecode_rejected,
    runtime_error,
    resource_limit,
    unsupported_value,
    internal_error,
    integer_overflow,
    precision_loss,
    division_by_zero,
    ambiguous_overload,
};

enum class ErrorPhase : std::uint8_t {
    configuration,
    lifecycle,
    compilation,
    loading,
    execution,
};

enum class StopReason : std::uint8_t {
    none,
    completed,
    yielded,
    cancelled,
    deadline,
    instruction_limit,
    native_work_limit,
    memory_limit,
    bundle_rejection,
    verifier_rejection,
    runtime_fault,
    shutdown,
    generation_retired,
};

struct SourceLocation {
    std::string source;
    std::uint32_t line = 0;
    std::uint32_t column = 0;
};

struct BudgetSnapshot {
    std::uint64_t limit = 0;
    std::uint64_t consumed = 0;
};

/** Bounded script-frame metadata; never contains local values or a native address. */
struct DiagnosticFrame {
    std::string source;
    std::uint32_t line = 0;
    std::string function;
};

class Error {
public:
    Error(ErrorCode code, ErrorPhase phase, std::string message, StopReason stopReason = StopReason::none,
          std::string module = {}, std::optional<SourceLocation> location = {}, std::shared_ptr<const Error> cause = {},
          std::optional<BudgetSnapshot> budget = {}, std::vector<DiagnosticFrame> stackFrames = {},
          bool diagnosticsTruncated = false)
        : code_(code), phase_(phase), stopReason_(stopReason), message_(std::move(message)), module_(std::move(module)),
          location_(std::move(location)), cause_(std::move(cause)), budget_(budget),
          stackFrames_(std::move(stackFrames)), diagnosticsTruncated_(diagnosticsTruncated) {}

    [[nodiscard]] ErrorCode code() const noexcept {
        return code_;
    }

    [[nodiscard]] ErrorPhase phase() const noexcept {
        return phase_;
    }

    [[nodiscard]] StopReason stopReason() const noexcept {
        return stopReason_;
    }

    [[nodiscard]] const std::string& message() const noexcept {
        return message_;
    }

    [[nodiscard]] const std::string& module() const noexcept {
        return module_;
    }

    [[nodiscard]] const std::optional<SourceLocation>& location() const noexcept {
        return location_;
    }

    [[nodiscard]] const std::shared_ptr<const Error>& cause() const noexcept {
        return cause_;
    }

    [[nodiscard]] const std::optional<BudgetSnapshot>& budget() const noexcept {
        return budget_;
    }

    [[nodiscard]] const std::vector<DiagnosticFrame>& stackFrames() const noexcept {
        return stackFrames_;
    }
    [[nodiscard]] bool diagnosticsTruncated() const noexcept {
        return diagnosticsTruncated_;
    }
    void markDiagnosticsTruncated() noexcept {
        diagnosticsTruncated_ = true;
    }

private:
    ErrorCode code_;
    ErrorPhase phase_;
    StopReason stopReason_;
    std::string message_;
    std::string module_;
    std::optional<SourceLocation> location_;
    std::shared_ptr<const Error> cause_;
    std::optional<BudgetSnapshot> budget_;
    std::vector<DiagnosticFrame> stackFrames_;
    bool diagnosticsTruncated_ = false;
};

template <typename T> using Result = std::expected<T, Error>;

using Status = Result<void>;

} // namespace luax
