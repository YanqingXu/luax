#pragma once

#include <luax/Host.hpp>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace luax::bind {

/**
 * Explicit extension point for a host-owned Task or other approved asynchronous return type.
 * Unsupported types deliberately have no definition. A specialization must name the logical
 * completion_type and lower an owned return value to the existing neutral HostSuspend payload.
 */
template <typename T> struct AsyncReturnCodec;

/**
 * Data-only built-in asynchronous return. Completion is a descriptor type; it is never retained
 * in the Runtime. The Runtime stores only the AwaitRequest and retained-byte declaration.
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

/** Built-in approval for the neutral, data-only AsyncReturn wrapper. */
template <typename Completion> struct AsyncReturnCodec<AsyncReturn<Completion>> {
    using completion_type = Completion;

    [[nodiscard]] static Result<HostSuspend> suspend(AsyncReturn<Completion>&& value) noexcept {
        return std::move(value).release();
    }
};

/** True only for an owned type with an explicit, noexcept structured-async codec. */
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

} // namespace luax::bind
