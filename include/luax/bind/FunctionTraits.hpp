#pragma once

#include <luax/Types.hpp>

#include <concepts>
#include <cstddef>
#include <tuple>
#include <type_traits>

namespace luax::bind {

/** @brief Ref-qualifier carried by a member function or function object's call operator. */
enum class MemberFunctionRefQualifier {
    none,
    lvalue,
    rvalue,
};

/**
 * @brief Compile-time description of a callable.
 *
 * The one-parameter form infers ordinary functions, function pointers, uniquely callable
 * function objects and member function pointers. Generic lambdas and overloaded function
 * objects deliberately have no inferred specialization and must use
 * `FunctionTraits<Callable, Result(Arguments...)>`.
 */
template <typename Function, typename Signature = void>
struct FunctionTraits;

namespace detail {

template <typename Result, bool Noexcept, typename... Arguments>
struct FunctionSignatureTraitsBase {
    using return_type = Result;
    using argument_types = std::tuple<Arguments...>;
    using args_list = argument_types;
    using class_type = void;
    using object_type = void;
    using object_reference = void;

    template <usize Index>
    using argument_type = std::tuple_element_t<Index, argument_types>;

    static constexpr usize arity = sizeof...(Arguments);
    static constexpr bool is_noexcept = Noexcept;
    static constexpr bool is_const = false;
    static constexpr bool is_volatile = false;
    static constexpr bool is_member_function = false;
    static constexpr bool is_function_object = false;
    static constexpr bool uses_explicit_signature = false;
    static constexpr MemberFunctionRefQualifier ref_qualifier = MemberFunctionRefQualifier::none;
};

template <typename Signature>
struct FunctionSignatureTraits;

template <typename Result, typename... Arguments>
struct FunctionSignatureTraits<Result(Arguments...)> : FunctionSignatureTraitsBase<Result, false, Arguments...> {
    using signature_type = Result(Arguments...);
};

template <typename Result, typename... Arguments>
struct FunctionSignatureTraits<Result(Arguments...) noexcept>
    : FunctionSignatureTraitsBase<Result, true, Arguments...> {
    using signature_type = Result(Arguments...) noexcept;
};

template <bool Noexcept, typename Result, typename... Arguments>
struct MakeFunctionSignature {
    using type = Result(Arguments...);
};

template <typename Result, typename... Arguments>
struct MakeFunctionSignature<true, Result, Arguments...> {
    using type = Result(Arguments...) noexcept;
};

template <typename Class, bool Const, bool Volatile>
struct ApplyMemberCv;

template <typename Class>
struct ApplyMemberCv<Class, false, false> {
    using type = Class;
};

template <typename Class>
struct ApplyMemberCv<Class, true, false> {
    using type = const Class;
};

template <typename Class>
struct ApplyMemberCv<Class, false, true> {
    using type = volatile Class;
};

template <typename Class>
struct ApplyMemberCv<Class, true, true> {
    using type = const volatile Class;
};

template <typename Object, MemberFunctionRefQualifier RefQualifier>
struct ApplyMemberReference {
    using type = Object&;
};

template <typename Object>
struct ApplyMemberReference<Object, MemberFunctionRefQualifier::rvalue> {
    using type = Object&&;
};

template <typename Pointer, typename Result, typename Class, bool Const, bool Volatile,
          MemberFunctionRefQualifier RefQualifier, bool Noexcept, typename... Arguments>
struct MemberFunctionTraits
    : FunctionSignatureTraits<typename MakeFunctionSignature<Noexcept, Result, Arguments...>::type> {
    using callable_type = Pointer;
    using class_type = Class;
    using object_type = typename ApplyMemberCv<Class, Const, Volatile>::type;
    using object_reference = typename ApplyMemberReference<object_type, RefQualifier>::type;

    static constexpr bool is_const = Const;
    static constexpr bool is_volatile = Volatile;
    static constexpr bool is_member_function = true;
    static constexpr MemberFunctionRefQualifier ref_qualifier = RefQualifier;
};

template <typename Function, typename OperatorPointer>
struct FunctionObjectTraits : FunctionTraits<OperatorPointer> {
    using call_operator_traits = FunctionTraits<OperatorPointer>;
    using callable_type = Function;
    using class_type = Function;
    using object_type = typename call_operator_traits::object_type;
    using object_reference = typename call_operator_traits::object_reference;
    using call_operator_type = OperatorPointer;

