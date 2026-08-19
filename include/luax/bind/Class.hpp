#pragma once

#include <luax/bind/Function.hpp>

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <exception>
#include <expected>
#include <functional>
#include <memory>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace luax::bind {

/** Host specialization point that assigns a stable TypeTag to a bound C++ object type. */
template <typename T> struct ObjectHandleTraits;

enum class ObjectHandleCategory : std::uint8_t {
    actor,
    shared_service,
    immutable_resource,
};

template <typename T, ObjectHandleCategory Category> class ObjectHandleValue {
public:
    using object_type = T;
    static constexpr ObjectHandleCategory category = Category;

    ObjectHandleValue() noexcept = default;
    explicit ObjectHandleValue(ObjectHandle handle) noexcept : handle_(handle) {}

    [[nodiscard]] const ObjectHandle& handle() const noexcept {
        return handle_;
    }

    friend constexpr bool operator==(const ObjectHandleValue&, const ObjectHandleValue&) noexcept = default;

private:
    ObjectHandle handle_;
};

template <typename T> using ActorObjectHandle = ObjectHandleValue<T, ObjectHandleCategory::actor>;
template <typename T> using SharedServiceHandle = ObjectHandleValue<T, ObjectHandleCategory::shared_service>;
template <typename T> using ImmutableResourceHandle = ObjectHandleValue<T, ObjectHandleCategory::immutable_resource>;

struct ClassOptions {
    std::uint32_t ownerShard = 0;
    std::uint32_t moduleEpoch = 0;
    std::uint64_t capability = 0;
};

