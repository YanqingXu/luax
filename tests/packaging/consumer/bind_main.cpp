#include <luax/bind/Bind.hpp>

#include <array>
#include <concepts>
#include <cstdint>
#include <string>
#include <tuple>

static_assert(luax::bind::interfaceVersion == 1U);

long installedFunction(int, const double&) noexcept;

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
    return luax::bind::interfaceVersion == 1U && decoded && *decoded == 42 && encoded && sink.size() == 2 &&
                   static_cast<bool>(lowered) && static_cast<bool>(overloaded)
               ? 0
               : 1;
}
