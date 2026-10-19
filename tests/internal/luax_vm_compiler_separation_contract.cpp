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
    constexpr luax::core::LuaInteger exactInteger = 9007199254740993LL;

    luax::core::EngineContext context(std::make_shared<std::pmr::unsynchronized_pool_resource>());
    luax::core::RuntimeServices services = context.services();
    luax::core::LuaOwnedPtr<luax::core::LuaState> state = luax::core::LuaState::create(context);
    require(state != nullptr, "VM-owned state creation without a compiler component");

    luax::core::GarbageCollector& gc = context.gc();
    luax::core::Proto* proto = gc.createRoot<luax::core::Proto>();
    proto->setLanguageVersion(luax::core::currentLanguageVersion);
    proto->setSource(context.strings().intern("=(vm-only)"));
    proto->setMaxStackSize(1);
    proto->addInstruction(luax::core::CREATE_ABx(luax::core::OpCode::LOADK, 0, 0));
    proto->addInstruction(luax::core::CREATE_ABC(luax::core::OpCode::RETURN, 0, 2, 0));
    (void)proto->appendConstantSlot(luax::core::Value(exactInteger));
    require(luax::core::BytecodeVerifier::verify(*proto).has_value(), "hand-authored Proto passes the VM verifier");

    luax::core::Function* function = gc.createRoot<luax::core::Function>(proto);
    function->setEnv(state->getGlobalTable());
    proto->setLanguageVersion(luax::core::currentLanguageVersion + 1);
    bool rejected = false;
    try {
        luax::core::VM::execute(services, state.get(), function);
    } catch (const luax::core::RuntimeError& error) {
        rejected = std::string_view(error.what()).find("unsupported Luax language version") != std::string_view::npos;
    }
    require(rejected, "VM rejects unsupported language versions even without the public loader");
    proto->setLanguageVersion(luax::core::currentLanguageVersion);
    luax::core::VM::execute(services, state.get(), function);
    require(state->getTop() >= 1 && state->at(-1).isInteger() && state->at(-1).asInteger() == exactInteger,
            "VM executes verified bytecode and preserves an exact result without lexer/parser/AST/compiler");

    gc.removeRoot(function);
    gc.removeRoot(proto);
    std::cout << "Luax LUX-501 VM/compiler separation contract passed\n";
    return 0;
}