namespace detail {

template <typename T>
concept RegisteredObjectType = requires {
    { ObjectHandleTraits<std::remove_cv_t<T>>::type } -> std::convertible_to<TypeTag>;
};

template <typename T> struct ApprovedObjectHandleTraits {
    static constexpr bool value = false;
};

template <typename T, ObjectHandleCategory Category>
struct ApprovedObjectHandleTraits<ObjectHandleValue<T, Category>> {
    static constexpr bool value = RegisteredObjectType<T>;
    using object_type = T;
    static constexpr ObjectHandleCategory category = Category;
    static constexpr TypeTag type = ObjectHandleTraits<std::remove_cv_t<T>>::type;
    using resolved_type = std::conditional_t<Category == ObjectHandleCategory::immutable_resource, const T, T>;
};

template <typename T> struct ResultValueTraits {
    static constexpr bool value = false;
    using value_type = std::remove_cvref_t<T>;
};

template <typename T> struct ResultValueTraits<std::expected<T, Error>> {
    static constexpr bool value = true;
    using value_type = T;
};

template <typename Return, typename Handle>
concept ObjectFactoryReturn =
    std::same_as<std::remove_cvref_t<Return>, Handle> ||
    (ResultValueTraits<std::remove_cvref_t<Return>>::value &&
     std::same_as<typename ResultValueTraits<std::remove_cvref_t<Return>>::value_type, Handle>);

template <typename Return> struct SinglePropertyValue {
    using type = std::remove_cvref_t<Return>;
    static constexpr bool value = !std::is_void_v<type> && !TupleDescriptorTraits<type>::value;
};

template <typename T> struct SinglePropertyValue<std::expected<T, Error>> : SinglePropertyValue<T> {};

template <typename Return>
inline constexpr bool SetterReturn = std::is_void_v<Return> || std::same_as<std::remove_cvref_t<Return>, Status>;

template <typename Handle>
concept ApprovedObjectHandle = ApprovedObjectHandleTraits<std::remove_cvref_t<Handle>>::value;

template <ApprovedObjectHandle Handle> struct ClassState {
    using handle_type = std::remove_cvref_t<Handle>;
    using traits = ApprovedObjectHandleTraits<handle_type>;
    using resolved_type = typename traits::resolved_type;
    using resolver_type =
        std::move_only_function<Result<std::reference_wrapper<resolved_type>>(const handle_type&)>;

    HostClassDescriptor descriptor;
    resolver_type resolver;

    [[nodiscard]] Result<std::reference_wrapper<resolved_type>>
    resolve(HostCallContext& context, const handle_type& typed) noexcept {
        DecodeContext errorContext = DecodeContext::fromHostCallContext(context);
        const ObjectHandle& handle = typed.handle();
        if (!handle.structurallyValid()) {
            return std::unexpected(errorContext.error(ErrorCode::stale_handle,
                                                      "Host object handle is structurally stale"));
        }
        if (handle.type != descriptor.type) {
            return std::unexpected(errorContext.error(ErrorCode::unsupported_value,
                                                      "Host object type does not match class"));
        }
        if (handle.ownerShard != descriptor.ownerShard) {
            return std::unexpected(errorContext.error(ErrorCode::wrong_thread,
                                                      "Host object belongs to a different owner shard"));
        }
        if (handle.moduleEpoch != descriptor.moduleEpoch) {
            return std::unexpected(errorContext.error(ErrorCode::stale_handle,
                                                      "Host object module epoch is stale"));
        }
        if ((handle.capabilityMask & descriptor.capability) != descriptor.capability ||
            context.descriptor().capability != descriptor.capability) {
            return std::unexpected(errorContext.error(ErrorCode::invalid_state,
                                                      "Host object capability is not granted"));
        }
        if (auto status = context.consumeNativeWork(); !status) {
            return std::unexpected(std::move(status).error());
        }
        try {
            Result<std::reference_wrapper<resolved_type>> resolved = resolver(typed);
            if (!resolved) {
                return std::unexpected(std::move(resolved).error());
            }
            return *resolved;
        } catch (const std::bad_alloc&) {
            return std::unexpected(errorContext.error(ErrorCode::resource_limit,
                                                      "Host object resolver allocation failed",
                                                      StopReason::memory_limit));
        } catch (const std::exception& error) {
            return std::unexpected(errorContext.error(ErrorCode::internal_error, error.what(),
                                                      StopReason::runtime_fault));
        } catch (...) {
            return std::unexpected(errorContext.error(ErrorCode::internal_error,
                                                      "Host object resolver threw a non-standard exception",
                                                      StopReason::runtime_fault));
        }
    }
};

template <typename Handle, typename MemberTraits> struct ObjectMemberTraits {
    using return_type = typename MemberTraits::return_type;
    using argument_types = decltype(std::tuple_cat(std::declval<std::tuple<Handle>>(),
                                                   std::declval<typename MemberTraits::argument_types>()));
    static constexpr std::size_t arity = MemberTraits::arity + 1;
    template <std::size_t Index> using argument_type = std::tuple_element_t<Index, argument_types>;
};

template <typename Handle, typename Member> struct ObjectFieldTraits {
    using return_type = const Member&;
    static constexpr std::size_t arity = 1;
    template <std::size_t Index> using argument_type = std::tuple_element_t<Index, std::tuple<Handle>>;
};

template <typename Handle, typename Member>
concept BindableObjectMember = ApprovedObjectHandle<Handle> && FunctionTraitsAvailable<Member> &&
                               FunctionTraits<Member>::is_member_function &&
                               std::same_as<std::remove_cv_t<typename FunctionTraits<Member>::class_type>,
                                            std::remove_cv_t<typename ApprovedObjectHandleTraits<Handle>::object_type>> &&
                               (!FunctionTraits<Member>::is_volatile) &&
                               FunctionTraits<Member>::ref_qualifier != MemberFunctionRefQualifier::rvalue &&
                               (ApprovedObjectHandleTraits<Handle>::category !=
                                    ObjectHandleCategory::immutable_resource ||
                                FunctionTraits<Member>::is_const) &&
                               functionArgumentsDecodable<FunctionTraits<Member>>(
                                   std::make_index_sequence<FunctionTraits<Member>::arity>{}) &&
                               functionReturnEncodable<typename FunctionTraits<Member>::return_type>;

template <typename MemberTraits, typename BoundTraits, typename Member, typename Object, std::size_t... Indices>
[[nodiscard]] Status invokeObjectMember(Member member, Object& object, DecodedFunctionStorage<BoundTraits>& decoded,
                                        ReturnSink& sink, EncodeContext& context,
                                        std::index_sequence<Indices...>) {
    if constexpr (std::is_void_v<typename MemberTraits::return_type>) {
        std::invoke(member, object,
                    forwardDecodedArgument<typename MemberTraits::template argument_type<Indices>>(
                        *std::get<Indices + 1>(decoded))...);
        return encodeReturn(sink, context);
    } else {
        decltype(auto) returned = std::invoke(
            member, object,
            forwardDecodedArgument<typename MemberTraits::template argument_type<Indices>>(
                *std::get<Indices + 1>(decoded))...);
        return encodeReturn(sink, std::forward<decltype(returned)>(returned), context);
    }
}

template <typename Handle, typename Member>
    requires BindableObjectMember<Handle, Member>
[[nodiscard]] HostFunction makeObjectMember(std::shared_ptr<ClassState<Handle>> state, Member member) {
    using MemberTraits = FunctionTraits<Member>;
    using BoundTraits = ObjectMemberTraits<Handle, MemberTraits>;
    return HostFunction(
        makeFunctionDescriptor<BoundTraits>(),
        [state = std::move(state), member](HostCallContext& hostContext,
                                           std::span<const ValueView> arguments) mutable -> Result<HostStep> {
            DecodeContext decodeContext = DecodeContext::fromHostCallContext(hostContext);
            EncodeContext encodeContext = EncodeContext::fromHostCallContext(hostContext);
            if (auto status = decodeContext.validateArgumentCount(arguments.size()); !status) {
                return std::unexpected(std::move(status).error());
            }
            if (hostContext.argumentCount() != arguments.size() || arguments.size() != BoundTraits::arity) {
                return std::unexpected(
                    decodeContext.error(ErrorCode::invalid_argument, "bound object member argument arity"));
            }

            try {
                DecodedFunctionStorage<BoundTraits> decoded;
                if (auto status = decodeFunctionArguments<0, BoundTraits>(decoded, arguments, decodeContext);
                    !status) {
                    return std::unexpected(std::move(status).error());
                }
                auto resolved = state->resolve(hostContext, *std::get<0>(decoded));
                if (!resolved) {
                    return std::unexpected(std::move(resolved).error());
                }
                ReturnSink sink;
                if (auto status = invokeObjectMember<MemberTraits, BoundTraits>(
                        member, resolved->get(), decoded, sink, encodeContext,
                        std::make_index_sequence<MemberTraits::arity>{});
                    !status) {
                    return std::unexpected(std::move(status).error());
                }
                return HostStep::completed(std::move(sink).release());
            } catch (const std::bad_alloc&) {
                return std::unexpected(encodeContext.error(ErrorCode::resource_limit, "bound object allocation",
                                                           StopReason::memory_limit));
            } catch (const std::exception& error) {
                return std::unexpected(
                    encodeContext.error(ErrorCode::internal_error, error.what(), StopReason::runtime_fault));
            } catch (...) {
                return std::unexpected(encodeContext.error(ErrorCode::internal_error,
                                                           "bound object member threw a non-standard exception",
                                                           StopReason::runtime_fault));
            }
        });
}

template <typename Traits, typename Callable, std::size_t... Indices>
[[nodiscard]] decltype(auto) invokeDecodedFactory(Callable& callable, DecodedFunctionStorage<Traits>& decoded,
                                                  std::index_sequence<Indices...>) {
    return std::invoke(
        callable,
        forwardDecodedArgument<typename Traits::template argument_type<Indices>>(*std::get<Indices>(decoded))...);
}

template <typename Handle, typename Factory>
    requires FunctionTraitsAvailable<Factory> &&
             BindableFunction<std::decay_t<Factory>, FunctionTraits<Factory>> &&
             ObjectFactoryReturn<typename FunctionTraits<Factory>::return_type, Handle>
[[nodiscard]] HostFunction makeObjectFactory(std::shared_ptr<ClassState<Handle>> state, Factory&& factory) {
    using Callable = std::decay_t<Factory>;
    using Traits = FunctionTraits<Factory>;
    return HostFunction(
        makeFunctionDescriptor<Traits>(),
        [state = std::move(state), callable = Callable(std::forward<Factory>(factory))](
            HostCallContext& hostContext, std::span<const ValueView> arguments) mutable -> Result<HostStep> {
            DecodeContext decodeContext = DecodeContext::fromHostCallContext(hostContext);
            EncodeContext encodeContext = EncodeContext::fromHostCallContext(hostContext);
            if (auto status = decodeContext.validateArgumentCount(arguments.size()); !status) {
                return std::unexpected(std::move(status).error());
            }
            if (hostContext.argumentCount() != arguments.size() || arguments.size() != Traits::arity) {
                return std::unexpected(
                    decodeContext.error(ErrorCode::invalid_argument, "bound object factory argument arity"));
            }

            try {
                DecodedFunctionStorage<Traits> decoded;
                if (auto status = decodeFunctionArguments<0, Traits>(decoded, arguments, decodeContext); !status) {
                    return std::unexpected(std::move(status).error());
                }
                auto returned = invokeDecodedFactory<Traits>(
                    callable, decoded, std::make_index_sequence<Traits::arity>{});
                if constexpr (ResultValueTraits<std::remove_cvref_t<decltype(returned)>>::value) {
                    if (returned) {
                        if (auto resolved = state->resolve(hostContext, *returned); !resolved) {
                            return std::unexpected(std::move(resolved).error());
                        }
                    }
                } else if (auto resolved = state->resolve(hostContext, returned); !resolved) {
                    return std::unexpected(std::move(resolved).error());
                }

                ReturnSink sink;
                if (auto status = encodeReturn(sink, std::move(returned), encodeContext); !status) {
                    return std::unexpected(std::move(status).error());
                }
                return HostStep::completed(std::move(sink).release());
            } catch (const std::bad_alloc&) {
                return std::unexpected(encodeContext.error(ErrorCode::resource_limit, "bound factory allocation",
                                                           StopReason::memory_limit));
            } catch (const std::exception& error) {
                return std::unexpected(
                    encodeContext.error(ErrorCode::internal_error, error.what(), StopReason::runtime_fault));
            } catch (...) {
                return std::unexpected(encodeContext.error(ErrorCode::internal_error,
                                                           "bound factory threw a non-standard exception",
                                                           StopReason::runtime_fault));
            }
        });
}

template <typename Handle, typename Member, typename Class>
    requires ApprovedObjectHandle<Handle> &&
             std::same_as<std::remove_cv_t<Class>,
                          std::remove_cv_t<typename ApprovedObjectHandleTraits<Handle>::object_type>> &&
             functionReturnEncodable<const Member&>
[[nodiscard]] HostFunction makeObjectField(std::shared_ptr<ClassState<Handle>> state, Member Class::*field) {
    using FieldTraits = ObjectFieldTraits<Handle, Member>;
    return HostFunction(
        makeFunctionDescriptor<FieldTraits>(),
        [state = std::move(state), field](HostCallContext& hostContext,
                                          std::span<const ValueView> arguments) -> Result<HostStep> {
            DecodeContext decodeContext = DecodeContext::fromHostCallContext(hostContext);
            EncodeContext encodeContext = EncodeContext::fromHostCallContext(hostContext);
            if (arguments.size() != 1 || hostContext.argumentCount() != 1) {
                return std::unexpected(
                    decodeContext.error(ErrorCode::invalid_argument, "bound object field argument arity"));
            }
            auto decoded = decodeValue<Handle>(arguments.front(), decodeContext);
            if (!decoded) {
                return std::unexpected(std::move(decoded).error());
            }
            auto resolved = state->resolve(hostContext, *decoded);
            if (!resolved) {
                return std::unexpected(std::move(resolved).error());
            }
            try {
                ReturnSink sink;
                if (auto status = encodeReturn(sink, resolved->get().*field, encodeContext); !status) {
                    return std::unexpected(std::move(status).error());
                }
                return HostStep::completed(std::move(sink).release());
            } catch (const std::bad_alloc&) {
                return std::unexpected(encodeContext.error(ErrorCode::resource_limit, "bound field allocation",
                                                           StopReason::memory_limit));
            } catch (const std::exception& error) {
                return std::unexpected(
                    encodeContext.error(ErrorCode::internal_error, error.what(), StopReason::runtime_fault));
            } catch (...) {
                return std::unexpected(encodeContext.error(ErrorCode::internal_error,
                                                           "bound field threw a non-standard exception",
                                                           StopReason::runtime_fault));
            }
        });
}

[[nodiscard]] inline std::uint64_t hashText(std::uint64_t hash, std::string_view text) noexcept {
    hash = descriptorHashU64(hash, static_cast<std::uint64_t>(text.size()));
    for (const unsigned char byte : text) {
        hash = descriptorHashByte(hash, byte);
    }
    return hash;
}

} // namespace detail

