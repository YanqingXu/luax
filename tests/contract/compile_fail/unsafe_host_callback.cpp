#include <luax/Host.hpp>

int main() {
    // 产品回调必须使用 HostCallContext + ValueView，绝不能使用裸指针 ABI。
    luax::HostFunction callback([](void*) -> luax::Result<luax::HostStep> { return luax::HostStep::completed(); });
    return callback ? 0 : 1;
}
