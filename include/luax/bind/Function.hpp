#pragma once

#include <luax/bind/FunctionTraits.hpp>
#include <luax/bind/ReturnCodec.hpp>

#include <luax/Isolate.hpp>

#include <concepts>
#include <cstddef>
#include <exception>
#include <functional>
#include <new>
#include <optional>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace luax::bind {

namespace detail {

template <typename Traits, std::size_t... Indices>
[[nodiscard]] consteval bool functionArgumentsDecodable(std::index_sequence<Indices...>) {
    return (ValueDecodable<typename Traits::template argument_type<Indices>> && ...);
}

template <typename Return>
inline constexpr bool functionReturnEncodable = [] {
    if constexpr (std::is_void_v<Return>) {
        return true;
    } else {
        return requires(ReturnSink& sink, EncodeContext& context) {
            { encodeReturn(sink, std::declval<Return>(), context) } noexcept -> std::same_as<Status>;
        };
    }
}();

template <typename Callable, typename Traits, std::size_t... Indices>
[[nodiscard]] consteval bool functionInvocableAsLvalue(std::index_sequence<Indices...>) {
    if constexpr (requires {
                      typename std::invoke_result_t<Callable&, typename Traits::template argument_type<Indices>...>;
                  }) {
        return std::same_as<std::invoke_result_t<Callable&, typename Traits::template argument_type<Indices>...>,
                            typename Traits::return_type>;
    }
    return false;
}

template <typename Callable, typename Traits>
concept BindableFunction =
    (!Traits::is_member_function) && functionArgumentsDecodable<Traits>(std::make_index_sequence<Traits::arity>{}) &&
    functionReturnEncodable<typename Traits::return_type> &&
    functionInvocableAsLvalue<Callable, Traits>(std::make_index_sequence<Traits::arity>{});

template <typename Traits, std::size_t... Indices>
[[nodiscard]] auto makeDecodedFunctionStorage(std::index_sequence<Indices...>)
    -> std::tuple<std::optional<std::remove_cvref_t<typename Traits::template argument_type<Indices>>>...>;

template <typename Traits>
using DecodedFunctionStorage = decltype(makeDecodedFunctionStorage<Traits>(std::make_index_sequence<Traits::arity>{}));

template <std::size_t Index = 0, typename Traits>
[[nodiscard]] Status decodeFunctionArguments(DecodedFunctionStorage<Traits>& storage,
                                             std::span<const ValueView> arguments, DecodeContext& context) {
    if constexpr (Index == Traits::arity) {
        return {};
    } else {
        using Argument = typename Traits::template argument_type<Index>;
        auto decoded = decodeValue<Argument>(arguments[Index], context);
        if (!decoded) {
            return std::unexpected(std::move(decoded).error());
        }
        std::get<Index>(storage).emplace(std::move(*decoded));
        return decodeFunctionArguments<Index + 1, Traits>(storage, arguments, context);
    }
}

template <typename Parameter, typename Value>
[[nodiscard]] decltype(auto) forwardDecodedArgument(Value& value) noexcept {
    if constexpr (std::is_lvalue_reference_v<Parameter>) {
        return static_cast<Parameter>(value);
    } else {
        return static_cast<std::remove_reference_t<Parameter>&&>(value);
    }
}

template <typename Traits, typename Callable, std::size_t... Indices>
[[nodiscard]] Status invokeFunction(Callable& callable, DecodedFunctionStorage<Traits>& storage, ReturnSink& sink,
                                    EncodeContext& context, std::index_sequence<Indices...>) {
    if constexpr (std::is_void_v<typename Traits::return_type>) {
        std::invoke(callable, forwardDecodedArgument<typename Traits::template argument_type<Indices>>(
                                  *std::get<Indices>(storage))...);
        return encodeReturn(sink, context);
    } else {
        decltype(auto) returned = std::invoke(
            callable,
            forwardDecodedArgument<typename Traits::template argument_type<Indices>>(*std::get<Indices>(storage))...);
        return encodeReturn(sink, std::forward<decltype(returned)>(returned), context);
    }
}

template <typename Traits, typename Function>
    requires BindableFunction<std::decay_t<Function>, Traits>
[[nodiscard]] HostFunction makeFunction(Function&& functionValue) {
    using Callable = std::decay_t<Function>;
    return HostFunction(
        [callable = Callable(std::forward<Function>(functionValue))](
            HostCallContext& hostContext, std::span<const ValueView> arguments) mutable -> Result<HostStep> {
            DecodeContext decodeContext = DecodeContext::fromHostCallContext(hostContext);
            EncodeContext encodeContext = EncodeContext::fromHostCallContext(hostContext);
            if (auto status = decodeContext.validateArgumentCount(arguments.size()); !status) {
                return std::unexpected(std::move(status).error());
            }
            if (hostContext.argumentCount() != arguments.size() || arguments.size() != Traits::arity) {
                return std::unexpected(
                    decodeContext.error(ErrorCode::invalid_argument, "typed Host function argument arity"));
            }

            try {
                DecodedFunctionStorage<Traits> decoded;
                if (auto status = decodeFunctionArguments<0, Traits>(decoded, arguments, decodeContext); !status) {
                    return std::unexpected(std::move(status).error());
                }

                ReturnSink sink;
                if (auto status = invokeFunction<Traits>(callable, decoded, sink, encodeContext,
                                                         std::make_index_sequence<Traits::arity>{});
                    !status) {
                    return std::unexpected(std::move(status).error());
                }
                return HostStep::completed(std::move(sink).release());
            } catch (const std::bad_alloc&) {
                return std::unexpected(
                    encodeContext.error(ErrorCode::resource_limit, "typed Host allocation", StopReason::memory_limit));
            } catch (const std::exception& error) {
                return std::unexpected(
                    encodeContext.error(ErrorCode::internal_error, error.what(), StopReason::runtime_fault));
            } catch (...) {
                return std::unexpected(encodeContext.error(ErrorCode::internal_error,
                                                           "typed Host callable threw a non-standard exception",
                                                           StopReason::runtime_fault));
            }
        });
}

template <typename... Results>
concept CallResultsDecodable =
    ((!std::is_reference_v<Results> && ValueDecodable<Results> && !valueDecodeBorrows<Results>) && ...);

template <typename... Results> struct CallAsValue;

template <> struct CallAsValue<> {
    using type = void;
};

template <typename Result> struct CallAsValue<Result> {
    using type = std::remove_cv_t<Result>;
};

template <typename First, typename Second, typename... Rest> struct CallAsValue<First, Second, Rest...> {
    using type = std::tuple<std::remove_cv_t<First>, std::remove_cv_t<Second>, std::remove_cv_t<Rest>...>;
};

template <typename... Results> using CallAsValueT = typename CallAsValue<Results...>::type;

template <typename... Results> using DecodedCallStorage = std::tuple<std::optional<std::remove_cv_t<Results>>...>;

template <std::size_t Index = 0, typename... Results>
[[nodiscard]] Status decodeCallResults(DecodedCallStorage<Results...>& storage, std::span<const OwnedValue> values,
                                       DecodeContext& context) {
    if constexpr (Index == sizeof...(Results)) {
        return {};
    } else {
        using ResultValue = std::tuple_element_t<Index, std::tuple<Results...>>;
        auto decoded = decodeValue<ResultValue>(values[Index].view(), context);
        if (!decoded) {
            return std::unexpected(std::move(decoded).error());
        }
        std::get<Index>(storage).emplace(std::move(*decoded));
        return decodeCallResults<Index + 1, Results...>(storage, values, context);
    }
}

template <typename... Results, std::size_t... Indices>
[[nodiscard]] std::tuple<std::remove_cv_t<Results>...> releaseCallResultTuple(DecodedCallStorage<Results...>& storage,
                                                                              std::index_sequence<Indices...>) {
    return std::tuple<std::remove_cv_t<Results>...>{std::move(*std::get<Indices>(storage))...};
}

template <typename Argument>
[[nodiscard]] Status encodeCallArgument(ReturnSink& sink, Argument&& argument, EncodeContext& context) noexcept {
    const ReturnSink::Checkpoint checkpoint = sink.checkpoint();
    const std::size_t before = sink.size();
    Status status = encodeValue(sink, std::forward<Argument>(argument), context);
    if (!status) {
        sink.rollback(checkpoint);
        return status;
    }
    if (sink.size() != before + 1) {
        sink.rollback(checkpoint);
        return std::unexpected(
            context.error(ErrorCode::invalid_argument, "typed call argument codec must produce one value"));
    }
    return {};
}

template <typename... Results>
[[nodiscard]] Result<CallAsValueT<Results...>> decodeTypedCallResult(CallResult&& called, DecodeContext& context) {
    if (called.values.size() != sizeof...(Results)) {
        return std::unexpected(context.error(ErrorCode::invalid_argument, "typed call result arity"));
    }

    if constexpr (sizeof...(Results) == 0) {
        return {};
    } else if constexpr (sizeof...(Results) == 1) {
        using ResultValue = std::tuple_element_t<0, std::tuple<Results...>>;
        return decodeValue<ResultValue>(called.values.front().view(), context);
    } else {
        DecodedCallStorage<Results...> decoded;
        if (auto status = decodeCallResults<0, Results...>(decoded, called.values, context); !status) {
            return std::unexpected(std::move(status).error());
        }
        return releaseCallResultTuple<Results...>(decoded, std::index_sequence_for<Results...>{});
    }
}

template <typename Target>
concept CallTarget = std::same_as<std::remove_cvref_t<Target>, FunctionHandle> ||
                     std::same_as<std::remove_cvref_t<Target>, ModuleHandle>;

template <typename... Results, CallTarget Target, typename... Arguments>
    requires CallResultsDecodable<Results...> && (ValueEncodable<Arguments> && ...)
[[nodiscard]] Result<CallAsValueT<Results...>>
callAsImpl(const Isolate& isolate, Target target, ExecutionOptions* options, Arguments&&... arguments) noexcept {
    DecodeContext decodeContext = RuntimeCallCodecAccess::resultContext();
    try {
        ReturnSink sink;
        Status status;
        if constexpr (sizeof...(Arguments) > 0) {
            EncodeContext encodeContext = RuntimeCallCodecAccess::argumentContext();
            (
                [&] {
                    if (status) {
                        status = encodeCallArgument(sink, std::forward<Arguments>(arguments), encodeContext);
                    }
                }(),
                ...);
        }
        if (!status) {
            return std::unexpected(std::move(status).error());
        }

        std::vector<OwnedValue> ownedArguments = std::move(sink).release();
        std::vector<ValueView> argumentViews;
        argumentViews.reserve(ownedArguments.size());
        for (const OwnedValue& argument : ownedArguments) {
            argumentViews.emplace_back(argument);
        }

        Result<CallResult> called = options == nullptr ? isolate.call(target, argumentViews)
                                                       : isolate.call(target, argumentViews, std::move(*options));
        if (!called) {
            return std::unexpected(std::move(called).error());
        }
        return decodeTypedCallResult<Results...>(std::move(*called), decodeContext);
    } catch (const std::bad_alloc&) {
        return std::unexpected(
            decodeContext.error(ErrorCode::resource_limit, "typed call allocation", StopReason::memory_limit));
    } catch (const std::exception& error) {
        return std::unexpected(decodeContext.error(ErrorCode::internal_error, error.what(), StopReason::runtime_fault));
    } catch (...) {
        return std::unexpected(decodeContext.error(
            ErrorCode::internal_error, "typed call failed with a non-standard exception", StopReason::runtime_fault));
    }
}

} // namespace detail