    static constexpr bool is_member_function = false;
    static constexpr bool is_function_object = true;
};

template <typename Function, typename Result, typename... Arguments>
concept ExactCallable = (!std::is_member_function_pointer_v<std::remove_cvref_t<Function>>) &&
                        std::is_invocable_v<std::remove_cvref_t<Function>&, Arguments...> &&
                        std::same_as<std::invoke_result_t<std::remove_cvref_t<Function>&, Arguments...>, Result>;

template <typename Function, typename Result, typename... Arguments>
concept ExactNothrowCallable = ExactCallable<Function, Result, Arguments...> &&
                               std::is_nothrow_invocable_v<std::remove_cvref_t<Function>&, Arguments...>;

template <typename Function>
struct ExplicitCallableObject {
    using callable_type = std::remove_cvref_t<Function>;
    using class_type = std::conditional_t<std::is_class_v<callable_type>, callable_type, void>;
    using object_type = class_type;
    using object_reference = std::conditional_t<std::is_class_v<callable_type>, callable_type&, void>;
    static constexpr bool is_function_object = std::is_class_v<callable_type>;
};

} // namespace detail

template <typename Result, typename... Arguments>
struct FunctionTraits<Result(Arguments...), void> : detail::FunctionSignatureTraits<Result(Arguments...)> {
    using callable_type = Result(Arguments...);
};

template <typename Result, typename... Arguments>
struct FunctionTraits<Result(Arguments...) noexcept, void>
    : detail::FunctionSignatureTraits<Result(Arguments...) noexcept> {
    using callable_type = Result(Arguments...) noexcept;
};

template <typename Result, typename... Arguments>
struct FunctionTraits<Result (*)(Arguments...), void> : FunctionTraits<Result(Arguments...)> {
    using callable_type = Result (*)(Arguments...);
};

template <typename Result, typename... Arguments>
struct FunctionTraits<Result (*)(Arguments...) noexcept, void> : FunctionTraits<Result(Arguments...) noexcept> {
    using callable_type = Result (*)(Arguments...) noexcept;
};

template <typename Result, typename... Arguments>
struct FunctionTraits<Result (&)(Arguments...), void> : FunctionTraits<Result(Arguments...)> {
    using callable_type = Result (&)(Arguments...);
};

template <typename Result, typename... Arguments>
struct FunctionTraits<Result (&)(Arguments...) noexcept, void> : FunctionTraits<Result(Arguments...) noexcept> {
    using callable_type = Result (&)(Arguments...) noexcept;
};

template <typename Result, typename... Arguments>
struct FunctionTraits<Result (&&)(Arguments...), void> : FunctionTraits<Result(Arguments...)> {
    using callable_type = Result (&&)(Arguments...);
};

template <typename Result, typename... Arguments>
struct FunctionTraits<Result (&&)(Arguments...) noexcept, void> : FunctionTraits<Result(Arguments...) noexcept> {
    using callable_type = Result (&&)(Arguments...) noexcept;
};

#define LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(QUALIFIERS, CONST_VALUE, VOLATILE_VALUE, REF_VALUE, NOEXCEPT_VALUE)    \
    template <typename Result, typename Class, typename... Arguments>                                                  \
    struct FunctionTraits<Result (Class::*)(Arguments...) QUALIFIERS, void>                                            \
        : detail::MemberFunctionTraits<Result (Class::*)(Arguments...) QUALIFIERS, Result, Class, CONST_VALUE,         \
                                       VOLATILE_VALUE, MemberFunctionRefQualifier::REF_VALUE, NOEXCEPT_VALUE,          \
                                       Arguments...> {};

LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(, false, false, none, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(noexcept, false, false, none, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(&, false, false, lvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(& noexcept, false, false, lvalue, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(&&, false, false, rvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(&& noexcept, false, false, rvalue, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const, true, false, none, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const noexcept, true, false, none, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const&, true, false, lvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const& noexcept, true, false, lvalue, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const&&, true, false, rvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const&& noexcept, true, false, rvalue, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(volatile, false, true, none, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(volatile noexcept, false, true, none, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(volatile&, false, true, lvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(volatile& noexcept, false, true, lvalue, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(volatile&&, false, true, rvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(volatile&& noexcept, false, true, rvalue, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const volatile, true, true, none, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const volatile noexcept, true, true, none, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const volatile&, true, true, lvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const volatile& noexcept, true, true, lvalue, true)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const volatile&&, true, true, rvalue, false)
LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS(const volatile&& noexcept, true, true, rvalue, true)

#undef LUAX_BIND_DETAIL_MEMBER_FUNCTION_TRAITS

template <typename Function>
struct FunctionTraits<Function, std::void_t<decltype(&std::remove_cvref_t<Function>::operator())>>
    : detail::FunctionObjectTraits<std::remove_cvref_t<Function>,
                                   decltype(&std::remove_cvref_t<Function>::operator())> {};

template <typename Function, typename Result, typename... Arguments>
    requires detail::ExactCallable<Function, Result, Arguments...>
struct FunctionTraits<Function, Result(Arguments...)> : detail::FunctionSignatureTraits<Result(Arguments...)>,
                                                        detail::ExplicitCallableObject<Function> {
    using explicit_callable = detail::ExplicitCallableObject<Function>;
    using callable_type = typename explicit_callable::callable_type;
    using class_type = typename explicit_callable::class_type;
    using object_type = typename explicit_callable::object_type;
    using object_reference = typename explicit_callable::object_reference;

    static constexpr bool is_function_object = explicit_callable::is_function_object;
    static constexpr bool uses_explicit_signature = true;
};

template <typename Function, typename Result, typename... Arguments>
    requires detail::ExactNothrowCallable<Function, Result, Arguments...>
struct FunctionTraits<Function, Result(Arguments...) noexcept>
    : detail::FunctionSignatureTraits<Result(Arguments...) noexcept>, detail::ExplicitCallableObject<Function> {
    using explicit_callable = detail::ExplicitCallableObject<Function>;
    using callable_type = typename explicit_callable::callable_type;
    using class_type = typename explicit_callable::class_type;
    using object_type = typename explicit_callable::object_type;
    using object_reference = typename explicit_callable::object_reference;

    static constexpr bool is_function_object = explicit_callable::is_function_object;
    static constexpr bool uses_explicit_signature = true;
};

/** @brief True when `FunctionTraits<Function, Signature>` has a usable callable description. */
template <typename Function, typename Signature = void>
concept FunctionTraitsAvailable = requires {
    typename FunctionTraits<Function, Signature>::return_type;
    typename FunctionTraits<Function, Signature>::argument_types;
    typename FunctionTraits<Function, Signature>::signature_type;
    { FunctionTraits<Function, Signature>::arity } -> std::convertible_to<usize>;
};

} // namespace luax::bind
