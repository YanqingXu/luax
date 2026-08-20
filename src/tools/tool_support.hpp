#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Lua::ToolSupport {

[[nodiscard]] std::string sha256Hex(std::span<const std::byte> input);
[[nodiscard]] bool readFile(const std::filesystem::path& path, std::size_t limit, std::vector<std::byte>& output,
                            std::string& error);
[[nodiscard]] bool writeNewFile(const std::filesystem::path& path, std::span<const std::byte> bytes,
                                std::string& error);

enum class HostApiKind {
    function,
    constant,
};

struct HostApiEntry {
    HostApiKind kind = HostApiKind::function;
    std::string name;
    std::string capability;
    std::string modeOrType;
    std::string signatureOrValue;
    std::string summary;
};

struct HostApiSchema {
    std::vector<HostApiEntry> entries;
};

[[nodiscard]] bool parseHostApiSchema(std::span<const std::byte> input, HostApiSchema& output,
                                      std::string& error);
[[nodiscard]] std::string jsonEscape(std::string_view input);

} // namespace Lua::ToolSupport
