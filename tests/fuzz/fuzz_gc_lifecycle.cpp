#include "core/function.hpp"
#include "core/metatable.hpp"
#include "core/table.hpp"
#include "core/userdata.hpp"
#include "core/value.hpp"
#include "gc/garbage_collector.hpp"
#include "stdlib/native_call.hpp"
#include "vm/state/global_state.hpp"
#include "vm/state/lua_state.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace {

void noOpFinalizer(Lua::NativeCallFrame&) {}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kMaxInput = 4096;
    constexpr std::size_t kMaxRoots = 32;
    if (data == nullptr || size > kMaxInput) {
        return 0;
    }

    try {
        Lua::UPtr<Lua::LuaState> state = Lua::LuaState::createIsolated();
        if (state == nullptr) {
            return 0;
        }
        Lua::GlobalState& global = state->getGlobalState();
        Lua::GarbageCollector& gc = global.getGC();
        Lua::StringPool& strings = global.getStringPool();

        Lua::Table* finalizerMetatable = gc.createRoot<Lua::Table>();
        Lua::Function* finalizer = gc.createRoot<Lua::Function>(&noOpFinalizer);
        finalizerMetatable->set(Lua::Value(global.getMetamethodName(Lua::TMS::TM_GC)), Lua::Value(finalizer));

        std::array<Lua::Table*, kMaxRoots> tables{};
        std::array<Lua::Userdata*, kMaxRoots> userdata{};
        std::size_t tableCount = 0;
        std::size_t userdataCount = 0;

        for (std::size_t offset = 0; offset < size; ++offset) {
            const std::uint8_t byte = data[offset];
            switch (byte % 12U) {
            case 0:
                if (tableCount < tables.size()) {
                    tables[tableCount++] = gc.createRoot<Lua::Table>();
                }
                break;
            case 1:
                if (userdataCount < userdata.size()) {
                    const Lua::usize payloadBytes = static_cast<Lua::usize>((byte >> 2U) & 31U);
                    Lua::Userdata* value = gc.createRoot<Lua::Userdata>(payloadBytes);
                    if (payloadBytes != 0) {
                        std::memset(value->getData(), static_cast<int>(byte), payloadBytes);
                    }
                    if ((byte & 0x80U) != 0) {
                        value->setMetatable(finalizerMetatable);
                    }
                    userdata[userdataCount++] = value;
                }
                break;
            case 2:
                if (tableCount != 0) {
                    Lua::Table* target = tables[byte % tableCount];
                    const std::size_t textLength = std::min<std::size_t>(size - offset, 16);
                    Lua::GCString* text = strings.intern(
                        std::string_view(reinterpret_cast<const char*>(data + offset), textLength));
                    target->set(Lua::Value(static_cast<Lua::LuaInteger>((byte % 31U) + 1U)), Lua::Value(text));
                }
                break;
            case 3:
                if (tableCount > 1) {
                    Lua::Table* target = tables[byte % tableCount];
                    Lua::Table* child = tables[(static_cast<std::size_t>(byte) + 1U) % tableCount];
                    target->set(Lua::Value(static_cast<Lua::LuaInteger>((byte % 17U) + 1U)), Lua::Value(child));
                }
                break;
            case 4:
                if (tableCount != 0 && userdataCount != 0) {
                    Lua::Table* target = tables[byte % tableCount];
                    target->set(Lua::Value(static_cast<Lua::LuaInteger>((byte % 13U) + 1U)),
                                Lua::Value(userdata[byte % userdataCount]));
                }
                break;
            case 5:
                if (tableCount != 0) {
                    tables[byte % tableCount]->clear();
                }
                break;
            case 6:
                if (tableCount != 0) {
                    const std::size_t index = byte % tableCount;
                    gc.removeRoot(tables[index]);
                    tables[index] = tables[--tableCount];
                    tables[tableCount] = nullptr;
                }
                break;
            case 7:
                if (userdataCount != 0) {
                    const std::size_t index = byte % userdataCount;
                    gc.removeRoot(userdata[index]);
                    userdata[index] = userdata[--userdataCount];
                    userdata[userdataCount] = nullptr;
                }
                break;
            case 8:
                (void)gc.collectAutomatic(strings, state.get());
                break;
            case 9:
                (void)gc.collect(strings, state.get());
                break;
            case 10:
                (void)gc.step(state.get(), static_cast<Lua::i32>((byte & 31U) + 1U));
                break;
            case 11:
                (void)gc.useStrategy((byte & 0x80U) != 0 ? "incremental" : "mark-sweep");
                break;
            default:
                break;
            }
        }

        for (std::size_t index = 0; index < tableCount; ++index) {
            gc.removeRoot(tables[index]);
        }
        for (std::size_t index = 0; index < userdataCount; ++index) {
            gc.removeRoot(userdata[index]);
        }
        (void)gc.useStrategy("mark-sweep");
        (void)gc.collect(strings, state.get());
    } catch (...) {
        // Allocation and bounded collector-policy failures are valid fuzzer outcomes.
    }
    return 0;
}
