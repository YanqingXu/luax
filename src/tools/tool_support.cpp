#include "tools/tool_support.hpp"

#include "common/sha256.hpp"

#include <array>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <set>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace luax::core::ToolSupport {

luax::Str sha256Hex(luax::Span<const std::byte> input) {
    constexpr char digits[] = "0123456789abcdef";
    const Sha256Digest digest = sha256(input);
    luax::Str result;
    result.resize(digest.size() * 2);
    for (luax::usize index = 0; index < digest.size(); ++index) {
        const unsigned value = std::to_integer<unsigned char>(digest[index]);
        result[index * 2] = digits[value >> 4U];
        result[index * 2 + 1] = digits[value & 0x0fU];
    }
    return result;
}

bool readFile(const std::filesystem::path& path, luax::usize limit, luax::Vec<std::byte>& output,
              luax::Str& error) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "cannot open input file: " + path.string();
        return false;
    }
    output.clear();
    luax::Arr<char, 4096> buffer{};
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            const luax::usize byteCount = static_cast<luax::usize>(count);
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

bool writeNewFile(const std::filesystem::path& path, luax::Span<const std::byte> bytes, luax::Str& error) {
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "cannot create output file (it may already exist): " + path.string();
        return false;
    }
    bool success = true;
    luax::usize position = 0;
    while (position < bytes.size()) {
        const luax::usize remaining = bytes.size() - position;
        const DWORD requested = static_cast<DWORD>(
            remaining > static_cast<luax::usize>(std::numeric_limits<DWORD>::max()) ? std::numeric_limits<DWORD>::max()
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
    luax::usize position = 0;
    while (position < bytes.size()) {
        const ssize_t written = ::write(file, bytes.data() + position, bytes.size() - position);
        if (written <= 0) {
            success = false;
            break;
        }
        position += static_cast<luax::usize>(written);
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

namespace {

constexpr luax::usize maxHostApiEntries = 256;
constexpr luax::usize maxHostApiFieldBytes = 512;

[[nodiscard]] bool isIdentifier(luax::StrView value, bool dotted) {
    if (value.empty()) {
        return false;
    }
    bool segmentStart = true;
    for (const unsigned char character : value) {
        if (dotted && character == '.') {
            if (segmentStart) {
                return false;
            }
            segmentStart = true;
            continue;
        }
        if (segmentStart) {
            if (std::isalpha(character) == 0 && character != '_') {
                return false;
            }
            segmentStart = false;
        } else if (std::isalnum(character) == 0 && character != '_') {
            return false;
        }
    }
    return !segmentStart;
}

[[nodiscard]] luax::Vec<luax::StrView> splitTabs(luax::StrView line) {
    luax::Vec<luax::StrView> fields;
    luax::usize position = 0;
    while (true) {
        const luax::usize tab = line.find('\t', position);
        fields.push_back(line.substr(position, tab == luax::StrView::npos ? tab : tab - position));
        if (tab == luax::StrView::npos) {
            return fields;
        }
        position = tab + 1;
    }
}

} // 命名空间

bool parseHostApiSchema(luax::Span<const std::byte> input, HostApiSchema& output, luax::Str& error) {
    output = {};
    if (input.size() >= 4 && input[0] == std::byte{'L'} && input[1] == std::byte{'X'} && input[2] == std::byte{'T'})
        return parseCatalogSchema(input, output, error);
    output.entries.clear();
    if (input.empty()) {
        error = "Host API schema is empty";
        return false;
    }
    const luax::StrView text(reinterpret_cast<luax::CharPtr>(input.data()), input.size());
    luax::usize position = 0;
    luax::usize lineNumber = 0;
    bool headerSeen = false;
    luax::Set<luax::Str, std::less<>> names;
    while (position <= text.size()) {
        const luax::usize newline = text.find('\n', position);
        luax::StrView line = text.substr(position, newline == luax::StrView::npos ? newline : newline - position);
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (!headerSeen) {
            if (line != "luax-host-api\t1") {
                error = "line 1 must be exactly 'luax-host-api\\t1'";
                return false;
            }
            headerSeen = true;
        } else if (!line.empty() && !line.starts_with('#')) {
            const auto fields = splitTabs(line);
            if (fields.size() != 6) {
                error = "line " + std::to_string(lineNumber) + " must contain exactly six tab-separated fields";
                return false;
            }
            if (output.entries.size() == maxHostApiEntries) {
                error = "Host API schema exceeds the 256-entry limit";
                return false;
            }
            for (const auto field : fields) {
                if (field.empty() || field.size() > maxHostApiFieldBytes) {
                    error = "line " + std::to_string(lineNumber) + " contains an empty or oversized field";
                    return false;
                }
                for (const unsigned char character : field) {
                    if (character < 0x20U && character != '\t') {
                        error = "line " + std::to_string(lineNumber) + " contains a control character";
                        return false;
                    }
                }
            }
            HostApiEntry entry;
            if (fields[0] == "function") {
                entry.kind = HostApiKind::function;
                if (fields[3] != "sync" && fields[3] != "async") {
                    error = "line " + std::to_string(lineNumber) + " function mode must be sync or async";
                    return false;
                }
            } else if (fields[0] == "constant") {
                entry.kind = HostApiKind::constant;
            } else {
                error = "line " + std::to_string(lineNumber) + " kind must be function or constant";
                return false;
            }
            if (!isIdentifier(fields[1], true) || (fields[2] != "none" && !isIdentifier(fields[2], false))) {
                error = "line " + std::to_string(lineNumber) + " has an invalid name or capability";
                return false;
            }
            entry.name = fields[1];
            entry.capability = fields[2];
            entry.modeOrType = fields[3];
            entry.signatureOrValue = fields[4];
            entry.summary = fields[5];
            if (entry.capability != "none")
                entry.requiredCapabilities.push_back(entry.capability);
            if (!names.insert(entry.name).second) {
                error = "line " + std::to_string(lineNumber) + " duplicates Host API name '" + entry.name + "'";
                return false;
            }
            output.entries.push_back(std::move(entry));
        }
        if (newline == luax::StrView::npos) {
            break;
        }
        position = newline + 1;
    }
    std::ranges::sort(output.entries, {}, &HostApiEntry::name);
    return true;
}

luax::Str jsonEscape(luax::StrView input) {
    constexpr char digits[] = "0123456789abcdef";
    luax::Str result;
    result.reserve(input.size() + 8);
    for (const unsigned char character : input) {
        switch (character) {
        case '"':
            result += "\\\"";
            break;
        case '\\':
            result += "\\\\";
            break;
        case '\b':
            result += "\\b";
            break;
        case '\f':
            result += "\\f";
            break;
        case '\n':
            result += "\\n";
            break;
        case '\r':
            result += "\\r";
            break;
        case '\t':
            result += "\\t";
            break;
        default:
            if (character < 0x20U) {
                result += "\\u00";
                result += digits[character >> 4U];
                result += digits[character & 0x0fU];
            } else {
                result += static_cast<char>(character);
            }
        }
    }
    return result;
}

} // 命名空间 luax::core::ToolSupport
