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

void noOpFinalizer(luax::core::NativeCallFrame&) {}

} // 命名空间

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::size_t kMaxInput = 4096;
    constexpr std::size_t kMaxRoots = 32;
    if (data == nullptr || size > kMaxInput) {
        return 0;
    }

    try {
        luax::core::LuaOwnedPtr<luax::core::LuaState> state = luax::core::LuaState::createIsolated();
        if (state == nullptr) {
            return 0;
        }
        luax::core::GlobalState& global = state->getGlobalState();
        luax::core::GarbageCollector& gc = global.getGC();
        luax::core::StringPool& strings = global.getStringPool();

        luax::core::Table* finalizerMetatable = gc.createRoot<luax::core::Table>();
        luax::core::Function* finalizer = gc.createRoot<luax::core::Function>(&noOpFinalizer);
        finalizerMetatable->set(luax::core::Value(global.getMetamethodName(luax::core::TMS::TM_GC)), luax::core::Value(finalizer));

        std::array<luax::core::Table*, kMaxRoots> tables{};
        std::array<luax::core::Userdata*, kMaxRoots> userdata{};
        std::size_t tableCount = 0;
        std::size_t userdataCount = 0;

        for (std::size_t offset = 0; offset < size; ++offset) {
            const std::uint8_t byte = data[offset];
            switch (byte % 12U) {
            case 0:
                if (tableCount < tables.size()) {
                    tables[tableCount++] = gc.createRoot<luax::core::Table>();
                }
                break;
            case 1:
                if (userdataCount < userdata.size()) {
                    const luax::usize payloadBytes = static_cast<luax::usize>((byte >> 2U) & 31U);
                    luax::core::Userdata* value = gc.createRoot<luax::core::Userdata>(payloadBytes);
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
                    luax::core::Table* target = tables[byte % tableCount];
                    const std::size_t textLength = std::min<std::size_t>(size - offset, 16);
                    luax::core::GCString* text = strings.intern(
                        std::string_view(reinterpret_cast<const char*>(data + offset), textLength));
                    target->set(luax::core::Value(static_cast<luax::core::LuaInteger>((byte % 31U) + 1U)), luax::core::Value(text));
                }
                break;
            case 3:
                if (tableCount > 1) {
                    luax::core::Table* target = tables[byte % tableCount];
                    luax::core::Table* child = tables[(static_cast<std::size_t>(byte) + 1U) % tableCount];
                    target->set(luax::core::Value(static_cast<luax::core::LuaInteger>((byte % 17U) + 1U)), luax::core::Value(child));
                }
                break;
            case 4:
                if (tableCount != 0 && userdataCount != 0) {
                    luax::core::Table* target = tables[byte % tableCount];
                    target->set(luax::core::Value(static_cast<luax::core::LuaInteger>((byte % 13U) + 1U)),
                                luax::core::Value(userdata[byte % userdataCount]));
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
                (void)gc.step(state.get(), static_cast<luax::i32>((byte & 31U) + 1U));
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
        // 分配失败及有界收集器策略失败是模糊测试的有效结果。
    }
    return 0;
}
