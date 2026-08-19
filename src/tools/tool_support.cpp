#include "tools/tool_support.hpp"

#include "common/sha256.hpp"

#include <array>
#include <fstream>
#include <limits>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace Lua::ToolSupport {

std::string sha256Hex(std::span<const std::byte> input) {
    constexpr char digits[] = "0123456789abcdef";
    const Sha256Digest digest = sha256(input);
    std::string result;
    result.resize(digest.size() * 2);
    for (std::size_t index = 0; index < digest.size(); ++index) {
        const unsigned value = std::to_integer<unsigned char>(digest[index]);
        result[index * 2] = digits[value >> 4U];
        result[index * 2 + 1] = digits[value & 0x0fU];
    }
    return result;
}

bool readFile(const std::filesystem::path& path, std::size_t limit, std::vector<std::byte>& output,
              std::string& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "cannot open input file: " + path.string();
        return false;
    }
    output.clear();
    std::array<char, 4096> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            const std::size_t byteCount = static_cast<std::size_t>(count);
            if (byteCount > limit || output.size() > limit - byteCount) {
                error = "input exceeds the " + std::to_string(limit) + " byte limit";
                return false;
            }
            const auto* begin = reinterpret_cast<const std::byte*>(buffer.data());
            output.insert(output.end(), begin, begin + byteCount);
        }
    }
    if (input.bad()) {
        error = "input read failed: " + path.string();
        return false;
    }
    return true;
}

bool writeNewFile(const std::filesystem::path& path, std::span<const std::byte> bytes, std::string& error) {
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "cannot create output file (it may already exist): " + path.string();
        return false;
    }
    bool success = true;
    std::size_t position = 0;
    while (position < bytes.size()) {
        const std::size_t remaining = bytes.size() - position;
        const DWORD requested = static_cast<DWORD>(
            remaining > static_cast<std::size_t>(std::numeric_limits<DWORD>::max()) ? std::numeric_limits<DWORD>::max()
                                                                                    : remaining);
        DWORD written = 0;
        if (WriteFile(file, bytes.data() + position, requested, &written, nullptr) == FALSE || written == 0) {
            success = false;
            break;
        }
        position += written;
    }
    if (CloseHandle(file) == FALSE) {
        success = false;
    }
#else
    const int file = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (file < 0) {
        error = "cannot create output file (it may already exist): " + path.string();
        return false;
    }
    bool success = true;
    std::size_t position = 0;
    while (position < bytes.size()) {
        const ssize_t written = ::write(file, bytes.data() + position, bytes.size() - position);
        if (written <= 0) {
            success = false;
            break;
        }
        position += static_cast<std::size_t>(written);
    }
    if (::close(file) != 0) {
        success = false;
    }
#endif
    if (!success) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        error = "output write failed: " + path.string();
        return false;
    }
    return true;
}

} // namespace Lua::ToolSupport