template <typename T, ObjectHandleCategory Category>
    requires detail::RegisteredObjectType<T>
struct ValueCodec<ObjectHandleValue<T, Category>> {
    using handle_type = ObjectHandleValue<T, Category>;
    static constexpr HostValueShape descriptor_shape{HostValueShapeKind::object_handle,
                                                     ObjectHandleTraits<std::remove_cv_t<T>>::type, false};

    [[nodiscard]] static MatchRank match(ValueView value, const DecodeContext&) noexcept {
        const ObjectHandle* handle = value.objectHandleIf();
        return handle != nullptr && handle->structurallyValid() && handle->type == descriptor_shape.type
                   ? MatchRank::exact
                   : MatchRank::no_match;
    }

    [[nodiscard]] static Result<handle_type> decode(ValueView value, DecodeContext& context) noexcept {
        const ObjectHandle* handle = value.objectHandleIf();
        if (handle == nullptr) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "Host object type mismatch"));
        }
        if (!handle->structurallyValid()) {
            return std::unexpected(context.error(ErrorCode::stale_handle, "Host object handle is stale"));
        }
        if (handle->type != descriptor_shape.type) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "Host object type mismatch"));
        }
        return handle_type(*handle);
    }

    [[nodiscard]] static Status encode(ReturnSink& sink, const handle_type& value,
                                       EncodeContext& context) noexcept {
        if (!value.handle().structurallyValid()) {
            return std::unexpected(context.error(ErrorCode::stale_handle, "Host object handle is stale"));
        }
        if (value.handle().type != descriptor_shape.type) {
            return std::unexpected(context.error(ErrorCode::unsupported_value, "Host object type mismatch"));
        }
        return sink.push(OwnedValue::objectHandle(value.handle()), context);
    }
};

