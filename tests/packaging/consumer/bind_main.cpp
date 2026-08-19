#include <luax/bind/Bind.hpp>

#include <array>
#include <concepts>
#include <cstdint>
#include <functional>
#include <string>
#include <tuple>

static_assert(luax::bind::interfaceVersion == 1U);

long installedFunction(int, const double&) noexcept;

struct InstalledObject {
    std::int64_t value = 40;

    std::int64_t add(std::int64_t amount) {
        value += amount;
        return value;
    }
};

template <> struct luax::bind::ObjectHandleTraits<InstalledObject> {
    static constexpr luax::TypeTag type{0x494e'5354U, 1};
};

using InstalledTraits = luax::bind::FunctionTraits<decltype(&installedFunction)>;
static_assert(InstalledTraits::arity == 2);
static_assert(InstalledTraits::is_noexcept);
static_assert(std::same_as<InstalledTraits::return_type, long>);
static_assert(std::same_as<InstalledTraits::argument_type<0>, int>);
static_assert(std::same_as<InstalledTraits::argument_type<1>, const double&>);

int main() {
    constexpr luax::TypeTag installedTag{77, 1};
    const std::array registry{luax::TaggedScalarType{installedTag, "Installed.Id", 16}};
    luax::bind::DecodeContext decodeContext(2, 16, 64, registry);
    luax::bind::EncodeContext encodeContext(2, 16, 64, registry);
    const luax::OwnedValue input = luax::OwnedValue::integer(42);
    auto decoded = luax::bind::decodeValue<std::int32_t>(input.view(), decodeContext);
    luax::bind::ReturnSink sink;
    auto encoded = luax::bind::encodeReturn(sink, std::tuple{std::int32_t{42}, true}, encodeContext);
    auto lowered = luax::bind::function([](std::int32_t value) { return value + 1; });
    auto overloaded = luax::bind::overload([](std::int64_t value) { return value + 1; },
                                           [](std::string value) { return value + "!"; });
    auto asynchronous = luax::bind::function([]() -> luax::bind::AsyncReturn<std::int64_t> {
        return luax::bind::AsyncReturn<std::int64_t>(luax::AwaitRequest{luax::TimerAwait{1}}, 7);
    });
    luax::bind::AsyncCompletionLimits completionLimits;
    completionLimits.maxResults = 1;
    luax::bind::AsyncCompletionEncoder<luax::bind::AsyncReturn<std::int64_t>> completionEncoder(
        std::move(completionLimits));
    auto completionPacket = completionEncoder.encode(42);
    using InstalledHandle = luax::bind::ActorObjectHandle<InstalledObject>;
    InstalledObject object;
    auto classBuilder = luax::bind::class_<InstalledHandle>(
        "InstalledObject", {2, 3, 4},
        [&object](const InstalledHandle&) -> luax::Result<std::reference_wrapper<InstalledObject>> {
            return std::ref(object);
        });
    classBuilder.field("value", &InstalledObject::value)
        .method("add", &InstalledObject::add)
        .factory("find", [] { return InstalledHandle({{0x494e'5354U, 1}, 0, 1, 2, 3, 4}); });
    auto installedClass = classBuilder.build();
    return luax::bind::interfaceVersion == 1U && decoded && *decoded == 42 && encoded && sink.size() == 2 &&
                   static_cast<bool>(lowered) && static_cast<bool>(overloaded) && static_cast<bool>(asynchronous) &&
                   asynchronous.descriptor().signatures.front().resultMode ==
                       luax::HostFunctionResultMode::structured_async &&
                   completionPacket.succeeded() && completionPacket.values().size() == 1 &&
                   completionPacket.values().front().integerIf() != nullptr &&
                   *completionPacket.values().front().integerIf() == 42 &&
                   installedClass.members().size() == 3
               ? 0
               : 1;
}
