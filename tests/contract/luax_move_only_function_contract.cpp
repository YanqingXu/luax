#include <luax/MoveOnlyFunction.hpp>

#include <cassert>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

struct ThrowingPredicate {
    bool operator()(int) {
        return true;
    }
};

struct NothrowPredicate {
    bool operator()(int value) noexcept {
        return value == 7;
    }
};

} // namespace

int main() {
    using Function = luax::MoveOnlyFunction<int(int)>;

    static_assert(!std::is_copy_constructible_v<Function>);
    static_assert(!std::is_copy_assignable_v<Function>);
    static_assert(std::is_nothrow_move_constructible_v<Function>);
    static_assert(std::is_nothrow_move_assignable_v<Function>);
    static_assert(!std::is_constructible_v<luax::MoveOnlyFunction<bool(int) noexcept>, ThrowingPredicate>);
    static_assert(std::is_constructible_v<luax::MoveOnlyFunction<bool(int) noexcept>, NothrowPredicate>);

    Function function([state = std::make_unique<int>(3)](int value) mutable {
        *state += value;
        return *state;
    });
    assert(function);
    assert(function(4) == 7);

    Function moved(std::move(function));
    assert(!function);
    assert(moved);
    assert(moved(5) == 12);

    Function swapped([](int value) { return value * 2; });
    swap(moved, swapped);
    assert(moved(6) == 12);
    assert(swapped(1) == 13);

    swapped = nullptr;
    assert(!swapped);

    luax::MoveOnlyFunction<bool(int) noexcept> predicate(NothrowPredicate{});
    static_assert(noexcept(predicate(7)));
    assert(predicate(7));
    assert(!predicate(8));

    return 0;
}