template <typename Handle>
    requires detail::ApprovedObjectHandle<Handle>
class ClassBuilder {
public:
    using handle_type = std::remove_cvref_t<Handle>;
    using state_type = detail::ClassState<handle_type>;
    using resolved_type = typename state_type::resolved_type;

    template <typename Resolver>
        requires std::same_as<std::invoke_result_t<Resolver&, const handle_type&>,
                              Result<std::reference_wrapper<resolved_type>>>
    ClassBuilder(std::string name, ClassOptions options, Resolver&& resolver)
        : state_(std::make_shared<state_type>()) {
        state_->descriptor.name = std::move(name);
        state_->descriptor.type = detail::ApprovedObjectHandleTraits<handle_type>::type;
        state_->descriptor.ownerShard = options.ownerShard;
        state_->descriptor.moduleEpoch = options.moduleEpoch;
        state_->descriptor.capability = options.capability;
        state_->resolver = typename state_type::resolver_type(std::forward<Resolver>(resolver));
    }

    ClassBuilder(const ClassBuilder&) = delete;
    ClassBuilder& operator=(const ClassBuilder&) = delete;
    ClassBuilder(ClassBuilder&&) noexcept = default;
    ClassBuilder& operator=(ClassBuilder&&) noexcept = default;

    template <typename Factory>
        requires FunctionTraitsAvailable<Factory> &&
                 detail::BindableFunction<std::decay_t<Factory>, FunctionTraits<Factory>> &&
                 detail::ObjectFactoryReturn<typename FunctionTraits<Factory>::return_type, handle_type>
    ClassBuilder& factory(std::string name, Factory&& callable) {
        members_.emplace_back(std::move(name), HostClassMemberKind::factory,
                              detail::makeObjectFactory<handle_type>(state_, std::forward<Factory>(callable)));
        return *this;
    }

