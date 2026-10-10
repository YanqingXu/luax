#include "bytecode/opcode.hpp"
#include "core/function.hpp"
#include "runtime/bytecode_verifier.hpp"
#include "runtime/runtime_services.hpp"
#include "vm/state/lua_state.hpp"
#include "vm/vm.hpp"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <string>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax LUX-501 VM/compiler separation contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

} // 命名空间

int main() {
    constexpr Lua::LuaInteger exactInteger = 9007199254740993LL;

    Lua::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
    Lua::RuntimeServices services = context.services();
    Lua::UPtr<Lua::LuaState> state = Lua::LuaState::create(context);
    require(state != nullptr, "VM-owned state creation without a compiler component");

    Lua::GarbageCollector& gc = context.gc();
    Lua::Proto* proto = gc.createRoot<Lua::Proto>();
    proto->setLanguageVersion(Lua::currentLanguageVersion);
    proto->setSource(context.strings().intern("=(vm-only)"));
    proto->setMaxStackSize(1);
    proto->addInstruction(Lua::CREATE_ABx(Lua::OpCode::LOADK, 0, 0));
    proto->addInstruction(Lua::CREATE_ABC(Lua::OpCode::RETURN, 0, 2, 0));
    (void)proto->appendConstantSlot(Lua::Value(exactInteger));
    require(Lua::BytecodeVerifier::verify(*proto).has_value(), "hand-authored Proto passes the VM verifier");

    Lua::Function* function = gc.createRoot<Lua::Function>(proto);
    function->setEnv(state->getGlobalTable());
    proto->setLanguageVersion(Lua::currentLanguageVersion + 1);
    bool rejected = false;
    try {
        Lua::VM::execute(services, state.get(), function);
    } catch (const Lua::RuntimeError& error) {
        rejected = std::string_view(error.what()).find("unsupported Luax language version") != std::string_view::npos;
    }
    require(rejected, "VM rejects unsupported language versions even without the public loader");
    proto->setLanguageVersion(Lua::currentLanguageVersion);
    Lua::VM::execute(services, state.get(), function);
    require(state->getTop() >= 1 && state->at(-1).isInteger() && state->at(-1).asInteger() == exactInteger,
            "VM executes verified bytecode and preserves an exact result without lexer/parser/AST/compiler");

    gc.removeRoot(function);
    gc.removeRoot(proto);
    std::cout << "Luax LUX-501 VM/compiler separation contract passed\n";
    return 0;
}
