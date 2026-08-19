#pragma once

#include <luax/bind/Function.hpp>

#include <array>
#include <cstddef>
#include <exception>
#include <new>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>

namespace luax::bind {

namespace detail {

struct OverloadMatchScore {
    std::size_t explicitConversions = 0;
    std::size_t losslessConversions = 0;
    bool viable = true;
};

[[nodiscard]] constexpr bool sameOverloadScore(const OverloadMatchScore& left,
                                               const OverloadMatchScore& right) noexcept {
    return left.explicitConversions == right.explicitConversions &&
           left.losslessConversions == right.losslessConversions;
}

[[nodiscard]] constexpr bool betterOverloadScore(const OverloadMatchScore& left,
                                                 const OverloadMatchScore& right) noexcept {
    if (left.explicitConversions != right.explicitConversions) {
        return left.explicitConversions < right.explicitConversions;
    }
    return left.losslessConversions < right.losslessConversions;
}

constexpr void includeOverloadRank(OverloadMatchScore& score, MatchRank rank) noexcept {
    switch (rank) {
    case MatchRank::exact:
        break;
    case MatchRank::lossless:
        ++score.losslessConversions;
        break;
    case MatchRank::explicit_conversion:
        ++score.explicitConversions;
        break;
    case MatchRank::no_match:
    default:
        score.viable = false;
        break;
    }
}

template <typename Traits, std::size_t... Indices>
[[nodiscard]] OverloadMatchScore matchOverloadCandidate(std::span<const ValueView> arguments,
                                                        const DecodeContext& context,
                                                        std::index_sequence<Indices...>) noexcept {
    OverloadMatchScore score;
    (includeOverloadRank(score,
                         matchValue<typename Traits::template argument_type<Indices>>(arguments[Indices], context)),
     ...);
    return score;
}

template <typename Traits>
[[nodiscard]] OverloadMatchScore matchOverloadCandidate(std::span<const ValueView> arguments,
                                                        const DecodeContext& context) noexcept {
    if (arguments.size() != Traits::arity) {
        return OverloadMatchScore{0, 0, false};
    }
    return matchOverloadCandidate<Traits>(arguments, context, std::make_index_sequence<Traits::arity>{});
}

template <typename Callable, typename Traits> struct OverloadEntry {
    using traits_type = Traits;

    Callable callable;
};

using OverloadMatcher = OverloadMatchScore (*)(std::span<const ValueView>, const DecodeContext&) noexcept;

struct OverloadShape {
    std::size_t arity = 0;
    OverloadMatcher match = nullptr;
};

template <typename Entry> [[nodiscard]] consteval OverloadShape makeOverloadShape() {
    using Traits = typename Entry::traits_type;
    return OverloadShape{Traits::arity, &matchOverloadCandidate<Traits>};
}

struct OverloadSelection {
    std::size_t candidate = 0;
    OverloadMatchScore score;
    bool hasArity = false;
    bool hasMatch = false;
    bool ambiguous = false;
};

template <typename Candidates, std::size_t... Indices>
[[nodiscard]] OverloadSelection selectOverloadCandidate(std::span<const ValueView> arguments,
                                                        const DecodeContext& context,
                                                        std::index_sequence<Indices...>) noexcept {
    static constexpr std::array shapes{makeOverloadShape<std::tuple_element_t<Indices, Candidates>>()...};
    OverloadSelection selection;
    for (std::size_t index = 0; index < shapes.size(); ++index) {
        const OverloadShape& shape = shapes[index];
        if (shape.arity != arguments.size()) {
            continue;
        }
        selection.hasArity = true;
        const OverloadMatchScore score = shape.match(arguments, context);
        if (!score.viable) {
            continue;
        }
        if (!selection.hasMatch || betterOverloadScore(score, selection.score)) {
            selection.candidate = index;
            selection.score = score;
            selection.hasMatch = true;
            selection.ambiguous = false;
        } else if (sameOverloadScore(score, selection.score)) {
            selection.ambiguous = true;
        }
    }
    return selection;
}

template <std::size_t Index = 0, typename Candidates>
[[nodiscard]] Result<HostStep> invokeOverloadCandidate(std::size_t selected, Candidates& candidates,
                                                       std::span<const ValueView> arguments,
                                                       DecodeContext& decodeContext, EncodeContext& encodeContext) {
    if constexpr (Index == std::tuple_size_v<Candidates>) {
        return std::unexpected(decodeContext.error(ErrorCode::internal_error, "typed Host overload selection"));
    } else {
        if (selected == Index) {
            using Entry = std::tuple_element_t<Index, Candidates>;
            using Traits = typename Entry::traits_type;
            Entry& entry = std::get<Index>(candidates);
            DecodedFunctionStorage<Traits> decoded;
            if (auto status = decodeFunctionArguments<0, Traits>(decoded, arguments, decodeContext); !status) {
                return std::unexpected(std::move(status).error());
            }

            ReturnSink sink;
            if (auto status = invokeFunction<Traits>(entry.callable, decoded, sink, encodeContext,
                                                     std::make_index_sequence<Traits::arity>{});
                !status) {
                return std::unexpected(std::move(status).error());
            }
            return HostStep::completed(std::move(sink).release());
        }
        return invokeOverloadCandidate<Index + 1>(selected, candidates, arguments, decodeContext, encodeContext);
    }
}

template <typename... Entries>
    requires(sizeof...(Entries) > 0)
[[nodiscard]] HostFunction makeOverload(Entries&&... entries) {
    using Candidates = std::tuple<std::decay_t<Entries>...>;
    HostFunctionDescriptor descriptor;
    descriptor.signatures.reserve(sizeof...(Entries));
    (descriptor.signatures.push_back(makeFunctionSignature<typename std::decay_t<Entries>::traits_type>()), ...);
    finalizeCompatibilityIdentity(descriptor);
    return HostFunction(std::move(descriptor), [candidates = Candidates(std::forward<Entries>(entries)...)](
                            HostCallContext& hostContext,
                            std::span<const ValueView> arguments) mutable -> Result<HostStep> {
        DecodeContext decodeContext = DecodeContext::fromHostCallContext(hostContext);
        EncodeContext encodeContext = EncodeContext::fromHostCallContext(hostContext);
        if (auto status = decodeContext.validateArgumentCount(arguments.size()); !status) {
            return std::unexpected(std::move(status).error());
        }
        if (hostContext.argumentCount() != arguments.size()) {
            return std::unexpected(
                decodeContext.error(ErrorCode::invalid_argument, "typed Host overload argument arity"));
        }

        try {
            const OverloadSelection selection = selectOverloadCandidate<Candidates>(
                arguments, decodeContext, std::make_index_sequence<sizeof...(Entries)>{});
            if (!selection.hasArity) {
                return std::unexpected(
                    decodeContext.error(ErrorCode::invalid_argument, "typed Host overload argument arity"));
            }
            if (!selection.hasMatch) {
                return std::unexpected(
                    decodeContext.error(ErrorCode::unsupported_value, "typed Host overload has no match"));
            }
            if (selection.ambiguous) {
                return std::unexpected(
                    decodeContext.error(ErrorCode::ambiguous_overload, "typed Host overload is ambiguous"));
            }
            return invokeOverloadCandidate(selection.candidate, candidates, arguments, decodeContext, encodeContext);
        } catch (const std::bad_alloc&) {
            return std::unexpected(encodeContext.error(ErrorCode::resource_limit, "typed Host overload allocation",
                                                       StopReason::memory_limit));
        } catch (const std::exception& error) {
            return std::unexpected(
                encodeContext.error(ErrorCode::internal_error, error.what(), StopReason::runtime_fault));
        } catch (...) {
            return std::unexpected(encodeContext.error(ErrorCode::internal_error,
                                                       "typed Host overload threw a non-standard exception",
                                                       StopReason::runtime_fault));
        }
    });
}

template <typename Function>
concept InferredOverloadFunction =
    FunctionTraitsAvailable<Function> && BindableFunction<std::decay_t<Function>, FunctionTraits<Function>>;

template <typename Function, typename Signature>
concept ExplicitOverloadFunction =
    std::is_function_v<Signature> && FunctionTraitsAvailable<std::decay_t<Function>, Signature> &&
    BindableFunction<std::decay_t<Function>, FunctionTraits<std::decay_t<Function>, Signature>>;

template <typename Signatures, typename Functions, std::size_t... Indices>
[[nodiscard]] consteval bool explicitOverloadFunctionsBindable(std::index_sequence<Indices...>) {
    return (
        ExplicitOverloadFunction<std::tuple_element_t<Indices, Functions>, std::tuple_element_t<Indices, Signatures>> &&
        ...);
}

template <typename Signatures, typename Functions, std::size_t... Indices>
[[nodiscard]] HostFunction makeExplicitOverload(Functions&& functions, std::index_sequence<Indices...>) {
    return makeOverload(
        OverloadEntry<std::decay_t<std::tuple_element_t<Indices, std::remove_reference_t<Functions>>>,
                      FunctionTraits<std::decay_t<std::tuple_element_t<Indices, std::remove_reference_t<Functions>>>,
                                     std::tuple_element_t<Indices, Signatures>>>{
            std::decay_t<std::tuple_element_t<Indices, std::remove_reference_t<Functions>>>(
                std::get<Indices>(std::forward<Functions>(functions)))}...);
}

} // namespace detail

/** Build a deterministic overload set from uniquely describable callables. */
template <typename ExplicitArgumentGuard = void, typename... Functions>
    requires std::same_as<ExplicitArgumentGuard, void> && (sizeof...(Functions) > 0) &&
             (detail::InferredOverloadFunction<Functions> && ...)
[[nodiscard]] HostFunction overload(Functions&&... functionValues) {
    return detail::makeOverload(detail::OverloadEntry<std::decay_t<Functions>, FunctionTraits<Functions>>{
        std::decay_t<Functions>(std::forward<Functions>(functionValues))}...);
}

/** Build an overload set using one exact signature for each generic or overloaded callable. */
template <typename... Signatures, typename... Functions>
    requires(sizeof...(Signatures) > 0) && (sizeof...(Signatures) == sizeof...(Functions)) &&
            (!(std::is_pointer_v<std::remove_cvref_t<Functions>> && ...)) &&
            (detail::explicitOverloadFunctionsBindable<std::tuple<Signatures...>, std::tuple<Functions...>>(
                std::index_sequence_for<Signatures...>{}))
[[nodiscard]] HostFunction overload(Functions&&... functionValues) {
    auto functions = std::forward_as_tuple(std::forward<Functions>(functionValues)...);
    return detail::makeExplicitOverload<std::tuple<Signatures...>>(std::move(functions),
                                                                   std::index_sequence_for<Signatures...>{});
}

/** Contextually select overloaded free functions using their exact signatures. */
template <typename... Signatures>
    requires(sizeof...(Signatures) > 0) && (std::is_function_v<Signatures> && ...) &&
            (detail::explicitOverloadFunctionsBindable<std::tuple<Signatures...>,
                                                       std::tuple<std::add_pointer_t<Signatures>...>>(
                std::index_sequence_for<Signatures...>{}))
[[nodiscard]] HostFunction overload(std::add_pointer_t<Signatures>... functionValues) {
    auto functions = std::tuple<std::add_pointer_t<Signatures>...>{functionValues...};
    return detail::makeExplicitOverload<std::tuple<Signatures...>>(std::move(functions),
                                                                   std::index_sequence_for<Signatures...>{});
}

} // namespace luax::bind
