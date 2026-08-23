#pragma once

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace luax {

/**
 * Portable C++23 move-only callable used by public callback boundaries.
 *
 * Some supported C++23 standard libraries do not yet provide
 * std::move_only_function. Keeping the type in the Luax namespace gives the
 * installed SDK one stable surface while preserving move-only callbacks and
 * noexcept signatures on every supported toolchain.
 */
template <typename Signature> class MoveOnlyFunction;

template <typename Return, typename... Arguments> class MoveOnlyFunction<Return(Arguments...)> {
private:
    struct Target {
        virtual ~Target() = default;
        virtual Return invoke(Arguments&&... arguments) = 0;
    };

    template <typename Function> class FunctionTarget final : public Target {
    public:
        template <typename Value>
            requires std::constructible_from<Function, Value>
        explicit FunctionTarget(Value&& function) : function_(std::forward<Value>(function)) {}

        Return invoke(Arguments&&... arguments) override {
            return std::invoke(function_, std::forward<Arguments>(arguments)...);
        }

    private:
        Function function_;
    };

public:
    MoveOnlyFunction() noexcept = default;
    MoveOnlyFunction(std::nullptr_t) noexcept {}

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, MoveOnlyFunction> &&
                 std::constructible_from<std::decay_t<Function>, Function> &&
                 std::is_invocable_r_v<Return, std::decay_t<Function>&, Arguments...>)
    MoveOnlyFunction(Function&& function)
        : target_(std::make_unique<FunctionTarget<std::decay_t<Function>>>(std::forward<Function>(function))) {}

    MoveOnlyFunction(const MoveOnlyFunction&) = delete;
    MoveOnlyFunction& operator=(const MoveOnlyFunction&) = delete;
    MoveOnlyFunction(MoveOnlyFunction&&) noexcept = default;
    MoveOnlyFunction& operator=(MoveOnlyFunction&&) noexcept = default;

    MoveOnlyFunction& operator=(std::nullptr_t) noexcept {
        target_.reset();
        return *this;
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(target_);
    }

    Return operator()(Arguments... arguments) {
        return target_->invoke(std::forward<Arguments>(arguments)...);
    }

    void swap(MoveOnlyFunction& other) noexcept {
        target_.swap(other.target_);
    }

private:
    std::unique_ptr<Target> target_;
};

template <typename Return, typename... Arguments> class MoveOnlyFunction<Return(Arguments...) noexcept> {
private:
    struct Target {
        virtual ~Target() = default;
        virtual Return invoke(Arguments&&... arguments) noexcept = 0;
    };

    template <typename Function> class FunctionTarget final : public Target {
    public:
        template <typename Value>
            requires std::constructible_from<Function, Value>
        explicit FunctionTarget(Value&& function) : function_(std::forward<Value>(function)) {}

        Return invoke(Arguments&&... arguments) noexcept override {
            return std::invoke(function_, std::forward<Arguments>(arguments)...);
        }

    private:
        Function function_;
    };

public:
    MoveOnlyFunction() noexcept = default;
    MoveOnlyFunction(std::nullptr_t) noexcept {}

    template <typename Function>
        requires(!std::same_as<std::remove_cvref_t<Function>, MoveOnlyFunction> &&
                 std::constructible_from<std::decay_t<Function>, Function> &&
                 std::is_nothrow_invocable_r_v<Return, std::decay_t<Function>&, Arguments...>)
    MoveOnlyFunction(Function&& function)
        : target_(std::make_unique<FunctionTarget<std::decay_t<Function>>>(std::forward<Function>(function))) {}

    MoveOnlyFunction(const MoveOnlyFunction&) = delete;
    MoveOnlyFunction& operator=(const MoveOnlyFunction&) = delete;
    MoveOnlyFunction(MoveOnlyFunction&&) noexcept = default;
    MoveOnlyFunction& operator=(MoveOnlyFunction&&) noexcept = default;

    MoveOnlyFunction& operator=(std::nullptr_t) noexcept {
        target_.reset();
        return *this;
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return static_cast<bool>(target_);
    }

    Return operator()(Arguments... arguments) noexcept {
        return target_->invoke(std::forward<Arguments>(arguments)...);
    }

    void swap(MoveOnlyFunction& other) noexcept {
        target_.swap(other.target_);
    }

private:
    std::unique_ptr<Target> target_;
};

template <typename Signature>
void swap(MoveOnlyFunction<Signature>& left, MoveOnlyFunction<Signature>& right) noexcept {
    left.swap(right);
}

} // namespace luax
