#pragma once

/**
 * @file codec_library.hpp @brief 严格确定性的十六进制与 Base64 编解码器。
 * 编码函数接受字符串或缓冲区并返回字符串；解码函数接受
 * 字符串并返回缓冲区。十六进制输出为小写；解码接受任意
 * 大小写且要求长度为偶数。标准 Base64 使用 +/，并强制使用规范
 * 填充；Base64url 使用 -_ 且禁止填充。解码器拒绝空白字符、
 * 混用字母表、错位填充以及非零的尾部未使用位。空输入可往返转换。
 * 所有输入均按二进制字节处理，不进行 UTF-8 解释或 I/O。
 */

namespace luax::core {
class LuaState;
class Table;
void installCodecLibrary(LuaState& state, Table& environment);
} // 命名空间 luax::core
