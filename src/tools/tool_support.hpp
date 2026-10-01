#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <luax/HostApiCatalog.hpp>

namespace Lua::ToolSupport {

[[nodiscard]] std::string sha256Hex(std::span<const std::byte> input);
[[nodiscard]] bool readFile(const std::filesystem::path& path, std::size_t limit, std::vector<std::byte>& output,
                            std::string& error);
[[nodiscard]] bool writeNewFile(const std::filesystem::path& path, std::span<const std::byte> bytes,
                                std::string& error);

enum class HostApiKind {
    function,
    constant,
    class_type,
};

struct HostApiEntry {
    HostApiKind kind = HostApiKind::function;
    std::string name;
    std::string capability;
    std::string modeOrType;
    std::string signatureOrValue;
    std::string summary;
    std::vector<std::string> parameters;
    std::vector<std::string> requiredCapabilities;
    std::vector<std::vector<std::string>> argumentTypes;
    std::vector<std::vector<std::string>> resultTypes;
    std::vector<bool> asynchronous;
    std::vector<std::string> memberDescriptions;
    std::vector<std::string> memberBindings;
};

struct HostApiSchema {
    std::vector<HostApiEntry> entries;
    unsigned version = 1;
    std::vector<luax::TaggedScalarType> types;
    std::vector<std::byte> semanticBytes;
};

[[nodiscard]] bool parseHostApiSchema(std::span<const std::byte> input, HostApiSchema& output, std::string& error);
[[nodiscard]] bool parseCatalogSchema(std::span<const std::byte> input, HostApiSchema& output, std::string& error);
[[nodiscard]] std::string jsonEscape(std::string_view input);

} // namespace Lua::ToolSupport