    template <typename Factory>
        requires FunctionTraitsAvailable<Factory> &&
                 detail::BindableFunction<std::decay_t<Factory>, FunctionTraits<Factory>> &&
                 detail::ObjectFactoryReturn<typename FunctionTraits<Factory>::return_type, handle_type>
    ClassBuilder& constructor(Factory&& callable) {
        return factory("new", std::forward<Factory>(callable));
    }

    template <typename Member>
        requires detail::BindableObjectMember<handle_type, Member>
    ClassBuilder& method(std::string name, Member member) {
        members_.emplace_back(std::move(name), HostClassMemberKind::method,
                              detail::makeObjectMember<handle_type>(state_, member));
        return *this;
    }

    template <typename Member, typename Class>
        requires std::same_as<std::remove_cv_t<Class>,
                              std::remove_cv_t<typename state_type::traits::object_type>> &&
                 detail::functionReturnEncodable<const Member&>
    ClassBuilder& field(std::string name, Member Class::*field) {
        members_.emplace_back(std::move(name), HostClassMemberKind::readonly_field,
                              detail::makeObjectField<handle_type>(state_, field));
        return *this;
    }

    template <typename Getter>
        requires detail::BindableObjectMember<handle_type, Getter> && (FunctionTraits<Getter>::arity == 0) &&
                 detail::SinglePropertyValue<
                     std::remove_cvref_t<typename FunctionTraits<Getter>::return_type>>::value
    ClassBuilder& property(std::string name, Getter getter) {
        members_.emplace_back(std::move(name), HostClassMemberKind::readonly_field,
                              detail::makeObjectMember<handle_type>(state_, getter));
        return *this;
    }

