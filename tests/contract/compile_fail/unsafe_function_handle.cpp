#include <luax/Module.hpp>

int main() {
    // 函数标识只能由 Isolate::findFunction 分配。
    luax::FunctionHandle forged(1, 2, 3, 4, 5, 6, 7);
    return forged.valid() ? 0 : 1;
}