/** Lower an ordinary function, function pointer, or uniquely callable object to HostFunction. */
template <typename Function>
    requires FunctionTraitsAvailable<Function> &&
             detail::BindableFunction<std::decay_t<Function>, FunctionTraits<Function>>
[[nodiscard]] HostFunction function(Function&& functionValue) {
    return detail::makeFunction<FunctionTraits<Function>>(std::forward<Function>(functionValue));
}

/** Supply an explicit signature for a generic or overloaded function object. */
template <typename Signature, typename Function>
    requires std::is_function_v<Signature> && (!std::is_pointer_v<std::remove_cvref_t<Function>>) &&
             (!std::is_function_v<std::remove_cvref_t<Function>>) &&
             FunctionTraitsAvailable<std::decay_t<Function>, Signature> &&
             detail::BindableFunction<std::decay_t<Function>, FunctionTraits<std::decay_t<Function>, Signature>>
[[nodiscard]] HostFunction function(Function&& functionValue) {
    return detail::makeFunction<FunctionTraits<std::decay_t<Function>, Signature>>(
        std::forward<Function>(functionValue));
}

/** Contextually select an overloaded free function using an exact explicit signature. */
template <typename Signature>
    requires std::is_function_v<Signature> && FunctionTraitsAvailable<std::add_pointer_t<Signature>, Signature> &&
             detail::BindableFunction<std::add_pointer_t<Signature>,
                                      FunctionTraits<std::add_pointer_t<Signature>, Signature>>
