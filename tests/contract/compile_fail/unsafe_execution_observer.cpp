#include <luax/Execution.hpp>

luax::Result<luax::SafepointAction> rawObserver(void*, const luax::Safepoint&) {
    return luax::SafepointAction::continue_execution;
}

int main() {
    luax::ExecutionObserver observer(rawObserver);
    return observer ? 0 : 1;
}
