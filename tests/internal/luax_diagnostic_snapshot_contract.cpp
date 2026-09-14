#include "core/function.hpp"
#include "core/table.hpp"
#include "gc/garbage_collector.hpp"
#include "runtime/runtime_services.hpp"
#include "vm/runtime_diagnostics.hpp"
#include "vm/state/lua_state.hpp"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>

namespace {
void require(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "diagnostic snapshot contract: " << message << '\n';
        std::exit(1);
    }
}
} // namespace

int main() {
    Lua::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
    auto state = Lua::LuaState::create(context);
    auto& global = state->getGlobalState();
    auto& gc = global.getGC();
    auto& strings = global.getStringPool();
    Lua::Table* callerEnvironment = gc.createRoot<Lua::Table>();
    Lua::Table* privateEnvironment = gc.createRoot<Lua::Table>();
    Lua::Proto* callerProto = gc.createRoot<Lua::Proto>();
    callerProto->setSource(strings.intern("=/srv/private/caller.lua"));
    callerProto->setDebugName(strings.intern("visible"));
    callerProto->addLineInfo(17);
    Lua::Proto* privateProto = gc.createRoot<Lua::Proto>();
    privateProto->setSource(strings.intern("=secret-module"));
    privateProto->setDebugName(strings.intern("secret-function"));
    privateProto->addLineInfo(29);
    Lua::Function* caller = gc.createRoot<Lua::Function>(callerProto);
    Lua::Function* privateCaller = gc.createRoot<Lua::Function>(privateProto);
    caller->setEnv(callerEnvironment);
    privateCaller->setEnv(privateEnvironment);

    const auto privateIndex = state->getAbsoluteTop();
    state->pushValue(Lua::Value(privateCaller));
    state->pushCallInfo().func = privateIndex;
    const auto callerIndex = state->getAbsoluteTop();
    state->pushValue(Lua::Value(caller));
    state->pushCallInfo().func = callerIndex;

    Lua::RuntimeDiagnosticSnapshot snapshot;
    static_assert(noexcept(Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 4096)));
    Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 4096);
    require(snapshot.size == 1 && snapshot.truncated, "cross-module boundary truncates");
    require(snapshot.frames[0].sourceView() == "caller.lua", "POSIX absolute path sanitized");
    require(snapshot.frames[0].functionView() == "visible" && snapshot.frames[0].line == 17,
            "only permitted metadata copied");
    Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 4096, 1);
    require(snapshot.size == 0 && snapshot.truncated, "skip cannot traverse another module");

    callerProto->setSource(strings.intern("unlabelled secret source text"));
    Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 4096);
    require(snapshot.frames[0].sourceView() == "[chunk]", "raw source text never exposed");
    callerProto->setSource(strings.intern("=logic/combat"));
    Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 4096);
    require(snapshot.frames[0].sourceView() == "logic/combat", "logical module name retained");
    Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 0);
    require(snapshot.size == 0 && snapshot.logicalBytes == 0 && snapshot.truncated, "zero diagnostic budget");
    Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 20);
    require(snapshot.size == 1 && snapshot.logicalBytes <= 20 && snapshot.truncated, "small byte budget");

    for (int index = 0; index < 40; ++index)
        state->pushCallInfo().func = callerIndex;
    Lua::captureRuntimeDiagnostics(*state, callerEnvironment, snapshot, 4096);
    require(snapshot.size == 32 && snapshot.truncated, "fixed emergency capture depth");
    while (state->getCurrentCI() != 0)
        state->popCallInfo();

    gc.removeRoot(caller);
    gc.removeRoot(privateCaller);
    gc.removeRoot(callerProto);
    gc.removeRoot(privateProto);
    gc.removeRoot(callerEnvironment);
    gc.removeRoot(privateEnvironment);
    std::cout << "diagnostic snapshot contract passed\n";
}
