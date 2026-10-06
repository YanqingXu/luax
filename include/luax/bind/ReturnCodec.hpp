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

} // namespace detail

/** Tuples are a return-only codec and flatten left-to-right into multiple Luax values. */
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

/** Result<T> is a return-only codec; errors pass through without becoming values. */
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

/** Status success returns zero values; failure preserves the original Error. */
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

/** void is represented by a successful return containing zero values. */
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

} // namespace luax::bind
