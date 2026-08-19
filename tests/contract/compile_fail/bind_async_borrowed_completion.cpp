#include <luax/bind/Bind.hpp>

#include <string_view>

struct BorrowedTask {};

template <> struct luax::bind::AsyncReturnCodec<BorrowedTask> {
    using completion_type = std::string_view;

    [[nodiscard]] static luax::Result<luax::HostSuspend> suspend(BorrowedTask&&) noexcept {
        return luax::HostSuspend{luax::TimerAwait{1}, 0};
    }
};

int main() {
    auto invalid = luax::bind::function([]() -> BorrowedTask { return {}; });
    return static_cast<bool>(invalid) ? 0 : 1;
}
