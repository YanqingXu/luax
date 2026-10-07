#pragma once

#include <luax/Types.hpp>
#include <luax/bind/ValueCodec.hpp>

#include <expected>
#include <tuple>
#include <type_traits>
#include <utility>

namespace luax::bind {

namespace detail {

template <typename Tuple, usize... Indices>
[[nodiscard]] consteval bool tupleElementsEncodable(std::index_sequence<Indices...>) {
    return (ValueEncodable<decltype(std::get<Indices>(std::declval<Tuple>()))> && ...);
}

template <typename Expected>
[[nodiscard]] Status propagateExpectedError(Expected&& value, EncodeContext& context) noexcept {
    try {
        if constexpr (std::is_rvalue_reference_v<Expected&&>) {
            return std::unexpected(std::move(value).error());
        } else {
            return std::unexpected(value.error());
        }
    } catch (const std::bad_alloc&) {
        return Unexpect<Error>(context.error(ErrorCode::resource_limit, "error allocation", StopReason::memory_limit));
    } catch (...) {
        return Unexpect<Error>(context.error(ErrorCode::internal_error, "error propagation"));
    }
}

} // 命名空间 detail

/** 元组是仅用于返回值的编解码器，按从左到右顺序展开为多个 Luax 值。 */
template <typename... T>
struct ValueCodec<std::tuple<T...>> {
    template <typename Tuple>
        requires std::same_as<std::remove_cvref_t<Tuple>, std::tuple<T...>> &&
                 (detail::tupleElementsEncodable<Tuple>(std::index_sequence_for<T...>{}))
    [[nodiscard]] static Status encode(ReturnSink& sink, Tuple&& value, EncodeContext& context) noexcept {
        const ReturnSink::Checkpoint checkpoint = sink.checkpoint();
        Status status;
        std::apply(
            [&](auto&&... element) {
                (
                    [&] {
                        if (status) {
                            status = encodeValue(sink, std::forward<decltype(element)>(element), context);
                        }
                    }(),
                    ...);
            },
            std::forward<Tuple>(value));
        if (!status) {
            sink.rollback(checkpoint);
        }
        return status;
    }
};

/** Result<T> 是仅用于返回值的编解码器；错误直接传递，不转换成值。 */
template <typename T>
    requires(!std::is_void_v<T>)
struct ValueCodec<std::expected<T, Error>> {
    template <typename Expected>
        requires std::same_as<std::remove_cvref_t<Expected>, Expect<T, Error>> &&
                 ValueEncodable<decltype(*std::declval<Expected>())>
    [[nodiscard]] static Status encode(ReturnSink& sink, Expected&& value, EncodeContext& context) noexcept {
        if (!value) {
            return detail::propagateExpectedError(std::forward<Expected>(value), context);
        }
        const ReturnSink::Checkpoint checkpoint = sink.checkpoint();
        Status status = encodeValue(sink, *std::forward<Expected>(value), context);
        if (!status) {
            sink.rollback(checkpoint);
        }
        return status;
    }
};

/** Status 成功时返回零个值；失败时保留原始 Error。 */
template <>
struct ValueCodec<Status> {
    template <typename Expected>
        requires std::same_as<std::remove_cvref_t<Expected>, Status>
    [[nodiscard]] static Status encode(ReturnSink&, Expected&& value, EncodeContext& context) noexcept {
        if (!value) {
            return detail::propagateExpectedError(std::forward<Expected>(value), context);
        }
        return {};
    }
};

/** void 表示成功返回且不包含任何值。 */
template <>
struct ValueCodec<void> {
    [[nodiscard]] static Status encode(ReturnSink&, EncodeContext&) noexcept {
        return {};
    }
};

template <typename T>
    requires ValueEncodable<T>
[[nodiscard]] Status encodeReturn(ReturnSink& sink, T&& value, EncodeContext& context) noexcept {
    return encodeValue(sink, std::forward<T>(value), context);
}

[[nodiscard]] inline Status encodeReturn(ReturnSink& sink, EncodeContext& context) noexcept {
    return ValueCodec<void>::encode(sink, context);
}

} // 命名空间 luax::bind
