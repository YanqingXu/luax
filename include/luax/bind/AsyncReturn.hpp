#pragma once

#include <luax/Host.hpp>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace luax::bind {

/**
 * 宿主持有的 Task 或其他获准异步返回类型的显式扩展点。
 * 不支持的类型刻意不提供定义。特化必须声明逻辑
 * completion_type，并将自有返回值转换为既有的中立 HostSuspend 载荷。
 */
template <typename T> struct AsyncReturnCodec;

/**
 * 内置的纯数据异步返回。Completion 仅为描述符类型，不会保存在
 * Runtime 中。Runtime 仅存储 AwaitRequest 和保留字节数声明。
 */
template <typename Completion = void> class AsyncReturn {
public:
    using completion_type = Completion;

    explicit AsyncReturn(AwaitRequest request, std::uint64_t retainedBytes = 0)
        : suspension_{std::move(request), retainedBytes} {}

    AsyncReturn(const AsyncReturn&) = delete;
    AsyncReturn& operator=(const AsyncReturn&) = delete;
    AsyncReturn(AsyncReturn&&) noexcept = default;
    AsyncReturn& operator=(AsyncReturn&&) noexcept = default;

    [[nodiscard]] const AwaitRequest& request() const noexcept {
        return suspension_.request;
    }

    [[nodiscard]] std::uint64_t retainedBytes() const noexcept {
        return suspension_.retainedBytes;
    }

private:
    friend struct AsyncReturnCodec<AsyncReturn<Completion>>;

    [[nodiscard]] HostSuspend release() && noexcept {
        return std::move(suspension_);
    }

    HostSuspend suspension_;
};

/** 对中立纯数据 AsyncReturn 包装器的内置许可。 */
template <typename Completion> struct AsyncReturnCodec<AsyncReturn<Completion>> {
    using completion_type = Completion;

    [[nodiscard]] static Result<HostSuspend> suspend(AsyncReturn<Completion>&& value) noexcept {
        return std::move(value).release();
    }
};

/** 仅当自有类型具有显式 noexcept 结构化异步编解码器时为 true。 */
template <typename T>
concept AsyncReturnEncodable =
    (!std::is_reference_v<T>) && requires(T&& value) {
        typename AsyncReturnCodec<std::remove_cvref_t<T>>::completion_type;
        {
            AsyncReturnCodec<std::remove_cvref_t<T>>::suspend(std::forward<T>(value))
        } noexcept -> std::same_as<Result<HostSuspend>>;
    };

template <AsyncReturnEncodable T>
using AsyncCompletion = typename AsyncReturnCodec<std::remove_cvref_t<T>>::completion_type;

template <AsyncReturnEncodable T>
[[nodiscard]] Result<HostSuspend> suspendAsyncReturn(T&& value) noexcept {
    return AsyncReturnCodec<std::remove_cvref_t<T>>::suspend(std::forward<T>(value));
}

} // 命名空间 luax::bind
