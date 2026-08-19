#pragma once

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace Lua::ToolSupport {

[[nodiscard]] std::string sha256Hex(std::span<const std::byte> input);
[[nodiscard]] bool readFile(const std::filesystem::path& path, std::size_t limit, std::vector<std::byte>& output,
                            std::string& error);
[[nodiscard]] bool writeNewFile(const std::filesystem::path& path, std::span<const std::byte> bytes,
                                std::string& error);

} // namespace Lua::ToolSupport