[[nodiscard]] HostFunction function(std::add_pointer_t<Signature> functionValue) {
    return detail::makeFunction<FunctionTraits<std::add_pointer_t<Signature>, Signature>>(functionValue);
}

/** Protected typed call. One R returns Result<R>; multiple R values return Result<tuple<R...>>. */
template <typename... Results, detail::CallTarget Target, typename... Arguments>
    requires detail::CallResultsDecodable<Results...> && (ValueEncodable<Arguments> && ...)
[[nodiscard]] Result<detail::CallAsValueT<Results...>> callAs(const Isolate& isolate, Target target,
                                                              Arguments&&... arguments) noexcept {
    return detail::callAsImpl<Results...>(isolate, target, nullptr, std::forward<Arguments>(arguments)...);
}

/** Protected typed call with the existing public execution limits and observer contract. */
template <typename... Results, detail::CallTarget Target, typename... Arguments>
    requires detail::CallResultsDecodable<Results...> && (ValueEncodable<Arguments> && ...)
[[nodiscard]] Result<detail::CallAsValueT<Results...>>
callAs(const Isolate& isolate, Target target, ExecutionOptions options, Arguments&&... arguments) noexcept {
    return detail::callAsImpl<Results...>(isolate, target, std::addressof(options),
                                          std::forward<Arguments>(arguments)...);
}

} // namespace luax::bind