    template <typename Getter, typename Setter>
        requires detail::BindableObjectMember<handle_type, Getter> &&
                 detail::BindableObjectMember<handle_type, Setter> && (FunctionTraits<Getter>::arity == 0) &&
                 (FunctionTraits<Setter>::arity == 1) &&
                 detail::SinglePropertyValue<
                     std::remove_cvref_t<typename FunctionTraits<Getter>::return_type>>::value &&
                 std::same_as<
                     std::remove_cvref_t<typename detail::SinglePropertyValue<
                         std::remove_cvref_t<typename FunctionTraits<Getter>::return_type>>::type>,
                     std::remove_cvref_t<typename FunctionTraits<Setter>::template argument_type<0>>> &&
                 detail::SetterReturn<typename FunctionTraits<Setter>::return_type>
    ClassBuilder& property(std::string name, Getter getter, Setter setter) {
        members_.emplace_back(std::move(name), HostClassMemberKind::property,
                              detail::makeObjectMember<handle_type>(state_, getter),
                              detail::makeObjectMember<handle_type>(state_, setter));
        return *this;
    }

    [[nodiscard]] HostClass build() {
        std::vector<std::uint64_t> memberIdentities;
        memberIdentities.reserve(members_.size());
        for (const HostClassMember& member : members_) {
            std::uint64_t hash = detail::hashText(1469598103934665603ULL, member.name());
            hash = detail::descriptorHashByte(hash, static_cast<std::uint8_t>(member.kind()));
            hash = detail::descriptorHashU64(hash, member.function().descriptor().compatibilityIdentity);
            hash = detail::descriptorHashU64(hash, member.setter().descriptor().compatibilityIdentity);
            memberIdentities.push_back(hash);
        }
        std::sort(memberIdentities.begin(), memberIdentities.end());
        std::uint64_t identity = detail::hashText(1469598103934665603ULL, state_->descriptor.name);
        identity = detail::descriptorHashU64(identity, state_->descriptor.type.id);
        identity = detail::descriptorHashU64(identity, state_->descriptor.type.version);
        identity = detail::descriptorHashU64(identity, state_->descriptor.capability);
        for (const std::uint64_t member : memberIdentities) {
            identity = detail::descriptorHashU64(identity, member);
        }
        state_->descriptor.compatibilityIdentity = identity == 0 ? 1 : identity;

        HostClass result(state_->descriptor);
        for (HostClassMember& member : members_) {
            result.add(std::move(member));
        }
        members_.clear();
        return result;
    }

private:
    std::shared_ptr<state_type> state_;
    std::vector<HostClassMember> members_;
};

template <typename Handle, typename Resolver>
    requires detail::ApprovedObjectHandle<Handle> &&
             std::same_as<std::invoke_result_t<Resolver&, const std::remove_cvref_t<Handle>&>,
                          Result<std::reference_wrapper<
                              typename detail::ApprovedObjectHandleTraits<std::remove_cvref_t<Handle>>::resolved_type>>>
[[nodiscard]] ClassBuilder<std::remove_cvref_t<Handle>> class_(std::string name, ClassOptions options,
                                                               Resolver&& resolver) {
    return ClassBuilder<std::remove_cvref_t<Handle>>(std::move(name), options, std::forward<Resolver>(resolver));
}

} // namespace luax::bind
