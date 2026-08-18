#pragma once

#include <luax/Error.hpp>
#include <luax/Value.hpp>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace luax {

namespace detail {
class HostFunctionAccess;
}

enum class HostStepKind : std::uint8_t {
    completed,
};

class HostStep {
public:
    [[nodiscard]] static HostStep completed(std::vector<OwnedValue> values = {}) {
        return HostStep(std::move(values));
    }

    [[nodiscard]] HostStepKind kind() const noexcept {
        return HostStepKind::completed;
    }

    [[nodiscard]] std::span<const OwnedValue> values() const noexcept {
        return values_;
    }

private:
    explicit HostStep(std::vector<OwnedValue> values) : values_(std::move(values)) {}

    std::vector<OwnedValue> values_;
};

class HostCallContext {
public:
    HostCallContext(const HostCallContext&) = delete;
    HostCallContext& operator=(const HostCallContext&) = delete;
    HostCallContext(HostCallContext&&) = delete;
    HostCallContext& operator=(HostCallContext&&) = delete;

    [[nodiscard]] std::string_view functionName() const noexcept {
        return functionName_;
    }

    [[nodiscard]] std::size_t argumentCount() const noexcept {
        return argumentCount_;
    }

private:
    friend class detail::HostFunctionAccess;

    HostCallContext(std::string_view functionName, std::size_t argumentCount) noexcept
        : functionName_(functionName), argumentCount_(argumentCount) {}

    std::string_view functionName_;
    std::size_t argumentCount_;
};

class HostFunction {
public:
    using Callback = std::move_only_function<Result<HostStep>(HostCallContext&, std::span<const ValueView>)>;

    HostFunction() noexcept = default;

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, HostFunction> &&
                 std::same_as<std::invoke_result_t<Function&, HostCallContext&, std::span<const ValueView>>,
                              Result<HostStep>>)
    HostFunction(Function&& function) : callback_(std::forward<Function>(function)) {}

    HostFunction(const HostFunction&) = delete;
    HostFunction& operator=(const HostFunction&) = delete;
    HostFunction(HostFunction&&) noexcept = default;
    HostFunction& operator=(HostFunction&&) noexcept = default;
    ~HostFunction() noexcept {
        const bool guarded = static_cast<bool>(activityHook_);
        if (guarded) {
            try {
                activityHook_(true);
            } catch (...) {
                std::terminate();
            }
        }

        callback_ = nullptr;

        if (guarded) {
            try {
                activityHook_(false);
            } catch (...) {
                std::terminate();
            }
        }
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(callback_);
    }

private:
    friend class detail::HostFunctionAccess;

    using ActivityHook = std::move_only_function<void(bool)>;
    using TaggedScalarValidator = std::move_only_function<bool(TypeTag, std::uint64_t)>;

    struct Limits {
        std::size_t maxArguments = 0;
        std::size_t maxArgumentStringBytes = 0;
        std::size_t maxResults = 0;
        std::size_t maxResultStringBytes = 0;
        std::size_t maxDiagnosticBytes = 0;
    };

    Callback callback_;
    ActivityHook activityHook_;
    TaggedScalarValidator taggedScalarValidator_;
    std::string boundName_;
    Limits limits_;
};

} // namespace luax
