#include <luax/Runtime.hpp>

#include "lauxlib.h"
#include "lua.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

namespace {

int legacySafepoints = 0;

void legacyCountHook(lua_State*, lua_Debug* activation) {
    if (activation != nullptr && activation->event == LUA_HOOKCOUNT) {
        ++legacySafepoints;
    }
}

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax execution-control differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

} // namespace

int main() {
    constexpr char source[] = "local total = 0 for i = 1, 50 do total = total + i end return total";
    constexpr int interval = 7;

    lua_State* legacy = luaL_newstate();
    require(legacy != nullptr, "legacy state creation");
    require(luaL_loadbuffer(legacy, source, sizeof(source) - 1, "=(execution-differential)") == 0,
            "legacy compilation");
    lua_sethook(legacy, legacyCountHook, LUA_MASKCOUNT, interval);
    require(lua_pcall(legacy, 0, 1, 0) == 0, "legacy execution");
    const double legacyResult = lua_tonumber(legacy, -1);
    lua_sethook(legacy, nullptr, 0, 0);

    auto runtime = luax::Runtime::create();
    require(runtime.has_value(), "product runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "product isolate creation");
    auto module = isolate->compile(source, "=(execution-differential)");
    require(module.has_value(), "product compilation");

    int productSafepoints = 0;
    luax::ExecutionOptions options;
    options.observerInterval = interval;
    options.observer =
        luax::ExecutionObserver([&productSafepoints](const luax::Safepoint&) -> luax::Result<luax::SafepointAction> {
            ++productSafepoints;
            return luax::SafepointAction::continue_execution;
        });
    auto productResult = isolate->call(*module, {}, std::move(options));
    require(productResult && productResult->values.size() == 1, "product execution");
    const luax::OwnedValue& productValue = productResult->values[0];
    const double numericProduct = productValue.integerIf() != nullptr
                                      ? static_cast<double>(*productValue.integerIf())
                                      : (productValue.numberIf() != nullptr ? *productValue.numberIf() : 0.0);

    require(std::abs(legacyResult - numericProduct) < 0.000001 && numericProduct == 1275.0,
            "legacy and product result equality");
    require(legacySafepoints > 0 && productSafepoints == legacySafepoints,
            "typed observer preserves the legacy count-hook instruction cadence");

    auto snapshot = isolate->executionSnapshot();
    require(snapshot && snapshot->consumedInstructions >= static_cast<std::uint64_t>(productSafepoints * interval),
            "product snapshot covers every observed interval");
    require(isolate->close().has_value() && (*runtime)->shutdown().has_value(), "product shutdown");
    lua_close(legacy);

    std::cout << "Luax execution-control differential passed\n";
    return 0;
}
