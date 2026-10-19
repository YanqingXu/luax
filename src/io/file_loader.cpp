/**
 * @file file_loader.cpp
 * @brief 文件完整读取与错误报告的实现
 */

#include "file_loader.hpp"

#include <fstream>
#include <stdexcept>

namespace luax::core {

OwnedStr readWholeFile(const std::filesystem::path& path) {
    const OwnedStr pathText = path.string<char, std::char_traits<char>, LuaSnapshotStdAllocator<char>>();

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        throw std::runtime_error(("cannot open file: " + pathText).c_str());
    }

    std::streamsize size = file.tellg();
    if (size < 0) {
        throw std::runtime_error(("error reading file: " + pathText).c_str());
    }

    OwnedStr content(static_cast<usize>(size), '\0');
    file.seekg(0, std::ios::beg);
    if (!file) {
        throw std::runtime_error(("error reading file: " + pathText).c_str());
    }

    if (!content.empty()) {
        file.read(content.data(), size);
        if (!file) {
            throw std::runtime_error(("error reading file: " + pathText).c_str());
        }
    }

    return content;
}

} // namespace luax::core
