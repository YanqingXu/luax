#include <luax/bind/Bind.hpp>

#include <concepts>
#include <cstddef>
#include <tuple>
#include <type_traits>

long freeFunction(int, const double&) noexcept;
int overloadedFunction(int) noexcept;
double overloadedFunction(double);

namespace {

using luax::bind::FunctionTraits;
using luax::bind::FunctionTraitsAvailable;
using luax::bind::MemberFunctionRefQualifier;

struct FunctionObject {
    long operator()(short) && noexcept {
        return 0;
    }
};

struct OverloadedFunctionObject {
    int operator()(int) const noexcept {
        return 0;
    }

    double operator()(double) const {
        return 0.0;
    }
};

struct QualifiedObject {};

using Member00 = int (QualifiedObject::*)(double);
using Member00N = int (QualifiedObject::*)(double) noexcept;
using Member0L = int (QualifiedObject::*)(double) &;
using Member0LN = int (QualifiedObject::*)(double) & noexcept;
using Member0R = int (QualifiedObject::*)(double) &&;
using Member0RN = int (QualifiedObject::*)(double) && noexcept;
using MemberC0 = int (QualifiedObject::*)(double) const;
using MemberC0N = int (QualifiedObject::*)(double) const noexcept;
using MemberCL = int (QualifiedObject::*)(double) const&;
using MemberCLN = int (QualifiedObject::*)(double) const& noexcept;
using MemberCR = int (QualifiedObject::*)(double) const&&;
using MemberCRN = int (QualifiedObject::*)(double) const&& noexcept;
using MemberV0 = int (QualifiedObject::*)(double) volatile;
using MemberV0N = int (QualifiedObject::*)(double) volatile noexcept;
using MemberVL = int (QualifiedObject::*)(double) volatile&;
using MemberVLN = int (QualifiedObject::*)(double) volatile& noexcept;
using MemberVR = int (QualifiedObject::*)(double) volatile&&;
using MemberVRN = int (QualifiedObject::*)(double) volatile&& noexcept;
using MemberCV0 = int (QualifiedObject::*)(double) const volatile;
using MemberCV0N = int (QualifiedObject::*)(double) const volatile noexcept;
using MemberCVL = int (QualifiedObject::*)(double) const volatile&;
using MemberCVLN = int (QualifiedObject::*)(double) const volatile& noexcept;
using MemberCVR = int (QualifiedObject::*)(double) const volatile&&;
using MemberCVRN = int (QualifiedObject::*)(double) const volatile&& noexcept;

static_assert(
    (FunctionTraitsAvailable<Member00> && FunctionTraitsAvailable<Member00N> && FunctionTraitsAvailable<Member0L> &&
     FunctionTraitsAvailable<Member0LN> && FunctionTraitsAvailable<Member0R> && FunctionTraitsAvailable<Member0RN> &&
     FunctionTraitsAvailable<MemberC0> && FunctionTraitsAvailable<MemberC0N> && FunctionTraitsAvailable<MemberCL> &&
     FunctionTraitsAvailable<MemberCLN> && FunctionTraitsAvailable<MemberCR> && FunctionTraitsAvailable<MemberCRN> &&
     FunctionTraitsAvailable<MemberV0> && FunctionTraitsAvailable<MemberV0N> && FunctionTraitsAvailable<MemberVL> &&
     FunctionTraitsAvailable<MemberVLN> && FunctionTraitsAvailable<MemberVR> && FunctionTraitsAvailable<MemberVRN> &&
     FunctionTraitsAvailable<MemberCV0> && FunctionTraitsAvailable<MemberCV0N> && FunctionTraitsAvailable<MemberCVL> &&
     FunctionTraitsAvailable<MemberCVLN> && FunctionTraitsAvailable<MemberCVR> && FunctionTraitsAvailable<MemberCVRN>));

void verifyOrdinaryFunctions() {
    using PointerTraits = FunctionTraits<decltype(&freeFunction)>;
    using FunctionTypeTraits = FunctionTraits<long(int, const double&) noexcept>;
    using FunctionReferenceTraits = FunctionTraits<decltype((freeFunction))>;

    static_assert(std::same_as<PointerTraits::return_type, long>);
    static_assert(std::same_as<PointerTraits::argument_types, std::tuple<int, const double&>>);
    static_assert(std::same_as<PointerTraits::args_list, PointerTraits::argument_types>);
    static_assert(std::same_as<PointerTraits::argument_type<0>, int>);
    static_assert(std::same_as<PointerTraits::argument_type<1>, const double&>);
    static_assert(std::same_as<PointerTraits::signature_type, long(int, const double&) noexcept>);
    static_assert(PointerTraits::arity == 2);
    static_assert(PointerTraits::is_noexcept);
    static_assert(!PointerTraits::is_member_function);
    static_assert(!PointerTraits::is_function_object);
    static_assert(std::same_as<FunctionTypeTraits::signature_type, PointerTraits::signature_type>);
    static_assert(std::same_as<FunctionReferenceTraits::signature_type, PointerTraits::signature_type>);

    using SelectedOverload = decltype(static_cast<int (*)(int) noexcept>(&overloadedFunction));
    using SelectedTraits = FunctionTraits<SelectedOverload, int(int) noexcept>;
    using SelectedNumberOverload = decltype(static_cast<double (*)(double)>(&overloadedFunction));
    using SelectedNumberTraits = FunctionTraits<SelectedNumberOverload, double(double)>;
    static_assert(SelectedTraits::uses_explicit_signature);
    static_assert(SelectedTraits::arity == 1 && SelectedTraits::is_noexcept);
    static_assert(SelectedNumberTraits::uses_explicit_signature);
    static_assert(SelectedNumberTraits::arity == 1 && !SelectedNumberTraits::is_noexcept);
}

void verifyFunctionObjects() {
    const auto constLambda = [offset = 1](int value) -> long { return value + offset; };
    auto mutableLambda = [offset = 1](int value) mutable noexcept -> long { return value + offset; };

    using ConstLambdaTraits = FunctionTraits<decltype(constLambda)>;
    using MutableLambdaTraits = FunctionTraits<decltype(mutableLambda)>;
    using ObjectTraits = FunctionTraits<FunctionObject>;

    static_assert(ConstLambdaTraits::is_function_object);
    static_assert(ConstLambdaTraits::is_const);
    static_assert(!ConstLambdaTraits::is_noexcept);
    static_assert(std::same_as<ConstLambdaTraits::signature_type, long(int)>);
    static_assert(std::same_as<ConstLambdaTraits::class_type, std::remove_cvref_t<decltype(constLambda)>>);
    using ConstLambdaObject = std::add_const_t<std::remove_cvref_t<decltype(constLambda)>>;
    static_assert(std::same_as<ConstLambdaTraits::object_type, ConstLambdaObject>);
    static_assert(std::same_as<ConstLambdaTraits::object_reference, ConstLambdaObject&>);
    static_assert(!MutableLambdaTraits::is_const);
    static_assert(MutableLambdaTraits::is_noexcept);
    static_assert(ObjectTraits::is_function_object);
    static_assert(ObjectTraits::ref_qualifier == MemberFunctionRefQualifier::rvalue);
    static_assert(ObjectTraits::is_noexcept);
    static_assert(std::same_as<ObjectTraits::object_reference, FunctionObject&&>);
    static_assert(std::same_as<ObjectTraits::signature_type, long(short) noexcept>);
}

void verifyExplicitSignatures() {
    const auto generic = []<typename Value>(Value value) noexcept -> Value { return value; };

    static_assert(!FunctionTraitsAvailable<decltype(generic)>);
    static_assert(FunctionTraitsAvailable<decltype(generic), int(int) noexcept>);
    static_assert(!FunctionTraitsAvailable<decltype(generic), long(int) noexcept>);
    using GenericTraits = FunctionTraits<decltype(generic), int(int) noexcept>;
    static_assert(GenericTraits::uses_explicit_signature);
    static_assert(GenericTraits::is_function_object);
    static_assert(GenericTraits::is_noexcept);
    static_assert(std::same_as<GenericTraits::return_type, int>);
    static_assert(std::same_as<GenericTraits::argument_type<0>, int>);

    static_assert(!FunctionTraitsAvailable<OverloadedFunctionObject>);
    static_assert(FunctionTraitsAvailable<OverloadedFunctionObject, int(int) noexcept>);
    static_assert(FunctionTraitsAvailable<OverloadedFunctionObject, double(double)>);
    static_assert(!FunctionTraitsAvailable<OverloadedFunctionObject, int(double)>);
    using IntegerOverload = FunctionTraits<OverloadedFunctionObject, int(int) noexcept>;
    using NumberOverload = FunctionTraits<OverloadedFunctionObject, double(double)>;
    static_assert(IntegerOverload::is_noexcept);
    static_assert(!NumberOverload::is_noexcept);
}

void verifyMemberFunctions() {
    using UnqualifiedTraits = FunctionTraits<Member00>;
    using LvalueTraits = FunctionTraits<MemberCL>;
    using QualifiedTraits = FunctionTraits<MemberCVRN>;

    static_assert(UnqualifiedTraits::is_member_function);
    static_assert(UnqualifiedTraits::arity == 1);
    static_assert(std::same_as<UnqualifiedTraits::return_type, int>);
    static_assert(std::same_as<UnqualifiedTraits::argument_type<0>, double>);
    static_assert(std::same_as<UnqualifiedTraits::class_type, QualifiedObject>);
    static_assert(std::same_as<UnqualifiedTraits::object_type, QualifiedObject>);
    static_assert(std::same_as<UnqualifiedTraits::object_reference, QualifiedObject&>);
    static_assert(UnqualifiedTraits::ref_qualifier == MemberFunctionRefQualifier::none);

    static_assert(LvalueTraits::is_const && !LvalueTraits::is_volatile);
    static_assert(LvalueTraits::ref_qualifier == MemberFunctionRefQualifier::lvalue);
    static_assert(std::same_as<LvalueTraits::object_type, const QualifiedObject>);
    static_assert(std::same_as<LvalueTraits::object_reference, const QualifiedObject&>);

    static_assert(QualifiedTraits::is_const && QualifiedTraits::is_volatile);
    static_assert(QualifiedTraits::is_noexcept);
    static_assert(QualifiedTraits::ref_qualifier == MemberFunctionRefQualifier::rvalue);
    static_assert(std::same_as<QualifiedTraits::object_type, const volatile QualifiedObject>);
    static_assert(std::same_as<QualifiedTraits::object_reference, const volatile QualifiedObject&&>);
    static_assert(std::same_as<QualifiedTraits::signature_type, int(double) noexcept>);
    static_assert(!FunctionTraitsAvailable<int QualifiedObject::*>);
}

} // namespace

int main() {
    verifyOrdinaryFunctions();
    verifyFunctionObjects();
    verifyExplicitSignatures();
    verifyMemberFunctions();
    return 0;
}
