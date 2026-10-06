#include <luax/Types.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <variant>

static_assert(std::same_as<luax::u8, std::uint8_t>);
static_assert(std::same_as<luax::u16, std::uint16_t>);
static_assert(std::same_as<luax::u32, std::uint32_t>);
static_assert(std::same_as<luax::u64, std::uint64_t>);
static_assert(std::same_as<luax::Ptr<const luax::i64>, std::shared_ptr<const std::int64_t>>);
static_assert(std::same_as<luax::Var<luax::i64, luax::StrView>, std::variant<std::int64_t, std::string_view>>);
static_assert(std::same_as<luax::Expect<luax::i64, luax::u32>, std::expected<std::int64_t, std::uint32_t>>);
static_assert(std::same_as<luax::Expect<void, luax::u32>, std::expected<void, std::uint32_t>>);
static_assert(std::same_as<luax::Unexpect<luax::u32>, std::unexpected<std::uint32_t>>);
static_assert(std::same_as<decltype(luax::Unexpect<luax::u32>(luax::u32{7})), std::unexpected<std::uint32_t>>);
static_assert(std::same_as<luax::usize, std::size_t>);
static_assert(std::same_as<luax::i64, std::int64_t>);
static_assert(std::same_as<luax::f64, double>);
static_assert(std::same_as<luax::CharPtr, const char*>);
static_assert(std::same_as<luax::StrView, std::string_view>);
static_assert(std::same_as<luax::Opt<luax::i64>, std::optional<std::int64_t>>);
static_assert(std::same_as<luax::Arr<luax::i64, 3>, std::array<std::int64_t, 3>>);
static_assert(std::tuple_size_v<luax::Arr<luax::i64, 3>> == 3);
static_assert(std::tuple_size_v<luax::Arr<luax::i64, 0>> == 0);

namespace {

[[nodiscard]] constexpr bool valueSemantics() {
    constexpr luax::Arr<luax::i64, 3> values{-3, 0, 7};
    luax::Opt<luax::i64> selected;
    if (selected.has_value()) {
        return false;
    }
    selected.emplace(values[2]);
    if (!selected || selected.value() != 7) {
        return false;
    }
    selected.reset();
    luax::Var<luax::i64, luax::StrView> scalar = values[1];
    if (std::get<luax::i64>(scalar) != 0) {
        return false;
    }
    luax::Expect<luax::i64, luax::u32> outcome = luax::Unexpect<luax::u32>(luax::u32{7});
    if (outcome || outcome.error() != 7) {
        return false;
    }
    outcome.emplace(7);
    constexpr luax::StrView label = "luax";
    constexpr luax::CharPtr text = "luax";
    return !selected && *outcome == 7 && values.at(0) == -3 && values.size() == 3 &&
           luax::Arr<luax::i64, 0>{}.empty() && label.starts_with("lua") &&
           label.size() == 4 && luax::StrView{text} == label;
}

static_assert(valueSemantics());

} // namespace

int main() {
    return valueSemantics() ? 0 : 1;
}
