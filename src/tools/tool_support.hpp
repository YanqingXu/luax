#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <luax/HostApiCatalog.hpp>

namespace luax::core::ToolSupport {

[[nodiscard]] luax::Str sha256Hex(luax::Span<const std::byte> input);
[[nodiscard]] bool readFile(const std::filesystem::path& path, luax::usize limit, luax::Vec<std::byte>& output,
                            luax::Str& error);
[[nodiscard]] bool writeNewFile(const std::filesystem::path& path, luax::Span<const std::byte> bytes,
                                luax::Str& error);

enum class HostApiKind {
    function,
    constant,
    class_type,
};

struct HostApiEntry {
    HostApiKind kind = HostApiKind::function;
    luax::Str name;
    luax::Str capability;
    luax::Str modeOrType;
    luax::Str signatureOrValue;
    luax::Str summary;
    luax::Vec<luax::Str> parameters;
    luax::Vec<luax::Str> requiredCapabilities;
    luax::Vec<luax::Vec<luax::Str>> argumentTypes;
    luax::Vec<luax::Vec<luax::Str>> resultTypes;
    luax::Vec<bool> asynchronous;
    luax::Vec<luax::Str> memberDescriptions;
    luax::Vec<luax::Str> memberBindings;
};

struct HostApiSchema {
    luax::Vec<HostApiEntry> entries;
    unsigned version = 1;
    luax::Vec<luax::TaggedScalarType> types;
    luax::Vec<std::byte> semanticBytes;
};

[[nodiscard]] bool parseHostApiSchema(luax::Span<const std::byte> input, HostApiSchema& output, luax::Str& error);
[[nodiscard]] bool parseCatalogSchema(luax::Span<const std::byte> input, HostApiSchema& output, luax::Str& error);
[[nodiscard]] luax::Str jsonEscape(luax::StrView input);

} // 命名空间 luax::core::ToolSupport
