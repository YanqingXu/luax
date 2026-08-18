#include <luax/Runtime.hpp>

#include "lauxlib.h"
#include "lua.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

[[noreturn]] void fail(const std::string& message) {
    std::cerr << "Luax byte-I/O differential failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

int collectLegacyBytes(lua_State*, const void* data, std::size_t size, void* context) {
    auto* output = static_cast<std::vector<std::byte>*>(context);
    const auto* first = static_cast<const std::byte*>(data);
    output->insert(output->end(), first, first + size);
    return 0;
}

struct LegacyReader {
    const std::vector<std::byte>* bytes = nullptr;
    std::size_t position = 0;
};

const char* readLegacyPiece(lua_State*, void* context, std::size_t* size) {
    auto* reader = static_cast<LegacyReader*>(context);
    if (reader->position == reader->bytes->size()) {
        *size = 0;
        return nullptr;
    }
    constexpr std::size_t pieceSize = 7;
    *size = std::min(pieceSize, reader->bytes->size() - reader->position);
    const char* result = reinterpret_cast<const char*>(reader->bytes->data() + reader->position);
    reader->position += *size;
    return result;
}

} // namespace

int main() {
    constexpr std::string_view source = "return 6 * 7, 'typed-io'";
    constexpr std::string_view chunkName = "=byte-io-differential";

    luax::RuntimeConfig config;
    config.languageProfile = luax::LanguageProfile::lua51_compat_v1;
    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "product runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "product isolate creation");
    auto module = isolate->compile(source, chunkName);
    require(module.has_value(), "product source compilation");
    std::vector<std::byte> productBytes;
    auto productWrite =
        isolate->writeBytecode(*module, luax::BinarySink([&](std::span<const std::byte> bytes) -> luax::Status {
            productBytes.insert(productBytes.end(), bytes.begin(), bytes.end());
            return {};
        }));
    require(productWrite.has_value(), "product bytecode output");

    lua_State* legacy = luaL_newstate();
    require(legacy != nullptr, "legacy state creation");
    require(luaL_loadbuffer(legacy, source.data(), source.size(), chunkName.data()) == 0, "legacy source compilation");
    std::vector<std::byte> legacyBytes;
    require(lua_dump(legacy, collectLegacyBytes, &legacyBytes) == 0, "legacy bytecode output");
    require(productBytes == legacyBytes, "typed and legacy writers emit identical profiled bytes");

    auto productLoaded = isolate->loadBytecode(legacyBytes, chunkName);
    require(productLoaded.has_value(), "product loads legacy-oracle bytes");
    auto productResult = isolate->call(*productLoaded);
    require(productResult && productResult->values.size() == 2 && productResult->values[0].numberIf() != nullptr &&
                *productResult->values[0].numberIf() == 42.0 && productResult->values[1].stringIf() != nullptr &&
                *productResult->values[1].stringIf() == "typed-io",
            "product loaded-bytecode behavior");

    lua_settop(legacy, 0);
    LegacyReader reader{&productBytes, 0};
    require(lua_load(legacy, readLegacyPiece, &reader, chunkName.data()) == 0,
            "legacy oracle loads typed-writer bytes");
    require(lua_pcall(legacy, 0, LUA_MULTRET, 0) == 0, "legacy loaded-bytecode execution");
    require(lua_gettop(legacy) == 2 && lua_type(legacy, 1) == LUA_TNUMBER && lua_tonumber(legacy, 1) == 42.0 &&
                lua_type(legacy, 2) == LUA_TSTRING && std::strcmp(lua_tostring(legacy, 2), "typed-io") == 0,
            "legacy loaded-bytecode behavior");

    lua_close(legacy);
    require(isolate->close().has_value(), "product isolate close");
    require((*runtime)->shutdown().has_value(), "product runtime shutdown");
    std::cout << "Luax byte-I/O typed/legacy differential passed\n";
    return 0;
}
