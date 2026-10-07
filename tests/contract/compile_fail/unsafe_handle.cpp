#include <luax/Module.hpp>

int main() {
    // 原始 runtime/slot/generation 构造函数必须对宿主不可访问。
    luax::ModuleHandle forged(1, 2, 3, 4, 5);
    return forged.valid() ? 0 : 1;
}
