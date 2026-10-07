#pragma once

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace luax {

/**
 * 公开回调边界使用的可移植 C++23 仅可移动可调用对象。
 *
 * 部分受支持的 C++23 标准库尚未提供
 * std::move_only_function。将此类型放在 Luax 命名空间中，
 * 可为安装后的 SDK 提供稳定接口，同时在所有受支持工具链上
 * 保留回调的仅可移动特性和 noexcept 签名。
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

} // 命名空间 luax
