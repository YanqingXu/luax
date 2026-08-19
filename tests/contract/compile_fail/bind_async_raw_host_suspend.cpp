#include <luax/bind/Bind.hpp>

int main() {
    auto invalid = luax::bind::function([]() -> luax::HostSuspend {
        return {luax::TimerAwait{1}, 0};
    });
    return static_cast<bool>(invalid) ? 0 : 1;
}
