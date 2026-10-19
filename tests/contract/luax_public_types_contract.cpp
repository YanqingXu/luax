#include <luax/Types.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <memory_resource>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>

static_assert(std::same_as<luax::i8, std::int8_t>);
static_assert(std::same_as<luax::i16, std::int16_t>);
static_assert(std::same_as<luax::i32, std::int32_t>);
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
static_assert(std::same_as<luax::isize, std::ptrdiff_t>);
static_assert(std::same_as<luax::i64, std::int64_t>);
static_assert(std::same_as<luax::f32, float>);
static_assert(std::same_as<luax::f64, double>);
static_assert(std::same_as<luax::CharPtr, const char*>);
static_assert(std::same_as<luax::Str, std::string>);
static_assert(std::same_as<luax::StrView, std::string_view>);
static_assert(std::same_as<luax::Opt<luax::i64>, std::optional<std::int64_t>>);
static_assert(std::same_as<luax::Arr<luax::i64, 3>, std::array<std::int64_t, 3>>);
static_assert(std::same_as<luax::Vec<luax::i32>, std::vector<std::int32_t>>);
static_assert(std::same_as<luax::HashMap<luax::Str, luax::i32>, std::unordered_map<std::string, std::int32_t>>);
static_assert(std::same_as<luax::HashMap<luax::i32, luax::Str, std::hash<luax::i64>, std::equal_to<>>,
                           std::unordered_map<std::int32_t, std::string, std::hash<std::int64_t>,
                                              std::equal_to<>>>);
static_assert(std::same_as<luax::HashSet<luax::Str>, std::unordered_set<std::string>>);
static_assert(std::same_as<luax::Map<luax::Str, luax::i32>, std::map<std::string, std::int32_t>>);
static_assert(std::same_as<luax::Set<luax::Str>, std::set<std::string>>);
static_assert(std::same_as<luax::Span<luax::i32>, std::span<std::int32_t>>);
static_assert(std::same_as<luax::Span<const luax::i32, 3>, std::span<const std::int32_t, 3>>);
static_assert(std::same_as<luax::Span<luax::i32, 0>, std::span<std::int32_t, 0>>);
static_assert(std::same_as<luax::Func<luax::i32(luax::StrView)>, std::function<std::int32_t(std::string_view)>>);
static_assert(std::same_as<luax::WPtr<luax::i32>, std::weak_ptr<std::int32_t>>);
static_assert(std::same_as<luax::UPtr<luax::i32>, std::unique_ptr<std::int32_t>>);
static_assert(std::same_as<luax::UPtr<int, void (*)(int*)>, std::unique_ptr<int, void (*)(int*)>>);
static_assert(std::same_as<luax::Vec<int, std::pmr::polymorphic_allocator<int>>, std::pmr::vector<int>>);
static_assert(std::same_as<luax::Set<luax::Str, std::less<>>, std::set<std::string, std::less<>>>);
static_assert(std::same_as<luax::Atom<luax::i32>, std::atomic<std::int32_t>>);
static_assert(std::same_as<luax::Mtx, std::mutex>);
static_assert(std::same_as<luax::SLock<std::recursive_mutex>, std::scoped_lock<std::recursive_mutex>>);
static_assert(std::same_as<luax::SLock<>, std::scoped_lock<>>);
static_assert(std::same_as<luax::SLock<luax::Mtx, std::recursive_mutex>,
                           std::scoped_lock<std::mutex, std::recursive_mutex>>);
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

[[nodiscard]] bool ownershipAndViewSemantics() {
    luax::Vec<luax::i32> values{1, 2, 3};
    luax::Span<luax::i32> view{values};
    view[1] = 4;
    luax::Arr<luax::i32, 3> fixedValues{2, 3, 4};
    luax::Span<luax::i32, 3> fixedView{fixedValues};
    fixedView[2] = 5;
    const luax::Span<const luax::i32, 3> constFixedView = fixedView;
    const luax::Span<const luax::i32> dynamicView = constFixedView;
    if (values[1] != 4 || fixedValues[2] != 5 || dynamicView.data() != fixedValues.data() ||
        dynamicView.size() != fixedValues.size()) {
        return false;
    }

    luax::UPtr<luax::i32> initial = std::make_unique<luax::i32>(7);
    luax::UPtr<luax::i32> moved = std::move(initial);
    luax::Ptr<luax::i32> shared = std::move(moved);
    const luax::WPtr<luax::i32> weak = shared;
    const luax::Func<luax::i32(luax::Span<const luax::i32>)> sum =
        [weak](luax::Span<const luax::i32> inputs) {
            const auto locked = weak.lock();
            if (!locked) {
                return luax::i32{-1};
            }
            auto total = *locked;
            for (const auto value : inputs) {
                total += value;
            }
            return total;
        };
    if (initial || moved || weak.expired() || sum(view) != 15 || sum(constFixedView) != 17) {
        return false;
    }
    shared.reset();
    return weak.expired() && sum(dynamicView) == -1;
}

} // 命名空间

int main() {
    return valueSemantics() && ownershipAndViewSemantics() ? 0 : 1;
}
